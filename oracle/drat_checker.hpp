#pragma once

#include "sat_oracle.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace northstar::oracle {

enum class DratAction {
    ADD,
    DELETE
};

struct DratStep {
    DratAction action = DratAction::ADD;
    std::vector<int> clause; // DIMACS literals; for RAT, clause[0] is the pivot literal.
};

struct DratProof {
    std::vector<DratStep> steps;
};

struct DratCheckStats {
    uint64_t rup_additions = 0;
    uint64_t rat_additions = 0;
    uint64_t deletions = 0;
    uint64_t total_steps = 0;
};

namespace detail_drat {

// Independent 2-Watched-Literal BCP + RUP + RAT + Deletion engine.
// Zero dependency on any solver code; guarantees zero false positives.
class DratCheckerEngine {
public:
    explicit DratCheckerEngine(int num_vars) {
        ensure_var(num_vars);
    }

    bool add_original_clause(const std::vector<int>& raw, int max_cnf_var) {
        std::vector<int> cl;
        if (!sanitize_clause(raw, cl, max_cnf_var, true)) {
            return false;
        }
        if (is_tautology(cl)) {
            return true;
        }
        return add_clause_at_root(cl);
    }

    void init_propagate() {
        if (root_conflict_) {
            return;
        }
        if (!propagate()) {
            root_conflict_ = true;
        }
    }

    // Verifies that `raw` is either RUP or RAT (on pivot `raw[0]`) under the current
    // active clause database, and if so adds it.
    bool verify_and_add_clause(const std::vector<int>& raw, bool& out_was_rat) {
        out_was_rat = false;
        int pivot = raw.empty() ? 0 : raw[0];

        std::vector<int> cl;
        if (!sanitize_clause(raw, cl, 0, false)) {
            return false;
        }
        for (int lit : cl) {
            ensure_var(std::abs(lit));
        }

        if (root_conflict_) {
            return true;
        }
        if (is_tautology(cl)) {
            return true;
        }

        const bool pivot_falsified_at_root = (pivot != 0) && (lit_value(pivot) == 0);
        const std::size_t saved_trail = trail_.size();
        bool derived_conflict = false;

        // Step 1: Reverse Unit Propagation (RUP) check.
        // Assume ~C (negation of every literal in `cl`) and propagate.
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

        if (derived_conflict) {
            backtrack(saved_trail);
            return add_clause_at_root(cl);
        }

        // Step 2: Resolution Asymmetric Tautology (RAT) check on `pivot = raw[0]`.
        // Empty clause cannot be RAT.
        if (cl.empty() || pivot == 0 || pivot_falsified_at_root) {
            backtrack(saved_trail);
            return false;
        }

        const int neg_pivot = -pivot;
        const std::size_t rat_base_trail = trail_.size();

        for (const auto& rec : clauses_) {
            if (rec.deleted) {
                continue;
            }
            if (!std::binary_search(rec.canonical.begin(), rec.canonical.end(), neg_pivot)) {
                continue;
            }

            // Check that resolvent R = (C \ {pivot}) U (D \ {-pivot}) is RUP.
            // Since ~C is already propagated on trail_, we only need to assume ~(D \ {-pivot}).
            bool res_conflict = false;
            for (int dlit : rec.canonical) {
                if (dlit == neg_pivot) {
                    continue;
                }
                int neg_dlit = -dlit;
                int v = lit_value(neg_dlit);
                if (v == 0) {
                    // Either tautology (dlit in ~C) or dlit implied true by ~C -> conflict!
                    res_conflict = true;
                    break;
                }
                if (v == -1) {
                    enqueue(neg_dlit);
                }
            }

            if (!res_conflict) {
                if (!propagate()) {
                    res_conflict = true;
                }
            }

            backtrack(rat_base_trail);

            if (!res_conflict) {
                // RAT check failed on this clause D -> reject proof!
                backtrack(saved_trail);
                return false;
            }
        }

        backtrack(saved_trail);
        out_was_rat = true;
        return add_clause_at_root(cl);
    }

    // Deletes one matching active clause from the database.
    bool delete_clause(const std::vector<int>& raw) {
        std::vector<int> cl;
        if (!sanitize_clause(raw, cl, 0, false)) {
            return false;
        }
        if (cl.size() < 2) {
            // Unit clauses already propagated at level 0; deleting them is a no-op in DRAT.
            return true;
        }
        uint64_t h = hash_clause(cl);
        auto it = clause_table_.find(h);
        if (it == clause_table_.end()) {
            return true;
        }
        auto& bucket = it->second;
        for (std::size_t i = 0; i < bucket.size(); ++i) {
            int cidx = bucket[i];
            auto& rec = clauses_[static_cast<std::size_t>(cidx)];
            if (!rec.deleted && rec.canonical == cl) {
                rec.deleted = true;
                bucket[i] = bucket.back();
                bucket.pop_back();
                return true;
            }
        }
        return true;
    }

private:
    struct ClauseRec {
        std::vector<int> lits;      // watch-ordered literals (lits[0], lits[1] watched)
        std::vector<int> canonical; // sorted unique literals for exact deletion & RAT lookup
        bool deleted = false;
    };

    struct Watch {
        int clause_idx;
        int blocker;
    };

    int num_vars_ = 0;
    bool root_conflict_ = false;
    std::vector<int8_t> assign_;
    std::vector<int> trail_;
    std::size_t qhead_ = 0;
    std::vector<ClauseRec> clauses_;
    std::vector<std::vector<Watch>> watches_;
    std::unordered_map<uint64_t, std::vector<int>> clause_table_;

