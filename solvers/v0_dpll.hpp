#pragma once

#include "solver_common.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace northstar::solvers {

class DpllV0Solver {
public:
    SolveResult solve(const CNF& cnf, double timeout_ms = 2000.0) {
        auto start = std::chrono::steady_clock::now();
        start_time_ = start;
        timeout_ms_ = timeout_ms;
        timed_out_ = false;
        cnf_ = &cnf;
        num_vars_ = cnf.num_vars;
        assign_.assign(static_cast<std::size_t>(num_vars_ + 1), -1);
        trail_.clear();
        decisions_.clear();
        result_ = SolveResult{};

        // Check for empty clause immediately.
        for (const auto& cl : cnf.clauses) {
            if (cl.empty()) {
                result_.status = SolveStatus::UNSAT;
                result_.rup_proof.steps.push_back({});
                result_.solve_ms = elapsed_ms(start);
                return result_;
            }
        }

        bool sat = dpll();
        result_.solve_ms = elapsed_ms(start);
        if (timed_out_) {
            result_.status = SolveStatus::UNKNOWN;
            result_.rup_proof.steps.clear();
            return result_;
        }
        if (sat) {
            result_.status = SolveStatus::SAT;
            result_.model.assign(static_cast<std::size_t>(num_vars_ + 1), 0);
            for (int v = 1; v <= num_vars_; ++v) {
                int8_t a = assign_[static_cast<std::size_t>(v)];
                result_.model[static_cast<std::size_t>(v)] = (a == 1) ? 1 : 0;
            }
            result_.rup_proof.steps.clear();
        } else {
            result_.status = SolveStatus::UNSAT;
        }
        return result_;
    }

private:
    const CNF* cnf_ = nullptr;
    int num_vars_ = 0;
    std::vector<int8_t> assign_; // -1 = unassigned, 0 = false, 1 = true
    std::vector<int> trail_;
    std::vector<int> decisions_;
    SolveResult result_;
    std::chrono::steady_clock::time_point start_time_;
    double timeout_ms_ = 2000.0;
    bool timed_out_ = false;

    inline int lit_val(int lit) const {
        int8_t a = assign_[static_cast<std::size_t>(std::abs(lit))];
        if (a == -1) return -1;
        return (lit > 0) ? static_cast<int>(a) : (1 - static_cast<int>(a));
    }

    inline void assign_lit(int lit) {
        assign_[static_cast<std::size_t>(std::abs(lit))] = (lit > 0) ? 1 : 0;
        trail_.push_back(lit);
    }

    inline void backtrack(std::size_t saved_size) {
        while (trail_.size() > saved_size) {
            int lit = trail_.back();
            trail_.pop_back();
            assign_[static_cast<std::size_t>(std::abs(lit))] = -1;
        }
    }

    void emit_negated_decisions() {
        std::vector<int> cl;
        cl.reserve(decisions_.size());
        for (int d : decisions_) {
            cl.push_back(-d);
        }
        result_.rup_proof.steps.push_back(std::move(cl));
    }

    // Naive full-scan unit propagation (classic DPLL baseline).
    bool unit_propagate() {
        bool changed = true;
        while (changed) {
            changed = false;
            for (const auto& cl : cnf_->clauses) {
                int unassigned_count = 0;
                int last_unassigned = 0;
                bool satisfied = false;
                for (int lit : cl) {
                    int v = lit_val(lit);
                    if (v == 1) {
                        satisfied = true;
                        break;
                    }
                    if (v == -1) {
                        ++unassigned_count;
                        last_unassigned = lit;
                    }
                }
                if (satisfied) continue;
                if (unassigned_count == 0) {
                    return false; // conflict
                }
                if (unassigned_count == 1) {
                    assign_lit(last_unassigned);
                    ++result_.propagations;
                    changed = true;
                }
            }
        }
        return true;
    }

    bool dpll() {
        if (timed_out_) return false;
        if ((result_.conflicts & 255ULL) == 0 && result_.conflicts > 0) {
            if (elapsed_ms(start_time_) > timeout_ms_) {
                timed_out_ = true;
                return false;
            }
        }

        if (!unit_propagate()) {
            ++result_.conflicts;
            emit_negated_decisions();
            return false;
        }

        // Pick first unassigned variable.
        int pick_var = 0;
        for (int v = 1; v <= num_vars_; ++v) {
            if (assign_[static_cast<std::size_t>(v)] == -1) {
                pick_var = v;
                break;
            }
        }
        if (pick_var == 0) {
            return true; // All variables assigned without conflict -> SAT
        }

        // Branch +pick_var
        {
            std::size_t saved = trail_.size();
            ++result_.decisions;
            decisions_.push_back(pick_var);
            assign_lit(pick_var);
            if (dpll()) {
                return true;
            }
            decisions_.pop_back();
            backtrack(saved);
            if (timed_out_) return false;
        }

        // Branch -pick_var
        {
            std::size_t saved = trail_.size();
            ++result_.decisions;
            decisions_.push_back(-pick_var);
            assign_lit(-pick_var);
            if (dpll()) {
                return true;
            }
            decisions_.pop_back();
            backtrack(saved);
            if (timed_out_) return false;
        }

        // Both branches UNSAT: emit resolving RUP clause for current decision prefix.
        emit_negated_decisions();
        return false;
    }
};

inline SolveResult solve_v0_dpll(const CNF& cnf, double timeout_ms = 2000.0) {
    DpllV0Solver solver;
    return solver.solve(cnf, timeout_ms);
}

} // namespace northstar::solvers
