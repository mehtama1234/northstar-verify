#pragma once

#include "v2_vsids_luby.hpp"

#include <atomic>
#include <chrono>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace northstar::solvers {

inline SolveResult solve_v3_portfolio_omp(const CNF& cnf,
                                          int num_threads = 4,
                                          double timeout_ms = 10000.0) {
    auto start = std::chrono::steady_clock::now();
    if (num_threads < 1) num_threads = 1;

    // 4 diversified CDCL worker configurations (restart base, EVSIDS decay, initial polarity, tie-break randomness).
    std::vector<SolverV2Config> configs;
    configs.reserve(static_cast<std::size_t>(num_threads));

    // Worker 0: Classic MiniSat/Glucose baseline (decay 0.95, Luby base 100, false phase)
    configs.push_back(SolverV2Config{
        0.95, 100, InitPolarity::FALSE_PHASE, 0.0, 101, true, 2000, 300, true, true
    });
    // Worker 1: Aggressive restarts + fast EVSIDS decay + true phase + 2% randomization
    configs.push_back(SolverV2Config{
        0.90, 32, InitPolarity::TRUE_PHASE, 0.02, 202, true, 1500, 250, true, true
    });
    // Worker 2: Deep search + slow EVSIDS decay + alternating phase
    configs.push_back(SolverV2Config{
        0.98, 256, InitPolarity::ALTERNATING, 0.0, 303, true, 3000, 500, true, true
    });
    // Worker 3: Combinatorial CDCL worker (static variable ordering, no restarts, true phase, high retention)
    configs.push_back(SolverV2Config{
        0.95, 1000000, InitPolarity::TRUE_PHASE, 0.0, 404, true, 50000, 10000, false, false
    });

    while (static_cast<int>(configs.size()) < num_threads) {
        int id = static_cast<int>(configs.size());
        configs.push_back(SolverV2Config{
            0.93 + 0.01 * (id % 5),
            static_cast<uint64_t>(50 + 50 * (id % 4)),
            InitPolarity::RANDOM,
            0.03,
            static_cast<uint64_t>(1000 + id * 37),
            true,
            2000,
            300
        });
    }

    std::atomic<bool> stop_flag{false};
    std::atomic<bool> winner_claimed{false};
    SolveResult final_result;
    final_result.status = SolveStatus::UNKNOWN;

#ifdef _OPENMP
    #pragma omp parallel num_threads(num_threads)
    {
        int tid = omp_get_thread_num();
        if (tid < num_threads) {
            CdclV2Solver worker;
            SolveResult local = worker.solve(
                cnf,
                configs[static_cast<std::size_t>(tid)],
                timeout_ms,
                &stop_flag
            );
            if (local.status == SolveStatus::SAT || local.status == SolveStatus::UNSAT) {
                if (!winner_claimed.exchange(true, std::memory_order_acq_rel)) {
                    stop_flag.store(true, std::memory_order_release);
                    local.winning_worker = tid;
                    final_result = std::move(local);
                }
            }
        }
    }
#else
    {
        CdclV2Solver worker;
        final_result = worker.solve(cnf, configs[0], timeout_ms, &stop_flag);
        final_result.winning_worker = 0;
    }
#endif

    final_result.solve_ms = elapsed_ms(start);
    return final_result;
}

} // namespace northstar::solvers
