#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace northstar::oracle {

struct CNF {
    int num_vars = 0;
    std::vector<std::vector<int>> clauses; // DIMACS literals: +v or -v, 1 <= v <= num_vars
};

enum class SolveStatus {
    SAT,
    UNSAT,
    UNKNOWN
};

struct RupProof {
    // Sequence of learned clauses (DIMACS literals) proved via Reverse Unit Propagation,
    // terminating with the empty clause {} (bottom / contradiction).
    std::vector<std::vector<int>> steps;
};

// Independently verifies that `model` satisfies 100% of clauses in `cnf`.
// `model` must be 1-indexed of size `cnf.num_vars + 1`, with entries strictly in {0, 1}.
inline bool verify_sat_model(const CNF& cnf, const std::vector<int>& model) {
    if (cnf.num_vars < 0) {
        return false;
    }
    if (model.size() != static_cast<std::size_t>(cnf.num_vars + 1)) {
        return false;
    }
    for (int v = 1; v <= cnf.num_vars; ++v) {
        if (model[static_cast<std::size_t>(v)] != 0 && model[static_cast<std::size_t>(v)] != 1) {
            return false;
        }
    }
    for (const auto& clause : cnf.clauses) {
        bool satisfied = false;
        for (int lit : clause) {
            int var = std::abs(lit);
            if (var < 1 || var > cnf.num_vars) {
                return false;
            }
            int val = model[static_cast<std::size_t>(var)];
            if ((lit > 0 && val == 1) || (lit < 0 && val == 0)) {
                satisfied = true;
            }
        }
        if (!satisfied) {
            return false;
        }
    }
    return true;
}

namespace detail {

// Independent 2-Watched-Literal BCP engine used solely by the RUP proof checker.
class RupCheckerEngine {
public:
    explicit RupCheckerEngine(int num_vars)
        : num_vars_(num_vars),
          assign_(static_cast<std::size_t>(num_vars + 1), -1),
          watches_(static_cast<std::size_t>(2 * num_vars + 2)) {}

    bool add_original_clause(const std::vector<int>& raw) {
        std::vector<int> cl;
        if (!sanitize_clause(raw, cl)) {
            return false; // invalid literal
        }
        if (is_tautology(cl)) {
            return true; // tautology is always satisfied
        }
        return add_clause_at_root(cl);
    }

    bool init_propagate() {
        if (root_conflict_) {
            return true;
        }
        if (!propagate()) {
            root_conflict_ = true;
        }
        return true;
    }

    // Checks whether `raw` is implied by Reverse Unit Propagation from current clauses,
    // and if so, appends `raw` to the clause database.
    // Returns false if `raw` contains invalid literals or is NOT RUP.
    bool verify_and_add_rup_clause(const std::vector<int>& raw) {
        std::vector<int> cl;
        if (!sanitize_clause(raw, cl)) {
            return false;
        }
        if (root_conflict_) {
            // Formula is already contradictory at root level; any clause (including {}) is RUP.
            return true;
        }
        if (is_tautology(cl)) {
            // ¬(x v ~x) is immediately contradictory; tautology is trivially RUP, no need to add.
            return true;
        }

        const std::size_t saved_trail = trail_.size();
        bool derived_conflict = false;

        // Assume negation of every literal in `cl`.
        for (int lit : cl) {
            int neg_lit = -lit;
            int v = lit_value(neg_lit);
            if (v == 0) {
                derived_conflict = true;
                break;
            }
            if (v == -1) {
                enqueue(neg_lit);
            }
        }

        if (!derived_conflict) {
            if (!propagate()) {
                derived_conflict = true;
            }
        }

        // Backtrack assumptions back to root level.
        backtrack(saved_trail);

        if (!derived_conflict) {
            return false; // NOT RUP -> reject proof!
        }

        // Clause is verified RUP; add it to the root clause database.
        return add_clause_at_root(cl);
    }

private:
    struct Watch {
        int clause_idx;
        int blocker;
    };

    int num_vars_;
    bool root_conflict_ = false;
    std::vector<int8_t> assign_; // -1 = unassigned, 0 = false, 1 = true
    std::vector<int> trail_;
    std::size_t qhead_ = 0;
    std::vector<std::vector<int>> clauses_;
    std::vector<std::vector<Watch>> watches_;

    static inline std::size_t lit_index(int lit) {
        int var = std::abs(lit);
        return static_cast<std::size_t>(2 * var + (lit < 0 ? 1 : 0));
    }

    inline int lit_value(int lit) const {
        int var = std::abs(lit);
        int8_t val = assign_[static_cast<std::size_t>(var)];
        if (val == -1) {
            return -1;
        }
        return (lit > 0) ? static_cast<int>(val) : (1 - static_cast<int>(val));
    }

