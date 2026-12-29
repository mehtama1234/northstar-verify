#pragma once

#include "../oracle/drat_checker.hpp"
#include "solver_common.hpp"
#include "v2_vsids_luby.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <vector>

namespace northstar::solvers {

struct SolverV4Config {
    double var_decay = 0.95;
    uint64_t restart_base = 100;
    InitPolarity init_polarity = InitPolarity::FALSE_PHASE;
    double random_var_freq = 0.0;
    uint64_t seed = 1;
    bool enable_clause_minimization = true;
    bool enable_vivification = true;
    uint64_t vivify_restart_interval = 4;
    std::size_t vivify_budget = 64;
    uint64_t initial_reduce_limit = 1500;
    uint64_t reduce_increment = 300;
    bool emit_drat_proof = true;
    bool use_geometric_restarts = false;
    double geometric_factor = 1.5;
    bool use_phase_saving = true;
};

struct SolveResultV4 {
    SolveStatus status = SolveStatus::UNKNOWN;
    std::vector<int> model;           // 1-indexed {0, 1}, populated if status == SAT
    oracle::DratProof drat_proof;     // populated if status == UNSAT
    uint64_t conflicts = 0;
    uint64_t decisions = 0;
    uint64_t propagations = 0;
    uint64_t restarts = 0;
    uint64_t learned_clauses = 0;
    uint64_t vivified_clauses = 0;
    uint64_t vivified_lits_removed = 0;
    uint64_t deleted_clauses = 0;
    double solve_ms = 0.0;
};

class CdclV4InprocSolver {
public:
    SolveResultV4 solve(const CNF& cnf,
                        const SolverV4Config& cfg = SolverV4Config{},
                        double timeout_ms = 10000.0,
                        const std::atomic<bool>* cancel_flag = nullptr) {
        auto start = std::chrono::steady_clock::now();
        cfg_ = cfg;
        num_vars_ = cnf.num_vars;
        rng_.seed(cfg_.seed);

        assign_.assign(static_cast<std::size_t>(num_vars_), -1);
        level_.assign(static_cast<std::size_t>(num_vars_), 0);
        reason_.assign(static_cast<std::size_t>(num_vars_), -1);
        seen_.assign(static_cast<std::size_t>(num_vars_), 0);
        lbd_mark_.assign(static_cast<std::size_t>(num_vars_ + 2), 0);
        lbd_stamp_ = 0;

        activity_.assign(static_cast<std::size_t>(num_vars_), 0.0);
        var_inc_ = 1.0;

        saved_phase_.assign(static_cast<std::size_t>(num_vars_), 0);
        for (int v = 0; v < num_vars_; ++v) {
            switch (cfg_.init_polarity) {
                case InitPolarity::FALSE_PHASE:
                    saved_phase_[static_cast<std::size_t>(v)] = 0;
                    break;
                case InitPolarity::TRUE_PHASE:
                    saved_phase_[static_cast<std::size_t>(v)] = 1;
                    break;
                case InitPolarity::ALTERNATING:
                    saved_phase_[static_cast<std::size_t>(v)] = static_cast<int8_t>(v & 1);
                    break;
                case InitPolarity::RANDOM:
                    saved_phase_[static_cast<std::size_t>(v)] = static_cast<int8_t>(rng_() & 1ULL);
                    break;
            }
        }

        watches_.assign(static_cast<std::size_t>(2 * num_vars_), {});
        clauses_.clear();
        trail_.clear();
        trail_lim_.clear();
        qhead_ = 0;
        active_learnts_ = 0;
        reduce_limit_ = cfg_.initial_reduce_limit;
        vivify_cursor_ = 0;
        result_ = SolveResultV4{};

        // Load original clauses.
        bool unsat_init = false;
        for (const auto& raw : cnf.clauses) {
            std::vector<int> cl;
            cl.reserve(raw.size());
            for (int dl : raw) {
                cl.push_back(from_dimacs(dl));
            }
            std::sort(cl.begin(), cl.end());
            cl.erase(std::unique(cl.begin(), cl.end()), cl.end());

            bool taut = false;
            for (std::size_t i = 0; i + 1 < cl.size(); ++i) {
                if (cl[i] == (cl[i + 1] ^ 1)) {
                    taut = true;
                    break;
                }
            }
            if (taut) continue;

            if (cl.empty()) {
                unsat_init = true;
                break;
            }
            if (cl.size() == 1) {
                int v = lit_val(cl[0]);
                if (v == 0) {
                    unsat_init = true;
                    break;
                }
                if (v == -1) {
                    enqueue(cl[0], -1);
                }
            } else {
                add_clause(std::move(cl), false, 0);
            }
        }

        if (unsat_init || propagate() != -1) {
            result_.status = SolveStatus::UNSAT;
            if (cfg_.emit_drat_proof) {
                result_.drat_proof.steps.push_back({oracle::DratAction::ADD, {}});
            }
            result_.solve_ms = elapsed_ms(start);
            return result_;
        }

        order_heap_.init(num_vars_, &activity_);

        uint64_t restart_idx = 0;
        uint64_t conflicts_since_restart = 0;
        double geom_limit = static_cast<double>(cfg_.restart_base);
        uint64_t next_restart_limit = cfg_.use_geometric_restarts
            ? cfg_.restart_base
            : (detail_v2::luby_seq(restart_idx) * cfg_.restart_base);

        std::vector<int> learnt;

        while (true) {
            int confl = propagate();
            if (confl != -1) {
                ++result_.conflicts;
                ++conflicts_since_restart;

                if (decision_level() == 0) {
                    result_.status = SolveStatus::UNSAT;
                    if (cfg_.emit_drat_proof) {
                        result_.drat_proof.steps.push_back({oracle::DratAction::ADD, {}});
                    }
                    result_.solve_ms = elapsed_ms(start);
                    return result_;
                }

                int bt_level = 0;
                int lbd = 0;
                analyze(confl, learnt, bt_level, lbd);

                emit_add(learnt);
                ++result_.learned_clauses;

                backtrack(bt_level);

                if (learnt.size() == 1) {
                    enqueue(learnt[0], -1);
                } else {
                    int cidx = add_clause(learnt, true, lbd);
                    enqueue(learnt[0], cidx);
                }

                decay_var_activity();

                if ((result_.conflicts & 63ULL) == 0) {
                    if (cancel_flag && cancel_flag->load(std::memory_order_relaxed)) {
                        result_.status = SolveStatus::UNKNOWN;
                        result_.drat_proof.steps.clear();
                        result_.solve_ms = elapsed_ms(start);
                        return result_;
                    }
                    if (elapsed_ms(start) > timeout_ms) {
                        result_.status = SolveStatus::UNKNOWN;
                        result_.drat_proof.steps.clear();
                        result_.solve_ms = elapsed_ms(start);
                        return result_;
                    }
                }

                // Luby / Geometric restart + inprocessing (vivification & DRAT-logged DB reduction).
                if (conflicts_since_restart >= next_restart_limit) {
                    ++result_.restarts;
                    ++restart_idx;
                    conflicts_since_restart = 0;
                    if (cfg_.use_geometric_restarts) {
                        geom_limit = std::min(1e9, geom_limit * cfg_.geometric_factor);
                        next_restart_limit = static_cast<uint64_t>(std::max(1.0, geom_limit));
                    } else {
                        next_restart_limit = detail_v2::luby_seq(restart_idx) * cfg_.restart_base;
                    }
                    backtrack(0);

                    if (cfg_.enable_vivification &&
                        cfg_.vivify_restart_interval > 0 &&
                        (result_.restarts % cfg_.vivify_restart_interval) == 0) {
                        if (vivify_pass()) {
                            result_.status = SolveStatus::UNSAT;
                            result_.solve_ms = elapsed_ms(start);
                            return result_;
                        }
                    }

                    if (active_learnts_ >= reduce_limit_) {
                        reduce_db();
                        reduce_limit_ += cfg_.reduce_increment;
                    }
                }
            } else {
                if (active_learnts_ >= reduce_limit_ * 2) {
                    backtrack(0);
                    reduce_db();
                    reduce_limit_ += cfg_.reduce_increment;
                }

                int pick_var = pick_branch_var();
                if (pick_var == -1) {
                    result_.status = SolveStatus::SAT;
                    result_.model.assign(static_cast<std::size_t>(num_vars_ + 1), 0);
                    for (int v = 0; v < num_vars_; ++v) {
                        result_.model[static_cast<std::size_t>(v + 1)] =
                            (assign_[static_cast<std::size_t>(v)] == 1) ? 1 : 0;
                    }
                    result_.drat_proof.steps.clear();
                    result_.solve_ms = elapsed_ms(start);
                    return result_;
                }

                trail_lim_.push_back(trail_.size());
                ++result_.decisions;
                int8_t phase = saved_phase_[static_cast<std::size_t>(pick_var)];
                int decision_lit = (phase == 1) ? (2 * pick_var) : (2 * pick_var + 1);
                enqueue(decision_lit, -1);
            }
        }
    }

private:
    struct Clause {
        std::vector<int> lits;
        int lbd = 0;
        bool learnt = false;
        bool deleted = false;
        bool vivified = false;
    };

