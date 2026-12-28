#pragma once

#include "solver_common.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <vector>

namespace northstar::solvers {

enum class InitPolarity {
    FALSE_PHASE,
    TRUE_PHASE,
    ALTERNATING,
    RANDOM
};

struct SolverV2Config {
    double var_decay = 0.95;
    uint64_t restart_base = 100;
    InitPolarity init_polarity = InitPolarity::FALSE_PHASE;
    double random_var_freq = 0.0;
    uint64_t seed = 1;
    bool enable_clause_minimization = true;
    uint64_t initial_reduce_limit = 2000;
    uint64_t reduce_increment = 300;
    bool use_vsids = true;
    bool enable_restarts = true;
};

namespace detail_v2 {

// Binary max-heap indexed by variable id [0 .. num_vars - 1], ordered by activity[v].
class VarOrderHeap {
public:
    void init(int num_vars, const std::vector<double>* activity) {
        activity_ = activity;
        heap_.resize(static_cast<std::size_t>(num_vars));
        pos_.resize(static_cast<std::size_t>(num_vars));
        for (int v = 0; v < num_vars; ++v) {
            heap_[static_cast<std::size_t>(v)] = v;
            pos_[static_cast<std::size_t>(v)] = v;
        }
    }

    inline bool empty() const { return heap_.empty(); }

    inline bool in_heap(int v) const {
        return pos_[static_cast<std::size_t>(v)] != -1;
    }

    inline void insert(int v) {
        if (in_heap(v)) return;
        int idx = static_cast<int>(heap_.size());
        pos_[static_cast<std::size_t>(v)] = idx;
        heap_.push_back(v);
        sift_up(idx);
    }

    inline void decrease_key_or_update(int v) {
        if (in_heap(v)) {
            sift_up(pos_[static_cast<std::size_t>(v)]);
        }
    }

    inline int pop_max() {
        int top = heap_[0];
        int last = heap_.back();
        heap_.pop_back();
        pos_[static_cast<std::size_t>(top)] = -1;
        if (!heap_.empty()) {
            heap_[0] = last;
            pos_[static_cast<std::size_t>(last)] = 0;
            sift_down(0);
        }
        return top;
    }

private:
    const std::vector<double>* activity_ = nullptr;
    std::vector<int> heap_;
    std::vector<int> pos_;

    inline bool higher(int u, int v) const {
        double au = (*activity_)[static_cast<std::size_t>(u)];
        double av = (*activity_)[static_cast<std::size_t>(v)];
        if (au != av) return au > av;
        return u < v;
    }

    inline void sift_up(int i) {
        int v = heap_[static_cast<std::size_t>(i)];
        while (i > 0) {
            int p = (i - 1) >> 1;
            int pv = heap_[static_cast<std::size_t>(p)];
            if (!higher(v, pv)) break;
            heap_[static_cast<std::size_t>(i)] = pv;
            pos_[static_cast<std::size_t>(pv)] = i;
            i = p;
        }
        heap_[static_cast<std::size_t>(i)] = v;
        pos_[static_cast<std::size_t>(v)] = i;
    }

    inline void sift_down(int i) {
        int n = static_cast<int>(heap_.size());
        int v = heap_[static_cast<std::size_t>(i)];
        while (true) {
            int l = (i << 1) + 1;
            if (l >= n) break;
            int r = l + 1;
            int best = l;
            if (r < n && higher(heap_[static_cast<std::size_t>(r)], heap_[static_cast<std::size_t>(l)])) {
                best = r;
            }
            if (!higher(heap_[static_cast<std::size_t>(best)], v)) break;
            int bv = heap_[static_cast<std::size_t>(best)];
            heap_[static_cast<std::size_t>(i)] = bv;
            pos_[static_cast<std::size_t>(bv)] = i;
            i = best;
        }
        heap_[static_cast<std::size_t>(i)] = v;
        pos_[static_cast<std::size_t>(v)] = i;
    }
};

// Luby sequence: 1, 1, 2, 1, 1, 2, 4, 1, 1, 2, 1, 1, 2, 4, 8, ...
inline uint64_t luby_seq(uint64_t x) {
    uint64_t size = 1;
    uint64_t seq = 0;
    while (size < x + 1) {
        ++seq;
        size = 2 * size + 1;
    }
    while (size - 1 != x) {
        size = (size - 1) >> 1;
        --seq;
        x = x % size;
    }
    return 1ULL << seq;
}

} // namespace detail_v2

class CdclV2Solver {
public:
    SolveResult solve(const CNF& cnf,
                      const SolverV2Config& cfg = SolverV2Config{},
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
        result_ = SolveResult{};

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
            result_.rup_proof.steps.push_back({});
            result_.solve_ms = elapsed_ms(start);
            return result_;
        }