    void ensure_var(int v) {
        if (v <= num_vars_) {
            return;
        }
        num_vars_ = v;
        assign_.resize(static_cast<std::size_t>(num_vars_ + 1), -1);
        watches_.resize(static_cast<std::size_t>(2 * num_vars_ + 2));
    }

    static inline std::size_t lit_index(int lit) {
        int var = std::abs(lit);
        return static_cast<std::size_t>(2 * var + (lit < 0 ? 1 : 0));
    }

    inline int lit_value(int lit) const {
        int var = std::abs(lit);
        if (var > num_vars_) {
            return -1;
        }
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

    static bool sanitize_clause(const std::vector<int>& raw,
                                std::vector<int>& out,
                                int max_var,
                                bool enforce_max_var) {
        out.clear();
        out.reserve(raw.size());
        for (int lit : raw) {
            if (lit == 0) {
                return false;
            }
            int var = std::abs(lit);
            if (var < 1 || var > 10000000) {
                return false;
            }
            if (enforce_max_var && var > max_var) {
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

    static uint64_t hash_clause(const std::vector<int>& canonical) {
        uint64_t h = 14695981039346656037ULL;
        for (int lit : canonical) {
            uint64_t x = static_cast<uint64_t>(static_cast<uint32_t>(lit));
            h ^= x;
            h *= 1099511628211ULL;
        }
        return h;
    }

    bool add_clause_at_root(const std::vector<int>& canonical) {
        if (root_conflict_) {
            return true;
        }
        std::vector<int> unassigned;
        std::vector<int> falsified;
        unassigned.reserve(canonical.size());
        for (int lit : canonical) {
            int v = lit_value(lit);
            if (v == 1) {
                return true; // already satisfied at root level
            }
            if (v == -1) {
                unassigned.push_back(lit);
            } else {
                falsified.push_back(lit);
            }
        }
        if (unassigned.empty()) {
            root_conflict_ = true;
            return true;
        }
        if (unassigned.size() == 1) {
            enqueue(unassigned[0]);
            if (!propagate()) {
                root_conflict_ = true;
            }
            return true;
        }

        // Put two unassigned literals in positions 0 and 1 for 2-watched literals,
        // and preserve full canonical clause for exact deletion and RAT resolution.
        std::vector<int> watch_lits;
        watch_lits.reserve(canonical.size());
        for (int lit : unassigned) {
            watch_lits.push_back(lit);
        }
        for (int lit : falsified) {
            watch_lits.push_back(lit);
        }

        int cidx = static_cast<int>(clauses_.size());
        int w0 = watch_lits[0];
        int w1 = watch_lits[1];
        clauses_.push_back({std::move(watch_lits), canonical, false});
        watches_[lit_index(-w0)].push_back({cidx, w1});
        watches_[lit_index(-w1)].push_back({cidx, w0});
        clause_table_[hash_clause(canonical)].push_back(cidx);
        return true;
    }

    bool propagate() {
        while (qhead_ < trail_.size()) {
            int p = trail_[qhead_++];
            auto& ws = watches_[lit_index(p)];
            std::size_t i = 0;
            std::size_t j = 0;
            while (i < ws.size()) {
                Watch w = ws[i];
                auto& rec = clauses_[static_cast<std::size_t>(w.clause_idx)];
                if (rec.deleted) {
                    ++i;
                    continue;
                }
                if (lit_value(w.blocker) == 1) {
                    ws[j++] = w;
                    ++i;
                    continue;
                }
                auto& cl = rec.lits;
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
                ws[j++] = {w.clause_idx, first};
                ++i;
                if (lit_value(first) == 0) {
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

} // namespace detail_drat

// Independently verifies a DRAT (Deletion Resolution Asymmetric Tautology) UNSAT proof.
// Returns true ONLY if every ADD step is validly RUP or RAT (pivot = clause[0]) under the
// active (non-deleted) clause database AND the proof derives the empty clause `{}`.
inline bool verify_drat_proof(const CNF& cnf,
                              const DratProof& proof,
                              DratCheckStats* stats = nullptr) {
    if (stats) {
        *stats = DratCheckStats{};
    }
    if (cnf.num_vars < 0) {
        return false;
    }
    if (proof.steps.empty()) {
        return false;
    }

    detail_drat::DratCheckerEngine engine(cnf.num_vars);
    for (const auto& clause : cnf.clauses) {
        if (!engine.add_original_clause(clause, cnf.num_vars)) {
            return false;
        }
    }
    engine.init_propagate();

    for (const auto& step : proof.steps) {
        if (stats) {
            ++stats->total_steps;
        }
        if (step.action == DratAction::DELETE) {
            if (!engine.delete_clause(step.clause)) {
                return false;
            }
            if (stats) {
                ++stats->deletions;
            }
        } else {
            bool was_rat = false;
            if (!engine.verify_and_add_clause(step.clause, was_rat)) {
                return false;
            }
            if (stats) {
                if (was_rat) {
                    ++stats->rat_additions;
                } else {
                    ++stats->rup_additions;
                }
            }
            if (step.clause.empty()) {
                return true;
            }
        }
    }
    return false;
}

// Convenience helper: converts a legacy RupProof into a DratProof for cross-verification.
inline DratProof rup_to_drat(const RupProof& rup) {
    DratProof drat;
    drat.steps.reserve(rup.steps.size());
    for (const auto& cl : rup.steps) {
        drat.steps.push_back({DratAction::ADD, cl});
    }
    return drat;
}

} // namespace northstar::oracle
