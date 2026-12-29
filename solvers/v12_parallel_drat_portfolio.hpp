#pragma once

#include "../oracle/drat_checker.hpp"
#include "../oracle/sat_oracle.hpp"
#include "v4_cdcl_inproc.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace northstar::solvers {

struct ParallelDratResult {
    SolveStatus status = SolveStatus::UNKNOWN;
    std::vector<int> model;
    oracle::DratProof drat_proof;
    int num_threads = 4;
    int winning_worker = -1;
    std::string winning_strategy;
    uint64_t conflicts = 0;
    uint64_t decisions = 0;
    uint64_t propagations = 0;
    uint64_t restarts = 0;
    uint64_t learned_clauses = 0;
    uint64_t vivified_clauses = 0;
    uint64_t drat_steps = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    bool certified = false;
    std::string verify_reason;
};

inline std::vector<std::pair<std::string, SolverV4Config>> make_v12_portfolio_configs(int num_threads) {
    std::vector<std::pair<std::string, SolverV4Config>> out;
    if (num_threads < 1) num_threads = 1;
    out.reserve(static_cast<std::size_t>(num_threads));

    // Worker 0: Classic Luby + EVSIDS 0.95 + Phase Saving + Vivification
    {
        SolverV4Config c;
        c.var_decay = 0.95;
        c.restart_base = 100;
        c.init_polarity = InitPolarity::FALSE_PHASE;
        c.random_var_freq = 0.0;
        c.seed = 101;
        c.enable_clause_minimization = true;
        c.enable_vivification = true;
        c.vivify_restart_interval = 4;
        c.vivify_budget = 64;
        c.initial_reduce_limit = 1500;
        c.reduce_increment = 300;
        c.emit_drat_proof = true;
        c.use_geometric_restarts = false;
        c.use_phase_saving = true;
        out.push_back({"W0:Luby-0.95-PhaseSave", c});
    }

    // Worker 1: Aggressive Geometric Restarts + Fast EVSIDS 0.90 + True Phase + 2% Random
    {
        SolverV4Config c;
        c.var_decay = 0.90;
        c.restart_base = 48;
        c.init_polarity = InitPolarity::TRUE_PHASE;
        c.random_var_freq = 0.02;
        c.seed = 202;
        c.enable_clause_minimization = true;
        c.enable_vivification = true;
        c.vivify_restart_interval = 3;
        c.vivify_budget = 48;
        c.initial_reduce_limit = 1200;
        c.reduce_increment = 250;
        c.emit_drat_proof = true;
        c.use_geometric_restarts = true;
        c.geometric_factor = 1.35;
        c.use_phase_saving = true;
        out.push_back({"W1:Geom-0.90-TruePhase", c});
    }

    // Worker 2: Deep Search Slow Decay 0.98 + Luby 256 + Alternating + No Phase Saving
    {
        SolverV4Config c;
        c.var_decay = 0.98;
        c.restart_base = 256;
        c.init_polarity = InitPolarity::ALTERNATING;
        c.random_var_freq = 0.0;
        c.seed = 303;
        c.enable_clause_minimization = true;
        c.enable_vivification = true;
        c.vivify_restart_interval = 4;
        c.vivify_budget = 80;
        c.initial_reduce_limit = 3000;
        c.reduce_increment = 500;
        c.emit_drat_proof = true;
        c.use_geometric_restarts = false;
        c.use_phase_saving = false;
        out.push_back({"W2:Luby-0.98-NoPhaseSave", c});
    }

    // Worker 3: Focused Geometric Restarts + Decay 0.92 + Random Phase + High Retention
    {
        SolverV4Config c;
        c.var_decay = 0.92;
        c.restart_base = 128;
        c.init_polarity = InitPolarity::RANDOM;
        c.random_var_freq = 0.01;
        c.seed = 404;
        c.enable_clause_minimization = true;
        c.enable_vivification = true;
        c.vivify_restart_interval = 2;
        c.vivify_budget = 64;
        c.initial_reduce_limit = 4000;
        c.reduce_increment = 600;
        c.emit_drat_proof = true;
        c.use_geometric_restarts = true;
        c.geometric_factor = 1.5;
        c.use_phase_saving = true;
        out.push_back({"W3:Geom-0.92-RandPhase", c});
    }

    while (static_cast<int>(out.size()) < num_threads) {
        int id = static_cast<int>(out.size());
        SolverV4Config c;
        c.var_decay = 0.91 + 0.015 * static_cast<double>(id % 5);
        c.restart_base = static_cast<uint64_t>(64 + 32 * (id % 4));
        c.init_polarity = InitPolarity::RANDOM;
        c.random_var_freq = 0.02;
        c.seed = static_cast<uint64_t>(1000 + id * 37);
        c.emit_drat_proof = true;
        c.use_geometric_restarts = (id % 2 == 1);
        c.geometric_factor = 1.4;
        c.use_phase_saving = (id % 3 != 0);
        out.push_back({"W" + std::to_string(id) + ":Extra", c});
    }

    out.resize(static_cast<std::size_t>(num_threads));
    return out;
}

