#pragma once

#include "solver_common.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace northstar::solvers {

class CdclV1Solver {
public:
    SolveResult solve(const CNF& cnf, double timeout_ms = 10000.0) {
        auto start = std::chrono::steady_clock::now();
        num_vars_ = cnf.num_vars;
        assign_.assign(static_cast<std::size_t>(num_vars_), -1);
        level_.assign(static_cast<std::size_t>(num_vars_), 0);
        reason_.assign(static_cast<std::size_t>(num_vars_), -1);
        seen_.assign(static_cast<std::size_t>(num_vars_), 0);
        watches_.assign(static_cast<std::size_t>(2 * num_vars_), {});
        clauses_.clear();
        trail_.clear();
        trail_lim_.clear();
        qhead_ = 0;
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
                add_clause(std::move(cl));
            }
        }

        if (unsat_init || propagate() != -1) {
            result_.status = SolveStatus::UNSAT;
            result_.rup_proof.steps.push_back({});
            result_.solve_ms = elapsed_ms(start);
            return result_;
        }

        std::vector<int> learnt;
        int next_pick_hint = 0;

        while (true) {
            int confl = propagate();
            if (confl != -1) {
                ++result_.conflicts;
                if (decision_level() == 0) {
                    result_.status = SolveStatus::UNSAT;
                    result_.rup_proof.steps.push_back({});
                    result_.solve_ms = elapsed_ms(start);
                    return result_;
                }
                int bt_level = 0;
                analyze(confl, learnt, bt_level);

                // Emit RUP proof step in DIMACS format.
                std::vector<int> dimacs_learnt;
                dimacs_learnt.reserve(learnt.size());
                for (int l : learnt) {
                    dimacs_learnt.push_back(to_dimacs(l));
                }
                result_.rup_proof.steps.push_back(std::move(dimacs_learnt));
                ++result_.learned_clauses;

                backtrack(bt_level);
                next_pick_hint = 0;

                if (learnt.size() == 1) {
                    enqueue(learnt[0], -1);
                } else {
                    int cidx = add_clause(learnt);
                    enqueue(learnt[0], cidx);
                }

                if ((result_.conflicts & 1023ULL) == 0 && elapsed_ms(start) > timeout_ms) {
                    result_.status = SolveStatus::UNKNOWN;
                    result_.rup_proof.steps.clear();
                    result_.solve_ms = elapsed_ms(start);
                    return result_;
                }
            } else {
                int pick_var = -1;
                for (int v = next_pick_hint; v < num_vars_; ++v) {
                    if (assign_[static_cast<std::size_t>(v)] == -1) {
                        pick_var = v;
                        next_pick_hint = v + 1;
                        break;
                    }
                }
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
                enqueue(2 * pick_var, -1); // positive polarity
            }
        }
    }

private:
    struct Watch {
        int cidx;
        int blocker;
    };

    int num_vars_ = 0;
    std::vector<int8_t> assign_;
    std::vector<int> level_;
    std::vector<int> reason_;
    std::vector<uint8_t> seen_;
    std::vector<std::vector<int>> clauses_;
    std::vector<std::vector<Watch>> watches_;
    std::vector<int> trail_;
    std::vector<std::size_t> trail_lim_;
    std::size_t qhead_ = 0;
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

    int add_clause(std::vector<int> cl) {
        int cidx = static_cast<int>(clauses_.size());
        int w0 = cl[0];
        int w1 = cl[1];
        clauses_.push_back(std::move(cl));
        watches_[static_cast<std::size_t>(neg_of(w0))].push_back({cidx, w1});
        watches_[static_cast<std::size_t>(neg_of(w1))].push_back({cidx, w0});
        return cidx;
    }

    void backtrack(int target_level) {
        if (decision_level() <= target_level) return;
        std::size_t target_size = trail_lim_[static_cast<std::size_t>(target_level)];
        while (trail_.size() > target_size) {
            int l = trail_.back();
            trail_.pop_back();
            int v = var_of(l);
            assign_[static_cast<std::size_t>(v)] = -1;
            reason_[static_cast<std::size_t>(v)] = -1;
        }
        trail_lim_.resize(static_cast<std::size_t>(target_level));
        qhead_ = trail_.size();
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
                auto& cl = clauses_[static_cast<std::size_t>(w.cidx)];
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

    void analyze(int confl_idx, std::vector<int>& out_learnt, int& out_btlevel) {
        out_learnt.clear();
        out_learnt.push_back(0); // asserting literal slot
        int pathC = 0;
        int p = -1;
        int cur_level = decision_level();
        int idx = static_cast<int>(trail_.size()) - 1;

        do {
            const auto& cl = clauses_[static_cast<std::size_t>(confl_idx)];
            std::size_t start_i = (p == -1) ? 0 : 1;
            for (std::size_t i = start_i; i < cl.size(); ++i) {
                int q = cl[i];
                int v = var_of(q);
                if (!seen_[static_cast<std::size_t>(v)] && level_[static_cast<std::size_t>(v)] > 0) {
                    seen_[static_cast<std::size_t>(v)] = 1;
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

        for (std::size_t i = 1; i < out_learnt.size(); ++i) {
            seen_[static_cast<std::size_t>(var_of(out_learnt[i]))] = 0;
        }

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
};

inline SolveResult solve_v1_cdcl_wl(const CNF& cnf, double timeout_ms = 10000.0) {
    CdclV1Solver solver;
    return solver.solve(cnf, timeout_ms);
}

} // namespace northstar::solvers