    struct Watch {
        int cidx;
        int blocker;
    };

    SolverV4Config cfg_;
    int num_vars_ = 0;
    std::mt19937_64 rng_;

    std::vector<int8_t> assign_;
    std::vector<int8_t> saved_phase_;
    std::vector<int> level_;
    std::vector<int> reason_;
    std::vector<uint8_t> seen_;
    std::vector<uint32_t> lbd_mark_;
    uint32_t lbd_stamp_ = 0;

    std::vector<double> activity_;
    double var_inc_ = 1.0;
    detail_v2::VarOrderHeap order_heap_;

    std::vector<Clause> clauses_;
    std::vector<std::vector<Watch>> watches_;
    std::vector<int> trail_;
    std::vector<std::size_t> trail_lim_;
    std::size_t qhead_ = 0;
    uint64_t active_learnts_ = 0;
    uint64_t reduce_limit_ = 1500;
    std::size_t vivify_cursor_ = 0;
    int vivify_skip_cidx_ = -1;

    SolveResultV4 result_;

    static inline int from_dimacs(int dl) {
        return (dl > 0) ? (2 * (dl - 1)) : (2 * (-dl - 1) + 1);
    }

    static inline int to_dimacs(int l) {
        int v = (l >> 1) + 1;
        return (l & 1) ? -v : v;
    }