        // Initialize EVSIDS heap after level-0 propagation.
        order_heap_.init(num_vars_, &activity_);

        uint64_t restart_idx = 0;
        uint64_t conflicts_since_restart = 0;
        uint64_t next_restart_limit = detail_v2::luby_seq(restart_idx) * cfg_.restart_base;

        std::vector<int> learnt;

        while (true) {
            int confl = propagate();
            if (confl != -1) {
                ++result_.conflicts;
                ++conflicts_since_restart;

                if (decision_level() == 0) {
                    result_.status = SolveStatus::UNSAT;
                    result_.rup_proof.steps.push_back({});
                    result_.solve_ms = elapsed_ms(start);
                    return result_;
                }

                int bt_level = 0;
                int lbd = 0;
                analyze(confl, learnt, bt_level, lbd);

                // Emit RUP proof step in DIMACS format.
                std::vector<int> dimacs_learnt;
                dimacs_learnt.reserve(learnt.size());
                for (int l : learnt) {
                    dimacs_learnt.push_back(to_dimacs(l));
                }
                result_.rup_proof.steps.push_back(std::move(dimacs_learnt));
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
                        result_.rup_proof.steps.clear();
                        result_.solve_ms = elapsed_ms(start);
                        return result_;
                    }
                    if (elapsed_ms(start) > timeout_ms) {
                        result_.status = SolveStatus::UNKNOWN;
                        result_.rup_proof.steps.clear();
                        result_.solve_ms = elapsed_ms(start);
                        return result_;
                    }
                }

                // Luby restart check.
                if (cfg_.enable_restarts && conflicts_since_restart >= next_restart_limit) {
                    ++result_.restarts;
                    ++restart_idx;
                    conflicts_since_restart = 0;
                    next_restart_limit = detail_v2::luby_seq(restart_idx) * cfg_.restart_base;
                    backtrack(0);

                    if (active_learnts_ >= reduce_limit_) {
                        reduce_db();
                        reduce_limit_ += cfg_.reduce_increment;
                    }
                }
            } else {
                // Periodic DB reduction if we haven't restarted recently.
                if (active_learnts_ >= reduce_limit_ * 2) {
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
                    result_.rup_proof.steps.clear();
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
    };

    struct Watch {
        int cidx;
        int blocker;
    };

    SolverV2Config cfg_;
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
    uint64_t reduce_limit_ = 2000;

    SolveResult result_;

    static inline int from_dimacs(int dl) {
        return (dl > 0) ? (2 * (dl - 1)) : (2 * (-dl - 1) + 1);
    }

    static inline int to_dimacs(int l) {
        int v = (l >> 1) + 1;
        return (l & 1) ? -v : v;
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
        clauses_.push_back({std::move(lits), lbd, learnt, false});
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
            saved_phase_[static_cast<std::size_t>(v)] = assign_[static_cast<std::size_t>(v)];
            assign_[static_cast<std::size_t>(v)] = -1;
            reason_[static_cast<std::size_t>(v)] = -1;
            order_heap_.insert(v);
        }
        trail_lim_.resize(static_cast<std::size_t>(target_level));
        qhead_ = trail_.size();
    }

    int pick_branch_var() {
        if (!cfg_.use_vsids) {
            for (int v = 0; v < num_vars_; ++v) {
                if (assign_[static_cast<std::size_t>(v)] == -1) {
                    return v;
                }
            }
            return -1;
        }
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
                if (lit_val(w.blocker) == 1) {
                    ws[j++] = w;
                    ++i;
                    continue;
                }
                auto& cl_obj = clauses_[static_cast<std::size_t>(w.cidx)];
                if (cl_obj.deleted) {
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

        // Local 1-level clause minimization (preserves RUP!).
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

    bool is_locked(int cidx) const {
        const auto& cl = clauses_[static_cast<std::size_t>(cidx)].lits;
        if (cl.empty()) return false;
        int l0 = cl[0];
        return lit_val(l0) == 1 && reason_[static_cast<std::size_t>(var_of(l0))] == cidx;
    }

    // LBD (Glue) clause database reduction: keeps glue clauses (LBD <= 2) & binary clauses,
    // removes the worst half of non-locked learned clauses.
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
            clauses_[static_cast<std::size_t>(cidx)].deleted = true;
            clauses_[static_cast<std::size_t>(cidx)].lits.clear();
            if (active_learnts_ > 0) --active_learnts_;
        }

        // Compact watch lists.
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
};

inline SolveResult solve_v2_vsids_luby(const CNF& cnf,
                                       const SolverV2Config& cfg = SolverV2Config{},
                                       double timeout_ms = 10000.0,
                                       const std::atomic<bool>* cancel_flag = nullptr) {
    CdclV2Solver solver;
    return solver.solve(cnf, cfg, timeout_ms, cancel_flag);
}

} // namespace northstar::solvers