    inline void enqueue(int lit) {
        int var = std::abs(lit);
        assign_[static_cast<std::size_t>(var)] = (lit > 0) ? 1 : 0;
        trail_.push_back(lit);
    }

    inline void backtrack(std::size_t target_size) {
        while (trail_.size() > target_size) {
            int lit = trail_.back();
            trail_.pop_back();
            assign_[static_cast<std::size_t>(std::abs(lit))] = -1;
        }
        qhead_ = target_size;
    }

    bool sanitize_clause(const std::vector<int>& raw, std::vector<int>& out) const {
        out.clear();
        out.reserve(raw.size());
        for (int lit : raw) {
            int var = std::abs(lit);
            if (var < 1 || var > num_vars_) {
                return false;
            }
            out.push_back(lit);
        }
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return true;
    }

    static bool is_tautology(const std::vector<int>& sorted_unique) {
        for (int lit : sorted_unique) {
            if (lit > 0 && std::binary_search(sorted_unique.begin(), sorted_unique.end(), -lit)) {
                return true;
            }
        }
        return false;
    }

    bool add_clause_at_root(const std::vector<int>& cl) {
        if (root_conflict_) {
            return true;
        }
        // Filter against permanent level-0 assignments.
        std::vector<int> reduced;
        reduced.reserve(cl.size());
        for (int lit : cl) {
            int v = lit_value(lit);
            if (v == 1) {
                return true; // already satisfied at root level
            }
            if (v == -1) {
                reduced.push_back(lit);
            }
        }
        if (reduced.empty()) {
            root_conflict_ = true;
            return true;
        }
        if (reduced.size() == 1) {
            enqueue(reduced[0]);
            if (!propagate()) {
                root_conflict_ = true;
            }
            return true;
        }
        int cidx = static_cast<int>(clauses_.size());
        int w0 = reduced[0];
        int w1 = reduced[1];
        clauses_.push_back(std::move(reduced));
        watches_[lit_index(-w0)].push_back({cidx, w1});
        watches_[lit_index(-w1)].push_back({cidx, w0});
        return true;
    }

    // Returns false if a conflict is found, true otherwise.
    bool propagate() {
        while (qhead_ < trail_.size()) {
            int p = trail_[qhead_++];
            auto& ws = watches_[lit_index(p)];
            std::size_t i = 0;
            std::size_t j = 0;
            while (i < ws.size()) {
                Watch w = ws[i];
                if (lit_value(w.blocker) == 1) {
                    ws[j++] = w;
                    ++i;
                    continue;
                }
                auto& cl = clauses_[static_cast<std::size_t>(w.clause_idx)];
                int false_lit = -p;
                if (cl[0] == false_lit) {
                    cl[0] = cl[1];
                    cl[1] = false_lit;
                }
                int first = cl[0];
                if (lit_value(first) == 1) {
                    ws[j++] = {w.clause_idx, first};
                    ++i;
                    continue;
                }
                bool found_new_watch = false;
                for (std::size_t k = 2; k < cl.size(); ++k) {
                    if (lit_value(cl[k]) != 0) {
                        cl[1] = cl[k];
                        cl[k] = false_lit;
                        watches_[lit_index(-cl[1])].push_back({w.clause_idx, first});
                        found_new_watch = true;
                        break;
                    }
                }
                if (found_new_watch) {
                    ++i;
                    continue;
                }
                // Clause is unit or conflicting.
                ws[j++] = {w.clause_idx, first};
                ++i;
                if (lit_value(first) == 0) {
                    // Conflict: copy remaining watches and return false.
                    while (i < ws.size()) {
                        ws[j++] = ws[i++];
                    }
                    ws.resize(j);
                    qhead_ = trail_.size();
                    return false;
                }
                enqueue(first);
            }
            ws.resize(j);
        }
        return true;
    }
};

} // namespace detail

// Independently verifies a Reverse Unit Propagation (RUP) UNSAT proof.
// Returns true ONLY if every step in `proof.steps` is validly implied by unit propagation
// from `cnf` + prior proof steps AND the proof terminates in the empty clause `{}`.
inline bool verify_rup_proof(const CNF& cnf, const RupProof& proof) {
    if (cnf.num_vars < 0) {
        return false;
    }
    if (proof.steps.empty() || !proof.steps.back().empty()) {
        return false;
    }

    detail::RupCheckerEngine engine(cnf.num_vars);
    for (const auto& clause : cnf.clauses) {
        if (!engine.add_original_clause(clause)) {
            return false;
        }
    }
    engine.init_propagate();

    for (std::size_t idx = 0; idx < proof.steps.size(); ++idx) {
        const auto& step = proof.steps[idx];
        if (!engine.verify_and_add_rup_clause(step)) {
            return false;
        }
        if (step.empty()) {
            // Reached verified empty clause (bottom).
            return true;
        }
    }
    return false;
}

} // namespace northstar::oracle