    static std::vector<int> to_dimacs_vec(const std::vector<int>& lits) {
        std::vector<int> out;
        out.reserve(lits.size());
        for (int l : lits) {
            out.push_back(to_dimacs(l));
        }
        return out;
    }

    inline void emit_add(const std::vector<int>& lits) {
        if (cfg_.emit_drat_proof) {
            result_.drat_proof.steps.push_back({oracle::DratAction::ADD, to_dimacs_vec(lits)});
        }
    }

    inline void emit_delete(const std::vector<int>& lits) {
        if (cfg_.emit_drat_proof) {
            result_.drat_proof.steps.push_back({oracle::DratAction::DELETE, to_dimacs_vec(lits)});
        }
    }

    static inline int var_of(int l) { return l >> 1; }
    static inline int neg_of(int l) { return l ^ 1; }
    static inline int sign_of(int l) { return l & 1; }

    inline int decision_level() const {
        return static_cast<int>(trail_lim_.size());
    }

    inline int lit_val(int l) const {
        int8_t a = assign_[static_cast<std::size_t>(var_of(l))];
        if (a == -1) return -1;
        return static_cast<int>(a) ^ sign_of(l);
    }

    inline void enqueue(int lit, int r) {
        int v = var_of(lit);
        assign_[static_cast<std::size_t>(v)] = static_cast<int8_t>(1 ^ sign_of(lit));
        level_[static_cast<std::size_t>(v)] = decision_level();
        reason_[static_cast<std::size_t>(v)] = r;
        trail_.push_back(lit);
    }

    int add_clause(std::vector<int> lits, bool learnt, int lbd) {
        int cidx = static_cast<int>(clauses_.size());
        int w0 = lits[0];
        int w1 = lits[1];
        clauses_.push_back({std::move(lits), lbd, learnt, false, false});
        watches_[static_cast<std::size_t>(neg_of(w0))].push_back({cidx, w1});
        watches_[static_cast<std::size_t>(neg_of(w1))].push_back({cidx, w0});
        if (learnt) {
            ++active_learnts_;
        }
        return cidx;
    }

    inline void bump_var_activity(int v) {
        double& act = activity_[static_cast<std::size_t>(v)];
        act += var_inc_;
        if (act > 1e100) {
            for (double& a : activity_) {
                a *= 1e-100;
            }
            var_inc_ *= 1e-100;
        }
        order_heap_.decrease_key_or_update(v);
    }

    inline void decay_var_activity() {
        var_inc_ *= (1.0 / cfg_.var_decay);
    }