inline ParallelDratResult solve_and_certify_v12_parallel_drat(const CNF& cnf,
                                                              int num_threads = 4,
                                                              double timeout_ms = 20000.0) {
    auto t0 = std::chrono::steady_clock::now();
    if (num_threads < 1) num_threads = 1;

    auto configs = make_v12_portfolio_configs(num_threads);
    std::atomic<bool> stop_flag{false};
    std::atomic<bool> winner_claimed{false};

    SolveResultV4 winning_res;
    int winning_tid = -1;
    std::string winning_name;

    if (num_threads == 1) {
        CdclV4InprocSolver worker;
        winning_res = worker.solve(cnf, configs[0].second, timeout_ms, &stop_flag);
        winning_tid = 0;
        winning_name = configs[0].first;
    } else {
        std::vector<std::thread> workers;
        workers.reserve(static_cast<std::size_t>(num_threads));
        for (int tid = 0; tid < num_threads; ++tid) {
            workers.emplace_back([&, tid]() {
                CdclV4InprocSolver worker;
                SolveResultV4 local = worker.solve(
                    cnf, configs[static_cast<std::size_t>(tid)].second, timeout_ms, &stop_flag);
                if (local.status == SolveStatus::SAT || local.status == SolveStatus::UNSAT) {
                    if (!winner_claimed.exchange(true, std::memory_order_acq_rel)) {
                        stop_flag.store(true, std::memory_order_release);
                        winning_tid = tid;
                        winning_name = configs[static_cast<std::size_t>(tid)].first;
                        winning_res = std::move(local);
                    }
                }
            });
        }
        for (auto& th : workers) {
            th.join();
        }
    }

    ParallelDratResult out;
    out.num_threads = num_threads;
    out.status = winning_res.status;
    out.winning_worker = winning_tid;
    out.winning_strategy = winning_name;
    out.conflicts = winning_res.conflicts;
    out.decisions = winning_res.decisions;
    out.propagations = winning_res.propagations;
    out.restarts = winning_res.restarts;
    out.learned_clauses = winning_res.learned_clauses;
    out.vivified_clauses = winning_res.vivified_clauses;
    out.model = std::move(winning_res.model);
    out.drat_proof = std::move(winning_res.drat_proof);
    out.drat_steps = static_cast<uint64_t>(out.drat_proof.steps.size());
    out.solve_ms = elapsed_ms(t0);

    // Independent certification against frozen v1 (SAT) or frozen v2 (DRAT) oracle.
    auto v0 = std::chrono::steady_clock::now();
    if (out.status == SolveStatus::SAT) {
        bool ok = oracle::verify_sat_model(cnf, out.model);
        out.certified = ok;
        out.verify_reason = ok ? "SAT_MODEL_OK" : "SAT_MODEL_INVALID";
    } else if (out.status == SolveStatus::UNSAT) {
        oracle::DratCheckStats dstats;
        bool ok = oracle::verify_drat_proof(cnf, out.drat_proof, &dstats);
        out.certified = ok;
        out.verify_reason = ok ? "DRAT_OK" : "DRAT_INVALID";
    } else {
        out.certified = false;
        out.verify_reason = "Solver returned UNKNOWN / timeout";
    }
    out.verify_ms = elapsed_ms(v0);
    return out;
}

} // namespace northstar::solvers