    void backtrack(int target_level) {
        if (decision_level() <= target_level) return;
        std::size_t target_size = trail_lim_[static_cast<std::size_t>(target_level)];
        while (trail_.size() > target_size) {
            int l = trail_.back();
            trail_.pop_back();
            int v = var_of(l);
            if (cfg_.use_phase_saving) {
                saved_phase_[static_cast<std::size_t>(v)] = assign_[static_cast<std::size_t>(v)];
            }
            assign_[static_cast<std::size_t>(v)] = -1;
            reason_[static_cast<std::size_t>(v)] = -1;
            order_heap_.insert(v);
        }
        trail_lim_.resize(static_cast<std::size_t>(target_level));
        qhead_ = trail_.size();
    }

    int pick_branch_var() {
        if (cfg_.random_var_freq > 0.0 && !order_heap_.empty()) {
            double u = static_cast<double>(rng_() & 0xFFFFFFULL) / static_cast<double>(0x1000000ULL);
            if (u < cfg_.random_var_freq) {
                int candidate = static_cast<int>(rng_() % static_cast<uint64_t>(num_vars_));
                if (assign_[static_cast<std::size_t>(candidate)] == -1) {
                    return candidate;
                }
            }
        }
        while (!order_heap_.empty()) {
            int v = order_heap_.pop_max();
            if (assign_[static_cast<std::size_t>(v)] == -1) {
                return v;
            }
        }
        return -1;
    }

    int compute_lbd(const std::vector<int>& lits) {
        ++lbd_stamp_;
        int lbd = 0;
        for (int l : lits) {
            int lvl = level_[static_cast<std::size_t>(var_of(l))];
            if (lvl > 0 && lbd_mark_[static_cast<std::size_t>(lvl)] != lbd_stamp_) {
                lbd_mark_[static_cast<std::size_t>(lvl)] = lbd_stamp_;
                ++lbd;
            }
        }
        return lbd;
    }

    int propagate() {
        while (qhead_ < trail_.size()) {
            int p = trail_[qhead_++];
            auto& ws = watches_[static_cast<std::size_t>(p)];
            int false_lit = neg_of(p);
            std::size_t i = 0;
            std::size_t j = 0;

            while (i < ws.size()) {
                Watch w = ws[i];
                auto& cl_obj = clauses_[static_cast<std::size_t>(w.cidx)];
                if (cl_obj.deleted) {
                    ++i;
                    continue;
                }
                if (w.cidx == vivify_skip_cidx_) {
                    ws[j++] = w;
                    ++i;
                    continue;
                }
                if (lit_val(w.blocker) == 1) {
                    ws[j++] = w;
                    ++i;
                    continue;
                }
                auto& cl = cl_obj.lits;
                if (cl[0] == false_lit) {
                    cl[0] = cl[1];
                    cl[1] = false_lit;
                }
                int first = cl[0];
                if (lit_val(first) == 1) {
                    ws[j++] = {w.cidx, first};
                    ++i;
                    continue;
                }
                bool found = false;
                for (std::size_t k = 2; k < cl.size(); ++k) {
                    if (lit_val(cl[k]) != 0) {
                        cl[1] = cl[k];
                        cl[k] = false_lit;
                        watches_[static_cast<std::size_t>(neg_of(cl[1]))].push_back({w.cidx, first});
                        found = true;
                        break;
                    }
                }
                if (found) {
                    ++i;
                    continue;
                }
                ws[j++] = {w.cidx, first};
                ++i;
                if (lit_val(first) == 0) {
                    while (i < ws.size()) {
                        ws[j++] = ws[i++];
                    }
                    ws.resize(j);
                    qhead_ = trail_.size();
                    return w.cidx;
                }
                enqueue(first, w.cidx);
                ++result_.propagations;
            }
            ws.resize(j);
        }
        return -1;
    }

    void analyze(int confl_idx, std::vector<int>& out_learnt, int& out_btlevel, int& out_lbd) {
        out_learnt.clear();
        out_learnt.push_back(0);
        int pathC = 0;
        int p = -1;
        int cur_level = decision_level();
        int idx = static_cast<int>(trail_.size()) - 1;
        std::vector<int> seen_to_clear;

        do {
            auto& cl_obj = clauses_[static_cast<std::size_t>(confl_idx)];
            if (cl_obj.learnt && cl_obj.lbd > 2) {
                int new_lbd = compute_lbd(cl_obj.lits);
                if (new_lbd < cl_obj.lbd) {
                    cl_obj.lbd = new_lbd;
                }
            }
            const auto& cl = cl_obj.lits;
            std::size_t start_i = (p == -1) ? 0 : 1;
            for (std::size_t i = start_i; i < cl.size(); ++i) {
                int q = cl[i];
                int v = var_of(q);
                if (!seen_[static_cast<std::size_t>(v)] && level_[static_cast<std::size_t>(v)] > 0) {
                    bump_var_activity(v);
                    seen_[static_cast<std::size_t>(v)] = 1;
                    seen_to_clear.push_back(v);
                    if (level_[static_cast<std::size_t>(v)] >= cur_level) {
                        ++pathC;
                    } else {
                        out_learnt.push_back(q);
                    }
                }
            }
            while (!seen_[static_cast<std::size_t>(var_of(trail_[static_cast<std::size_t>(idx)]))]) {
                --idx;
            }
            p = trail_[static_cast<std::size_t>(idx--)];
            confl_idx = reason_[static_cast<std::size_t>(var_of(p))];
            seen_[static_cast<std::size_t>(var_of(p))] = 0;
            --pathC;
        } while (pathC > 0);

        out_learnt[0] = neg_of(p);

        if (cfg_.enable_clause_minimization && out_learnt.size() > 2) {
            std::size_t j = 1;
            for (std::size_t i = 1; i < out_learnt.size(); ++i) {
                int q = out_learnt[i];
                int r = reason_[static_cast<std::size_t>(var_of(q))];
                bool redundant = false;
                if (r != -1 && !clauses_[static_cast<std::size_t>(r)].deleted) {
                    const auto& rcl = clauses_[static_cast<std::size_t>(r)].lits;
                    redundant = true;
                    for (std::size_t k = 1; k < rcl.size(); ++k) {
                        int rv = var_of(rcl[k]);
                        if (level_[static_cast<std::size_t>(rv)] > 0 && !seen_[static_cast<std::size_t>(rv)]) {
                            redundant = false;
                            break;
                        }
                    }
                }
                if (!redundant) {
                    out_learnt[j++] = q;
                }
            }
            out_learnt.resize(j);
        }

        for (int v : seen_to_clear) {
            seen_[static_cast<std::size_t>(v)] = 0;
        }

        out_lbd = compute_lbd(out_learnt);

        if (out_learnt.size() == 1) {
            out_btlevel = 0;
        } else {
            std::size_t max_i = 1;
            int max_lvl = level_[static_cast<std::size_t>(var_of(out_learnt[1]))];
            for (std::size_t i = 2; i < out_learnt.size(); ++i) {
                int lvl = level_[static_cast<std::size_t>(var_of(out_learnt[i]))];
                if (lvl > max_lvl) {
                    max_lvl = lvl;
                    max_i = i;
                }
            }
            std::swap(out_learnt[1], out_learnt[max_i]);
            out_btlevel = max_lvl;
        }
    }

    void compact_watches() {
        for (auto& ws : watches_) {
            std::size_t j = 0;
            for (std::size_t i = 0; i < ws.size(); ++i) {
                if (!clauses_[static_cast<std::size_t>(ws[i].cidx)].deleted) {
                    ws[j++] = ws[i];
                }
            }
            ws.resize(j);
        }
    }

    // Inprocessing: Clause Vivification at decision level 0.
    // Strengthens clauses by assuming negated literals and dropping redundant ones.
    // Every strengthened clause emits DRAT ADD(new) followed by DRAT DELETE(old).
    // Returns true if UNSAT (empty clause) is derived during vivification.
    bool vivify_pass() {
        if (clauses_.empty()) return false;
        const std::size_t n = clauses_.size();
        std::size_t tried = 0;
        bool any_deleted = false;

        for (std::size_t scan = 0; scan < n && tried < cfg_.vivify_budget; ++scan) {
            std::size_t cidx = vivify_cursor_ % n;
            ++vivify_cursor_;

            auto& c = clauses_[cidx];
            if (c.deleted || c.vivified || c.lits.size() < 3) {
                continue;
            }
            if (c.learnt && c.lbd > 6) {
                continue;
            }
            ++tried;

            std::vector<int> old_lits = c.lits;
            bool was_learnt = c.learnt;
            int old_lbd = c.lbd;

            // Temporarily hide this clause so it cannot propagate against itself (without dropping its watches).
            vivify_skip_cidx_ = static_cast<int>(cidx);

            std::vector<int> kept;
            kept.reserve(old_lits.size());
            bool root_satisfied = false;

            for (int lit : old_lits) {
                int v = lit_val(lit);
                if (v == 1) {
                    if (decision_level() == 0) {
                        root_satisfied = true;
                        break;
                    }
                    // lit is implied TRUE by ~kept -> kept U {lit} is RUP!
                    kept.push_back(lit);
                    break;
                }
                if (v == 0) {
                    // lit is already FALSE under ~kept -> redundant, drop it!
                    continue;
                }
                kept.push_back(lit);
                trail_lim_.push_back(trail_.size());
                enqueue(neg_of(lit), -1);
                if (propagate() != -1) {
                    // ~kept reached conflict -> kept alone is RUP!
                    break;
                }
            }

            backtrack(0);
            vivify_skip_cidx_ = -1;

            if (root_satisfied) {
                clauses_[cidx].deleted = true;
                emit_delete(old_lits);
                clauses_[cidx].lits.clear();
                if (was_learnt && active_learnts_ > 0) --active_learnts_;
                ++result_.deleted_clauses;
                ++result_.vivified_clauses;
                result_.vivified_lits_removed += old_lits.size();
                any_deleted = true;
                continue;
            }

            if (kept.size() < old_lits.size()) {
                ++result_.vivified_clauses;
                result_.vivified_lits_removed += (old_lits.size() - kept.size());

                if (kept.empty()) {
                    emit_add({});
                    return true;
                }

                // Always emit ADD(strengthened) BEFORE DELETE(old) for DRAT soundness.
                emit_add(kept);
                emit_delete(old_lits);

                clauses_[cidx].deleted = true;
                clauses_[cidx].lits.clear();
                if (was_learnt && active_learnts_ > 0) --active_learnts_;
                ++result_.deleted_clauses;
                any_deleted = true;

                if (kept.size() == 1) {
                    int v = lit_val(kept[0]);
                    if (v == 0) {
                        emit_add({});
                        return true;
                    }
                    if (v == -1) {
                        enqueue(kept[0], -1);
                        if (propagate() != -1) {
                            emit_add({});
                            return true;
                        }
                    }
                } else {
                    int new_lbd = std::min(old_lbd, static_cast<int>(kept.size()));
                    int new_cidx = add_clause(std::move(kept), was_learnt, new_lbd);
                    clauses_[static_cast<std::size_t>(new_cidx)].vivified = true;
                }
            } else {
                clauses_[cidx].vivified = true;
            }
        }

        if (any_deleted) {
            compact_watches();
        }
        return false;
    }

    bool is_locked(int cidx) const {
        const auto& cl = clauses_[static_cast<std::size_t>(cidx)].lits;
        if (cl.empty()) return false;
        int l0 = cl[0];
        return lit_val(l0) == 1 && reason_[static_cast<std::size_t>(var_of(l0))] == cidx;
    }

    // LBD-based learned clause DB reduction with DRAT `d` emission.
    void reduce_db() {
        std::vector<int> candidates;
        candidates.reserve(static_cast<std::size_t>(active_learnts_));
        for (int cidx = 0; cidx < static_cast<int>(clauses_.size()); ++cidx) {
            const auto& c = clauses_[static_cast<std::size_t>(cidx)];
            if (c.learnt && !c.deleted && c.lbd > 2 && c.lits.size() > 2 && !is_locked(cidx)) {
                candidates.push_back(cidx);
            }
        }
        if (candidates.size() < 4) return;

        std::sort(candidates.begin(), candidates.end(), [this](int a, int b) {
            const auto& ca = clauses_[static_cast<std::size_t>(a)];
            const auto& cb = clauses_[static_cast<std::size_t>(b)];
            if (ca.lbd != cb.lbd) return ca.lbd < cb.lbd;
            return ca.lits.size() < cb.lits.size();
        });

        std::size_t keep = candidates.size() / 2;
        for (std::size_t i = keep; i < candidates.size(); ++i) {
            int cidx = candidates[i];
            auto& c = clauses_[static_cast<std::size_t>(cidx)];
            emit_delete(c.lits);
            c.deleted = true;
            c.lits.clear();
            if (active_learnts_ > 0) --active_learnts_;
            ++result_.deleted_clauses;
        }

        compact_watches();
    }
};

inline SolveResultV4 solve_v4_cdcl_inproc(const CNF& cnf,
                                          const SolverV4Config& cfg = SolverV4Config{},
                                          double timeout_ms = 10000.0,
                                          const std::atomic<bool>* cancel_flag = nullptr) {
    CdclV4InprocSolver solver;
    return solver.solve(cnf, cfg, timeout_ms, cancel_flag);
}

} // namespace northstar::solvers
