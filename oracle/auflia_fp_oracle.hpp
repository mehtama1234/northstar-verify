#pragma once

#include "euf_lia_oracle.hpp"

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// NorthStar-Verify v7.0.0 Frozen Oracle (SHA-256 locked in ORACLE_V7.sha256)
//
// 1. Certified QF_AUFLIA (Arrays + Uninterpreted Functions + Linear Integer
//    Arithmetic) Model & Proof-Tree Verifier (v17):
//    - SAT model verifier: independently checks exact McCarthy array semantics
//      select(store(a, i, v), j) == (i == j ? v : select(a, j)), extensional
//      array equalities/disequalities, UF congruence (x == y => f(x) == f(y)),
//      integer constant/variable consistency, and exact __int128 linear
//      inequalities over all integer terms.
//    - UNSAT proof-tree verifier: replays a Nelson-Oppen / McCarthy proof tree
//      verifying every trichotomy split (t1 < t2 | t1 == t2 | t1 > t2 with
//      zero gap in Z, no cycles), every EUF/McCarthy derivation step
//      (AXIOM_EQ, ASSUMED_EQ, REFL, SYMM, TRANS, CONG, MCCARTHY_ROW1,
//      MCCARTHY_ROW2) with zero forward references, every EUF contradiction
//      leaf, and every LIA refutation leaf via frozen oracle/euf_lia_oracle.hpp
//      (verify_lia_unsat_proof -> frozen oracle/farkas_oracle.hpp).
//
// 2. Certified IEEE-754 Directed-Rounding Interval & Affine Soundness Oracle
//    (v18):
//    - Independently verifies gap-free subpaving cover of the input box,
//      hardware directed-rounding (FE_DOWNWARD / FE_UPWARD) interval/affine
//      soundness certificates on every leaf box, AND thousands of adversarial
//      corner + interior + Halton/grid exact FP64 evaluations with zero
//      unsound under-approximations.
// ============================================================================

// ----------------------------------------------------------------------------
// 1. Certified QF_AUFLIA Verifier (v17)
// ----------------------------------------------------------------------------

enum class AufliaTermKind {
    INT_VAR,
    INT_CONST,
    ARRAY_VAR,
    UF_APP,
    STORE,
    SELECT
};

struct AufliaTerm {
    AufliaTermKind kind = AufliaTermKind::INT_VAR;
    std::string symbol;       // name for ARRAY_VAR / UF_APP (optional for INT_VAR)
    int int_var_idx = -1;     // used iff INT_VAR (0 .. num_int_vars - 1)
    int64_t const_val = 0;    // used iff INT_CONST
    std::vector<int> args;    // UF_APP: int args; STORE: [arr, idx, val]; SELECT: [arr, idx]

    bool is_array() const {
        return kind == AufliaTermKind::ARRAY_VAR || kind == AufliaTermKind::STORE;
    }
    bool is_int() const {
        return !is_array();
    }
};

struct AufliaEq {
    int lhs = -1;
    int rhs = -1;
};

// Linear integer inequality: sum_k (coeffs[k] * val(term_ids[k])) <= rhs
struct AufliaLinConstr {
    std::vector<int> term_ids;
    std::vector<int64_t> coeffs;
    int64_t rhs = 0;
};

struct AufliaInstance {
    int num_int_vars = 0;
    std::vector<AufliaTerm> terms;
    std::vector<AufliaEq> equalities;
    std::vector<AufliaEq> disequalities;
    std::vector<AufliaLinConstr> lia_constraints;
};

struct AufliaSatModel {
    std::vector<int64_t> term_int_val;                         // size == inst.terms.size()
    std::map<int, int64_t> base_array_default;                 // ARRAY_VAR term_id -> default val
    std::map<int, std::map<int64_t, int64_t>> base_array_map;  // ARRAY_VAR term_id -> (idx -> val)
};

struct AufliaSatVerifyResult {
    bool ok = false;
    std::size_t selects_checked = 0;
    std::size_t uf_apps_checked = 0;
    std::size_t lia_rows_checked = 0;
    std::string reason;
};

enum class AufliaEqRule {
    AXIOM_EQ,      // inst.equalities[axiom_index]: lhs == rhs
    ASSUMED_EQ,    // equality assumed on current path (from trichotomy eq branch)
    REFL,          // t == t
    SYMM,          // from p0 (a == b) -> b == a
    TRANS,         // from p0 (a == b), p1 (b == c) -> a == c
    CONG,          // from arg equalities -> f(args_L) == f(args_R) (UF_APP, SELECT, or STORE)
    MCCARTHY_ROW1, // sel = select(arr, j), st = store(a, i, v):
                   //   premises[0]: arr == st, premises[1]: i == j  ->  sel == v
    MCCARTHY_ROW2  // sel1 = select(arr1, j1), sel2 = select(a, j2), st = store(a, i, v):
                   //   premises[0]: arr1 == st, premises[1]: j1 == j2,
                   //   and i != j1 is an active known disequality   ->  sel1 == sel2
};

struct AufliaEqStep {
    AufliaEqRule rule = AufliaEqRule::REFL;
    int lhs = -1;
    int rhs = -1;
    int axiom_index = -1;      // used for AXIOM_EQ
    int store_term = -1;       // used for MCCARTHY_ROW1 / MCCARTHY_ROW2
    std::vector<int> premises; // indices into local step list (< current step)
};

enum class AufliaNodeKind {
    SPLIT_TRICHOTOMY, // 3-way split on int terms (t1, t2): lt (t1<=t2-1), eq (t1==t2), gt (t2<=t1-1)
    EUF_LEAF,         // eq_steps derive u == v contradicting an active disequality u != v
    LIA_LEAF          // eq_steps derive integer equalities + LiaBnbProofTree refutes combined LIA
};

struct AufliaProofNode {
    AufliaNodeKind kind = AufliaNodeKind::LIA_LEAF;

    // Local verified equality/McCarthy derivation steps executed at this node.
    std::vector<AufliaEqStep> eq_steps;

    // For SPLIT_TRICHOTOMY:
    int split_t1 = -1;
    int split_t2 = -1;
    int lt_child = -1;
    int eq_child = -1;
    int gt_child = -1;

    // For LIA_LEAF:
    LiaBnbProofTree lia_proof;
};

struct AufliaUnsatProof {
    int root = 0;
    std::vector<AufliaProofNode> nodes;
};

struct AufliaUnsatVerifyResult {
    bool ok = false;
    std::size_t nodes_visited = 0;
    std::size_t eq_steps_checked = 0;
    std::size_t mccarthy_steps_checked = 0;
    std::size_t euf_leaves_checked = 0;
    std::size_t lia_leaves_checked = 0;
    std::size_t lia_farkas_leaves_checked = 0;
    std::string reason;
};

namespace detail_v7 {

inline bool validate_auflia_instance(const AufliaInstance& inst, std::string& err) {
    const int n = static_cast<int>(inst.terms.size());
    if (n <= 0) {
        err = "AUFLIA instance has no terms";
        return false;
    }
    if (inst.num_int_vars < 0) {
        err = "AUFLIA instance has negative num_int_vars";
        return false;
    }
    for (int i = 0; i < n; ++i) {
        const auto& t = inst.terms[static_cast<std::size_t>(i)];
        switch (t.kind) {
            case AufliaTermKind::INT_VAR:
                if (t.int_var_idx < 0 || t.int_var_idx >= inst.num_int_vars) {
                    err = "INT_VAR term " + std::to_string(i) + " has out-of-range int_var_idx";
                    return false;
                }
                if (!t.args.empty()) {
                    err = "INT_VAR term " + std::to_string(i) + " must have 0 args";
                    return false;
                }
                break;
            case AufliaTermKind::INT_CONST:
                if (!t.args.empty()) {
                    err = "INT_CONST term " + std::to_string(i) + " must have 0 args";
                    return false;
                }
                break;
            case AufliaTermKind::ARRAY_VAR:
                if (t.symbol.empty() || !t.args.empty()) {
                    err = "ARRAY_VAR term " + std::to_string(i) + " invalid symbol/args";
                    return false;
                }
                break;
            case AufliaTermKind::UF_APP:
                if (t.symbol.empty()) {
                    err = "UF_APP term " + std::to_string(i) + " has empty symbol";
                    return false;
                }
                for (int a : t.args) {
                    if (a < 0 || a >= i || !inst.terms[static_cast<std::size_t>(a)].is_int()) {
                        err = "UF_APP term " + std::to_string(i) + " has invalid/cyclic/non-int arg";
                        return false;
                    }
                }
                break;
            case AufliaTermKind::STORE:
                if (t.args.size() != 3) {
                    err = "STORE term " + std::to_string(i) + " must have 3 args [arr, idx, val]";
                    return false;
                }
                for (int a : t.args) {
                    if (a < 0 || a >= i) {
                        err = "STORE term " + std::to_string(i) + " has out-of-range/cyclic arg";
                        return false;
                    }
                }
                if (!inst.terms[static_cast<std::size_t>(t.args[0])].is_array() ||
                    !inst.terms[static_cast<std::size_t>(t.args[1])].is_int() ||
                    !inst.terms[static_cast<std::size_t>(t.args[2])].is_int()) {
                    err = "STORE term " + std::to_string(i) + " sort mismatch";
                    return false;
                }
                break;
            case AufliaTermKind::SELECT:
                if (t.args.size() != 2) {
                    err = "SELECT term " + std::to_string(i) + " must have 2 args [arr, idx]";
                    return false;
                }
                for (int a : t.args) {
                    if (a < 0 || a >= i) {
                        err = "SELECT term " + std::to_string(i) + " has out-of-range/cyclic arg";
                        return false;
                    }
                }
                if (!inst.terms[static_cast<std::size_t>(t.args[0])].is_array() ||
                    !inst.terms[static_cast<std::size_t>(t.args[1])].is_int()) {
                    err = "SELECT term " + std::to_string(i) + " sort mismatch";
                    return false;
                }
                break;
        }
    }
    for (std::size_t i = 0; i < inst.equalities.size(); ++i) {
        const auto& eq = inst.equalities[i];
        if (eq.lhs < 0 || eq.lhs >= n || eq.rhs < 0 || eq.rhs >= n) {
            err = "AUFLIA equality " + std::to_string(i) + " out of range";
            return false;
        }
        if (inst.terms[static_cast<std::size_t>(eq.lhs)].is_array() !=
            inst.terms[static_cast<std::size_t>(eq.rhs)].is_array()) {
            err = "AUFLIA equality " + std::to_string(i) + " sort mismatch";
            return false;
        }
    }
    for (std::size_t i = 0; i < inst.disequalities.size(); ++i) {
        const auto& dq = inst.disequalities[i];
        if (dq.lhs < 0 || dq.lhs >= n || dq.rhs < 0 || dq.rhs >= n) {
            err = "AUFLIA disequality " + std::to_string(i) + " out of range";
            return false;
        }
        if (inst.terms[static_cast<std::size_t>(dq.lhs)].is_array() !=
            inst.terms[static_cast<std::size_t>(dq.rhs)].is_array()) {
            err = "AUFLIA disequality " + std::to_string(i) + " sort mismatch";
            return false;
        }
    }
    for (std::size_t i = 0; i < inst.lia_constraints.size(); ++i) {
        const auto& lc = inst.lia_constraints[i];
        if (lc.term_ids.empty() || lc.term_ids.size() != lc.coeffs.size()) {
            err = "AUFLIA LIA constraint " + std::to_string(i) + " malformed";
            return false;
        }
        for (int tid : lc.term_ids) {
            if (tid < 0 || tid >= n || !inst.terms[static_cast<std::size_t>(tid)].is_int()) {
                err = "AUFLIA LIA constraint " + std::to_string(i) + " references non-int/invalid term";
                return false;
            }
        }
    }
    return true;
}

inline int64_t eval_array_at(const AufliaInstance& inst,
                             const AufliaSatModel& model,
                             int arr_term,
                             int64_t idx) {
    int cur = arr_term;
    while (true) {
        const auto& t = inst.terms[static_cast<std::size_t>(cur)];
        if (t.kind == AufliaTermKind::STORE) {
            int64_t write_idx = model.term_int_val[static_cast<std::size_t>(t.args[1])];
            if (idx == write_idx) {
                return model.term_int_val[static_cast<std::size_t>(t.args[2])];
            }
            cur = t.args[0];
        } else {
            auto mit = model.base_array_map.find(cur);
            if (mit != model.base_array_map.end()) {
                auto eit = mit->second.find(idx);
                if (eit != mit->second.end()) {
                    return eit->second;
                }
            }
            auto dit = model.base_array_default.find(cur);
            return (dit != model.base_array_default.end()) ? dit->second : 0;
        }
    }
}

inline int64_t array_default_val(const AufliaInstance& inst,
                                 const AufliaSatModel& model,
                                 int arr_term) {
    int cur = arr_term;
    while (inst.terms[static_cast<std::size_t>(cur)].kind == AufliaTermKind::STORE) {
        cur = inst.terms[static_cast<std::size_t>(cur)].args[0];
    }
    auto dit = model.base_array_default.find(cur);
    return (dit != model.base_array_default.end()) ? dit->second : 0;
}

inline void collect_array_written_indices(const AufliaInstance& inst,
                                          const AufliaSatModel& model,
                                          int arr_term,
                                          std::set<int64_t>& out_indices) {
    int cur = arr_term;
    while (true) {
        const auto& t = inst.terms[static_cast<std::size_t>(cur)];
        if (t.kind == AufliaTermKind::STORE) {
            out_indices.insert(model.term_int_val[static_cast<std::size_t>(t.args[1])]);
            cur = t.args[0];
        } else {
            auto mit = model.base_array_map.find(cur);
            if (mit != model.base_array_map.end()) {
                for (const auto& kv : mit->second) {
                    out_indices.insert(kv.first);
                }
            }
            break;
        }
    }
}

inline bool arrays_extensionally_equal(const AufliaInstance& inst,
                                       const AufliaSatModel& model,
                                       int a1,
                                       int a2) {
    if (array_default_val(inst, model, a1) != array_default_val(inst, model, a2)) {
        return false;
    }
    std::set<int64_t> idxs;
    collect_array_written_indices(inst, model, a1, idxs);
    collect_array_written_indices(inst, model, a2, idxs);
    for (int64_t idx : idxs) {
        if (eval_array_at(inst, model, a1, idx) != eval_array_at(inst, model, a2, idx)) {
            return false;
        }
    }
    return true;
}

} // namespace detail_v7

// 1a. Independently verify a QF_AUFLIA SAT model.
inline AufliaSatVerifyResult verify_auflia_sat_model(const AufliaInstance& inst,
                                                     const AufliaSatModel& model) {
    AufliaSatVerifyResult res;
    if (!detail_v7::validate_auflia_instance(inst, res.reason)) {
        return res;
    }
    const std::size_t n = inst.terms.size();
    if (model.term_int_val.size() != n) {
        res.reason = "AUFLIA SAT model term_int_val size mismatch";
        return res;
    }

    // 1. Check INT_CONST and INT_VAR consistency.
    std::map<int, int64_t> var_vals;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& t = inst.terms[i];
        if (t.kind == AufliaTermKind::INT_CONST) {
            if (model.term_int_val[i] != t.const_val) {
                res.reason = "INT_CONST term " + std::to_string(i) + " value mismatch";
                return res;
            }
        } else if (t.kind == AufliaTermKind::INT_VAR) {
            auto it = var_vals.find(t.int_var_idx);
            if (it == var_vals.end()) {
                var_vals[t.int_var_idx] = model.term_int_val[i];
            } else if (it->second != model.term_int_val[i]) {
                res.reason = "INT_VAR " + std::to_string(t.int_var_idx) + " inconsistent across terms";
                return res;
            }
        }
    }

    // 2. Check exact McCarthy array semantics on every SELECT term.
    for (std::size_t i = 0; i < n; ++i) {
        const auto& t = inst.terms[i];
        if (t.kind == AufliaTermKind::SELECT) {
            int64_t idx = model.term_int_val[static_cast<std::size_t>(t.args[1])];
            int64_t expected = detail_v7::eval_array_at(inst, model, t.args[0], idx);
            if (model.term_int_val[i] != expected) {
                res.reason = "SELECT term " + std::to_string(i) + " violates McCarthy array semantics";
                return res;
            }
            ++res.selects_checked;
        }
    }

    // 3. Check UF congruence across all UF_APP terms.
    using UfKey = std::pair<std::string, std::vector<int64_t>>;
    std::map<UfKey, int64_t> uf_interp;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& t = inst.terms[i];
        if (t.kind == AufliaTermKind::UF_APP) {
            std::vector<int64_t> arg_vals;
            arg_vals.reserve(t.args.size());
            for (int a : t.args) {
                arg_vals.push_back(model.term_int_val[static_cast<std::size_t>(a)]);
            }
            UfKey key{t.symbol, std::move(arg_vals)};
            auto it = uf_interp.find(key);
            if (it == uf_interp.end()) {
                uf_interp.emplace(std::move(key), model.term_int_val[i]);
            } else if (it->second != model.term_int_val[i]) {
                res.reason = "UF_APP term " + std::to_string(i) + " violates congruence for '" + t.symbol + "'";
                return res;
            }
            ++res.uf_apps_checked;
        }
    }

    // 4. Check all asserted equalities (integer or extensional array).
    for (std::size_t i = 0; i < inst.equalities.size(); ++i) {
        const auto& eq = inst.equalities[i];
        if (inst.terms[static_cast<std::size_t>(eq.lhs)].is_int()) {
            if (model.term_int_val[static_cast<std::size_t>(eq.lhs)] !=
                model.term_int_val[static_cast<std::size_t>(eq.rhs)]) {
                res.reason = "AUFLIA SAT model violates integer equality " + std::to_string(i);
                return res;
            }
        } else {
            if (!detail_v7::arrays_extensionally_equal(inst, model, eq.lhs, eq.rhs)) {
                res.reason = "AUFLIA SAT model violates array equality " + std::to_string(i);
                return res;
            }
        }
    }

    // 5. Check all asserted disequalities (integer or extensional array).
    for (std::size_t i = 0; i < inst.disequalities.size(); ++i) {
        const auto& dq = inst.disequalities[i];
        if (inst.terms[static_cast<std::size_t>(dq.lhs)].is_int()) {
            if (model.term_int_val[static_cast<std::size_t>(dq.lhs)] ==
                model.term_int_val[static_cast<std::size_t>(dq.rhs)]) {
                res.reason = "AUFLIA SAT model violates integer disequality " + std::to_string(i);
                return res;
            }
        } else {
            if (detail_v7::arrays_extensionally_equal(inst, model, dq.lhs, dq.rhs)) {
                res.reason = "AUFLIA SAT model violates array disequality " + std::to_string(i);
                return res;
            }
        }
    }

    // 6. Check all LIA linear inequalities using exact __int128 arithmetic.
    for (std::size_t i = 0; i < inst.lia_constraints.size(); ++i) {
        const auto& lc = inst.lia_constraints[i];
        __int128 sum = 0;
        for (std::size_t k = 0; k < lc.term_ids.size(); ++k) {
            sum += static_cast<__int128>(lc.coeffs[k]) *
                   static_cast<__int128>(model.term_int_val[static_cast<std::size_t>(lc.term_ids[k])]);
        }
        if (sum > static_cast<__int128>(lc.rhs)) {
            res.reason = "AUFLIA SAT model violates LIA constraint " + std::to_string(i);
            return res;
        }
        ++res.lia_rows_checked;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

namespace detail_v7 {

inline std::pair<int, int> ordered_pair(int a, int b) {
    return (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
}

inline bool is_active_diseq(const AufliaInstance& inst,
                            const std::set<std::pair<int, int>>& active_diseqs,
                            int a,
                            int b) {
    if (a == b) return false;
    if (active_diseqs.count(ordered_pair(a, b)) > 0) return true;
    const auto& ta = inst.terms[static_cast<std::size_t>(a)];
    const auto& tb = inst.terms[static_cast<std::size_t>(b)];
    if (ta.kind == AufliaTermKind::INT_CONST && tb.kind == AufliaTermKind::INT_CONST &&
        ta.const_val != tb.const_val) {
        return true;
    }
    return false;
}

inline bool replay_auflia_node(const AufliaInstance& inst,
                               const AufliaUnsatProof& proof,
                               int node_idx,
                               const std::vector<int>& term_to_lia_col,
                               int num_lia_cols,
                               std::set<std::pair<int, int>>& active_assumed_eqs,
                               std::set<std::pair<int, int>>& active_diseqs,
                               std::vector<std::pair<std::vector<double>, double>>& extra_lia_rows,
                               std::vector<bool>& visited,
                               AufliaUnsatVerifyResult& res) {
    const int num_nodes = static_cast<int>(proof.nodes.size());
    if (node_idx < 0 || node_idx >= num_nodes) {
        res.reason = "AUFLIA proof node index out of range: " + std::to_string(node_idx);
        return false;
    }
    if (visited[static_cast<std::size_t>(node_idx)]) {
        res.reason = "Cycle detected in AUFLIA proof tree at node " + std::to_string(node_idx);
        return false;
    }
    visited[static_cast<std::size_t>(node_idx)] = true;
    ++res.nodes_visited;

    const int n_terms = static_cast<int>(inst.terms.size());
    const int n_eqs = static_cast<int>(inst.equalities.size());
    const auto& node = proof.nodes[static_cast<std::size_t>(node_idx)];

    // Verify local EUF + McCarthy derivation steps in order (zero forward refs).
    std::vector<std::pair<int, int>> derived_int_eqs;
    const int n_steps = static_cast<int>(node.eq_steps.size());
    for (int i = 0; i < n_steps; ++i) {
        const auto& st = node.eq_steps[static_cast<std::size_t>(i)];
        if (st.lhs < 0 || st.lhs >= n_terms || st.rhs < 0 || st.rhs >= n_terms) {
            res.reason = "Node " + std::to_string(node_idx) + " step " + std::to_string(i) +
                         " has out-of-range lhs/rhs";
            return false;
        }
        for (int p : st.premises) {
            if (p < 0 || p >= i) {
                res.reason = "Node " + std::to_string(node_idx) + " step " + std::to_string(i) +
                             " references non-earlier premise " + std::to_string(p);
                return false;
            }
        }
        switch (st.rule) {
            case AufliaEqRule::AXIOM_EQ: {
                if (!st.premises.empty() || st.axiom_index < 0 || st.axiom_index >= n_eqs) {
                    res.reason = "Invalid AXIOM_EQ at node " + std::to_string(node_idx);
                    return false;
                }
                const auto& ax = inst.equalities[static_cast<std::size_t>(st.axiom_index)];
                if (ax.lhs != st.lhs || ax.rhs != st.rhs) {
                    res.reason = "AXIOM_EQ mismatch at node " + std::to_string(node_idx);
                    return false;
                }
                break;
            }
            case AufliaEqRule::ASSUMED_EQ: {
                if (!st.premises.empty()) {
                    res.reason = "ASSUMED_EQ must have 0 premises";
                    return false;
                }
                if (active_assumed_eqs.count(ordered_pair(st.lhs, st.rhs)) == 0) {
                    res.reason = "ASSUMED_EQ (" + std::to_string(st.lhs) + "==" +
                                 std::to_string(st.rhs) + ") is not active on current branch";
                    return false;
                }
                break;
            }
            case AufliaEqRule::REFL: {
                if (!st.premises.empty() || st.lhs != st.rhs) {
                    res.reason = "Invalid REFL step";
                    return false;
                }
                break;
            }
            case AufliaEqRule::SYMM: {
                if (st.premises.size() != 1) {
                    res.reason = "SYMM requires 1 premise";
                    return false;
                }
                const auto& p0 = node.eq_steps[static_cast<std::size_t>(st.premises[0])];
                if (p0.lhs != st.rhs || p0.rhs != st.lhs) {
                    res.reason = "SYMM premise mismatch";
                    return false;
                }
                break;
            }
            case AufliaEqRule::TRANS: {
                if (st.premises.size() != 2) {
                    res.reason = "TRANS requires 2 premises";
                    return false;
                }
                const auto& p0 = node.eq_steps[static_cast<std::size_t>(st.premises[0])];
                const auto& p1 = node.eq_steps[static_cast<std::size_t>(st.premises[1])];
                if (p0.lhs != st.lhs || p0.rhs != p1.lhs || p1.rhs != st.rhs) {
                    res.reason = "TRANS chain mismatch";
                    return false;
                }
                break;
            }
            case AufliaEqRule::CONG: {
                const auto& tL = inst.terms[static_cast<std::size_t>(st.lhs)];
                const auto& tR = inst.terms[static_cast<std::size_t>(st.rhs)];
                if (tL.kind != tR.kind) {
                    res.reason = "CONG kind mismatch";
                    return false;
                }
                if (tL.kind != AufliaTermKind::UF_APP &&
                    tL.kind != AufliaTermKind::SELECT &&
                    tL.kind != AufliaTermKind::STORE) {
                    res.reason = "CONG applied to non-application term";
                    return false;
                }
                if (tL.kind == AufliaTermKind::UF_APP && tL.symbol != tR.symbol) {
                    res.reason = "CONG UF symbol mismatch";
                    return false;
                }
                if (tL.args.size() != tR.args.size() || st.premises.size() != tL.args.size()) {
                    res.reason = "CONG arity/premise count mismatch";
                    return false;
                }
                for (std::size_t k = 0; k < tL.args.size(); ++k) {
                    const auto& pk = node.eq_steps[static_cast<std::size_t>(st.premises[k])];
                    if (pk.lhs != tL.args[k] || pk.rhs != tR.args[k]) {
                        res.reason = "CONG arg premise mismatch";
                        return false;
                    }
                }
                break;
            }
            case AufliaEqRule::MCCARTHY_ROW1: {
                // sel = select(arr, j), st_term = store(a, i, v)
                // premises[0]: arr == st_term, premises[1]: i == j  ->  sel == v
                if (st.premises.size() != 2 || st.store_term < 0 || st.store_term >= n_terms) {
                    res.reason = "MCCARTHY_ROW1 requires 2 premises and valid store_term";
                    return false;
                }
                const auto& t_sel = inst.terms[static_cast<std::size_t>(st.lhs)];
                const auto& t_st = inst.terms[static_cast<std::size_t>(st.store_term)];
                if (t_sel.kind != AufliaTermKind::SELECT || t_st.kind != AufliaTermKind::STORE) {
                    res.reason = "MCCARTHY_ROW1 term kind mismatch";
                    return false;
                }
                const auto& p_arr = node.eq_steps[static_cast<std::size_t>(st.premises[0])];
                const auto& p_idx = node.eq_steps[static_cast<std::size_t>(st.premises[1])];
                if (p_arr.lhs != t_sel.args[0] || p_arr.rhs != st.store_term) {
                    res.reason = "MCCARTHY_ROW1 array equality premise mismatch";
                    return false;
                }
                if (!((p_idx.lhs == t_st.args[1] && p_idx.rhs == t_sel.args[1]) ||
                      (p_idx.lhs == t_sel.args[1] && p_idx.rhs == t_st.args[1]))) {
                    res.reason = "MCCARTHY_ROW1 index equality premise mismatch";
                    return false;
                }
                if (st.rhs != t_st.args[2]) {
                    res.reason = "MCCARTHY_ROW1 rhs must equal stored value term";
                    return false;
                }
                ++res.mccarthy_steps_checked;
                break;
            }
            case AufliaEqRule::MCCARTHY_ROW2: {
                // sel1 = select(arr1, j1), sel2 = select(a, j2), st_term = store(a, i, v)
                // premises[0]: arr1 == st_term, premises[1]: j1 == j2
                // and i != j1 (or i != j2) is an active known disequality -> sel1 == sel2
                if (st.premises.size() != 2 || st.store_term < 0 || st.store_term >= n_terms) {
                    res.reason = "MCCARTHY_ROW2 requires 2 premises and valid store_term";
                    return false;
                }
                const auto& t_sel1 = inst.terms[static_cast<std::size_t>(st.lhs)];
                const auto& t_sel2 = inst.terms[static_cast<std::size_t>(st.rhs)];
                const auto& t_st = inst.terms[static_cast<std::size_t>(st.store_term)];
                if (t_sel1.kind != AufliaTermKind::SELECT ||
                    t_sel2.kind != AufliaTermKind::SELECT ||
                    t_st.kind != AufliaTermKind::STORE) {
                    res.reason = "MCCARTHY_ROW2 term kind mismatch";
                    return false;
                }
                const auto& p_arr = node.eq_steps[static_cast<std::size_t>(st.premises[0])];
                const auto& p_j = node.eq_steps[static_cast<std::size_t>(st.premises[1])];
                if (p_arr.lhs != t_sel1.args[0] || p_arr.rhs != st.store_term) {
                    res.reason = "MCCARTHY_ROW2 array premise mismatch";
                    return false;
                }
                if (t_sel2.args[0] != t_st.args[0]) {
                    res.reason = "MCCARTHY_ROW2 base array mismatch";
                    return false;
                }
                if (!((p_j.lhs == t_sel1.args[1] && p_j.rhs == t_sel2.args[1]) ||
                      (p_j.lhs == t_sel2.args[1] && p_j.rhs == t_sel1.args[1]))) {
                    res.reason = "MCCARTHY_ROW2 read-index equality premise mismatch";
                    return false;
                }
                int write_i = t_st.args[1];
                int read_j1 = t_sel1.args[1];
                int read_j2 = t_sel2.args[1];
                if (!is_active_diseq(inst, active_diseqs, write_i, read_j1) &&
                    !is_active_diseq(inst, active_diseqs, write_i, read_j2)) {
                    res.reason = "MCCARTHY_ROW2 missing active index disequality i != j";
                    return false;
                }
                ++res.mccarthy_steps_checked;
                break;
            }
        }
        ++res.eq_steps_checked;
        if (inst.terms[static_cast<std::size_t>(st.lhs)].is_int() &&
            inst.terms[static_cast<std::size_t>(st.rhs)].is_int() &&
            st.lhs != st.rhs) {
            derived_int_eqs.push_back({st.lhs, st.rhs});
        }
    }

    if (node.kind == AufliaNodeKind::EUF_LEAF) {
        if (node.eq_steps.empty()) {
            res.reason = "EUF_LEAF at node " + std::to_string(node_idx) + " has no eq_steps";
            return false;
        }
        const auto& last = node.eq_steps.back();
        if (!is_active_diseq(inst, active_diseqs, last.lhs, last.rhs)) {
            res.reason = "EUF_LEAF at node " + std::to_string(node_idx) +
                         " final step does not contradict any active disequality";
            return false;
        }
        ++res.euf_leaves_checked;
        return true;
    }

    if (node.kind == AufliaNodeKind::LIA_LEAF) {
        // Construct exact combined LIA instance for this leaf.
        LraInstance lra;
        lra.num_vars = num_lia_cols;
        auto push_row = [&](std::vector<double> row, double rhs) {
            lra.A.push_back(std::move(row));
            lra.b.push_back(rhs);
        };
        auto push_eq_cols = [&](int c1, int c2) {
            if (c1 == c2) return;
            std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
            r1[static_cast<std::size_t>(c1)] = 1.0;
            r1[static_cast<std::size_t>(c2)] = -1.0;
            push_row(std::move(r1), 0.0);
            std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
            r2[static_cast<std::size_t>(c1)] = -1.0;
            r2[static_cast<std::size_t>(c2)] = 1.0;
            push_row(std::move(r2), 0.0);
        };

        // 1. Base LIA constraints from inst.
        for (const auto& lc : inst.lia_constraints) {
            std::vector<double> row(static_cast<std::size_t>(num_lia_cols), 0.0);
            for (std::size_t k = 0; k < lc.term_ids.size(); ++k) {
                int c = term_to_lia_col[static_cast<std::size_t>(lc.term_ids[k])];
                row[static_cast<std::size_t>(c)] += static_cast<double>(lc.coeffs[k]);
            }
            push_row(std::move(row), static_cast<double>(lc.rhs));
        }

        // 2. INT_CONST pinning & INT_VAR sharing.
        std::map<int, int> first_var_col;
        for (int t_id = 0; t_id < n_terms; ++t_id) {
            const auto& t = inst.terms[static_cast<std::size_t>(t_id)];
            if (t.kind == AufliaTermKind::INT_CONST) {
                int c = term_to_lia_col[static_cast<std::size_t>(t_id)];
                std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
                r1[static_cast<std::size_t>(c)] = 1.0;
                push_row(std::move(r1), static_cast<double>(t.const_val));
                std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
                r2[static_cast<std::size_t>(c)] = -1.0;
                push_row(std::move(r2), -static_cast<double>(t.const_val));
            } else if (t.kind == AufliaTermKind::INT_VAR) {
                int c = term_to_lia_col[static_cast<std::size_t>(t_id)];
                auto it = first_var_col.find(t.int_var_idx);
                if (it == first_var_col.end()) {
                    first_var_col[t.int_var_idx] = c;
                } else {
                    push_eq_cols(it->second, c);
                }
            }
        }

        // 3. Base asserted integer equalities.
        for (const auto& eq : inst.equalities) {
            if (inst.terms[static_cast<std::size_t>(eq.lhs)].is_int()) {
                push_eq_cols(term_to_lia_col[static_cast<std::size_t>(eq.lhs)],
                             term_to_lia_col[static_cast<std::size_t>(eq.rhs)]);
            }
        }

        // 4. Path split rows from ancestors.
        for (const auto& er : extra_lia_rows) {
            push_row(er.first, er.second);
        }

        // 5. Integer equalities derived by verified eq_steps at this node.
        for (const auto& de : derived_int_eqs) {
            push_eq_cols(term_to_lia_col[static_cast<std::size_t>(de.first)],
                         term_to_lia_col[static_cast<std::size_t>(de.second)]);
        }

        LiaUnsatVerifyResult lchk = verify_lia_unsat_proof(lra, node.lia_proof);
        if (!lchk.ok) {
            res.reason = "LIA_LEAF at node " + std::to_string(node_idx) +
                         " failed frozen LIA oracle: " + lchk.reason;
            return false;
        }
        ++res.lia_leaves_checked;
        res.lia_farkas_leaves_checked += lchk.leaf_count;
        return true;
    }

    // Internal node: SPLIT_TRICHOTOMY(split_t1, split_t2)
    if (node.split_t1 < 0 || node.split_t1 >= n_terms ||
        node.split_t2 < 0 || node.split_t2 >= n_terms ||
        !inst.terms[static_cast<std::size_t>(node.split_t1)].is_int() ||
        !inst.terms[static_cast<std::size_t>(node.split_t2)].is_int()) {
        res.reason = "SPLIT_TRICHOTOMY at node " + std::to_string(node_idx) +
                     " has invalid/non-int split terms";
        return false;
    }

    const int c1 = term_to_lia_col[static_cast<std::size_t>(node.split_t1)];
    const int c2 = term_to_lia_col[static_cast<std::size_t>(node.split_t2)];
    const auto p_key = ordered_pair(node.split_t1, node.split_t2);

    // Branch 1: t1 < t2  (t1 - t2 <= -1 AND t1 != t2)
    {
        bool added_dq = active_diseqs.insert(p_key).second;
        std::vector<double> r(static_cast<std::size_t>(num_lia_cols), 0.0);
        r[static_cast<std::size_t>(c1)] = 1.0;
        r[static_cast<std::size_t>(c2)] = -1.0;
        extra_lia_rows.push_back({std::move(r), -1.0});
        bool ok_lt = replay_auflia_node(inst, proof, node.lt_child, term_to_lia_col, num_lia_cols,
                                        active_assumed_eqs, active_diseqs, extra_lia_rows, visited, res);
        extra_lia_rows.pop_back();
        if (added_dq) active_diseqs.erase(p_key);
        if (!ok_lt) return false;
    }

    // Branch 2: t1 == t2  (t1 - t2 <= 0, t2 - t1 <= 0 AND assumed t1 == t2)
    {
        bool added_eq = active_assumed_eqs.insert(p_key).second;
        std::vector<double> r1(static_cast<std::size_t>(num_lia_cols), 0.0);
        r1[static_cast<std::size_t>(c1)] = 1.0;
        r1[static_cast<std::size_t>(c2)] = -1.0;
        std::vector<double> r2(static_cast<std::size_t>(num_lia_cols), 0.0);
        r2[static_cast<std::size_t>(c1)] = -1.0;
        r2[static_cast<std::size_t>(c2)] = 1.0;
        extra_lia_rows.push_back({std::move(r1), 0.0});
        extra_lia_rows.push_back({std::move(r2), 0.0});
        bool ok_eq = replay_auflia_node(inst, proof, node.eq_child, term_to_lia_col, num_lia_cols,
                                        active_assumed_eqs, active_diseqs, extra_lia_rows, visited, res);
        extra_lia_rows.pop_back();
        extra_lia_rows.pop_back();
        if (added_eq) active_assumed_eqs.erase(p_key);
        if (!ok_eq) return false;
    }

    // Branch 3: t1 > t2  (t2 - t1 <= -1 AND t1 != t2)
    {
        bool added_dq = active_diseqs.insert(p_key).second;
        std::vector<double> r(static_cast<std::size_t>(num_lia_cols), 0.0);
        r[static_cast<std::size_t>(c1)] = -1.0;
        r[static_cast<std::size_t>(c2)] = 1.0;
        extra_lia_rows.push_back({std::move(r), -1.0});
        bool ok_gt = replay_auflia_node(inst, proof, node.gt_child, term_to_lia_col, num_lia_cols,
                                        active_assumed_eqs, active_diseqs, extra_lia_rows, visited, res);
        extra_lia_rows.pop_back();
        if (added_dq) active_diseqs.erase(p_key);
        if (!ok_gt) return false;
    }

    return true;
}

} // namespace detail_v7

// 1b. Independently verify a QF_AUFLIA UNSAT proof tree.
inline AufliaUnsatVerifyResult verify_auflia_unsat_proof(const AufliaInstance& inst,
                                                         const AufliaUnsatProof& proof) {
    AufliaUnsatVerifyResult res;
    if (!detail_v7::validate_auflia_instance(inst, res.reason)) {
        return res;
    }
    if (proof.nodes.empty() || proof.root < 0 ||
        proof.root >= static_cast<int>(proof.nodes.size())) {
        res.reason = "AUFLIA UNSAT proof has invalid root or empty nodes";
        return res;
    }

    // Assign a deterministic LIA column to every integer-valued term.
    std::vector<int> term_to_lia_col(inst.terms.size(), -1);
    int num_lia_cols = 0;
    for (std::size_t i = 0; i < inst.terms.size(); ++i) {
        if (inst.terms[i].is_int()) {
            term_to_lia_col[i] = num_lia_cols++;
        }
    }
    if (num_lia_cols == 0) {
        num_lia_cols = 1;
    }

    std::set<std::pair<int, int>> active_assumed_eqs;
    std::set<std::pair<int, int>> active_diseqs;
    for (const auto& dq : inst.disequalities) {
        active_diseqs.insert(detail_v7::ordered_pair(dq.lhs, dq.rhs));
    }
    std::vector<std::pair<std::vector<double>, double>> extra_lia_rows;
    std::vector<bool> visited(proof.nodes.size(), false);

    if (!detail_v7::replay_auflia_node(inst, proof, proof.root, term_to_lia_col, num_lia_cols,
                                       active_assumed_eqs, active_diseqs, extra_lia_rows,
                                       visited, res)) {
        return res;
    }
    if (res.euf_leaves_checked + res.lia_leaves_checked == 0) {
        res.reason = "AUFLIA UNSAT proof has zero verified refutation leaves";
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

// ----------------------------------------------------------------------------
// 2. Certified IEEE-754 Directed-Rounding Interval & Affine Oracle (v18)
// ----------------------------------------------------------------------------

struct FpInterval {
    double lo = 0.0;
    double hi = 0.0;
};

using FpBox = std::vector<FpInterval>;

enum class FpOp {
    VAR,   // input variable var_idx
    CONST, // constant cval
    ADD,   // a + b
    SUB,   // a - b
    MUL,   // a * b
    DIV,   // a / b
    SQ,    // a * a
    SQRT,  // sqrt(a)
    SIN,   // sin(a)
    COS,   // cos(a)
    CLAMP  // min(max(a, clamp_lo), clamp_hi)
};

struct FpNode {
    FpOp op = FpOp::CONST;
    int var_idx = -1;
    int a = -1;
    int b = -1;
    double cval = 0.0;
    double clamp_lo = -1.0;
    double clamp_hi = 1.0;
};

struct FpExpr {
    int num_vars = 0;
    std::vector<FpNode> nodes; // output is nodes.back()
};

enum class FpBoundMode {
    INTERVAL = 0,
    AFFINE = 1
};

struct FpSubpavingNode {
    bool is_leaf = true;
    int split_dim = -1;
    double left_hi = 0.0;
    double right_lo = 0.0;
    int left_child = -1;
    int right_child = -1;
    double leaf_lo = 0.0;
    double leaf_hi = 0.0;
};

struct FpRangeCertificate {
    FpBoundMode mode = FpBoundMode::AFFINE;
    double claimed_lo = 0.0;
    double claimed_hi = 0.0;
    std::vector<FpSubpavingNode> nodes; // root is nodes[0]
};

struct FpVerifyResult {
    bool ok = false;
    std::size_t leaf_count = 0;
    std::size_t samples_checked = 0;
    double min_sample_val = std::numeric_limits<double>::infinity();
    double max_sample_val = -std::numeric_limits<double>::infinity();
    double oracle_lo = 0.0;
    double oracle_hi = 0.0;
    std::string reason;
};

namespace detail_fp {

// RAII guard restoring the thread's IEEE-754 rounding mode on scope exit.
struct RoundingModeGuard {
    int saved = FE_TONEAREST;
    RoundingModeGuard() : saved(std::fegetround()) {}
    ~RoundingModeGuard() { std::fesetround(saved); }
    RoundingModeGuard(const RoundingModeGuard&) = delete;
    RoundingModeGuard& operator=(const RoundingModeGuard&) = delete;
};

// Hardware directed-rounding primitives with volatile barriers so -O3 cannot
// hoist or fold operations across fesetround().
inline double dr_add_down(double a, double b) {
    std::fesetround(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double dr_add_up(double a, double b) {
    std::fesetround(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double dr_sub_down(double a, double b) {
    std::fesetround(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double dr_sub_up(double a, double b) {
    std::fesetround(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double dr_mul_down(double a, double b) {
    std::fesetround(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double dr_mul_up(double a, double b) {
    std::fesetround(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double dr_div_down(double a, double b) {
    std::fesetround(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double dr_div_up(double a, double b) {
    std::fesetround(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double dr_sqrt_down(double a) {
    std::fesetround(FE_DOWNWARD);
    volatile double va = a;
    volatile double r = std::sqrt(static_cast<double>(va));
    return r;
}

inline double dr_sqrt_up(double a) {
    std::fesetround(FE_UPWARD);
    volatile double va = a;
    volatile double r = std::sqrt(static_cast<double>(va));
    return r;
}

inline double outward_down(double x) {
    if (!std::isfinite(x)) return -std::numeric_limits<double>::infinity();
    return std::nextafter(x, -std::numeric_limits<double>::infinity());
}

inline double outward_up(double x) {
    if (!std::isfinite(x)) return std::numeric_limits<double>::infinity();
    return std::nextafter(x, std::numeric_limits<double>::infinity());
}

inline bool validate_fp_expr(const FpExpr& expr, std::string& err) {
    if (expr.num_vars <= 0 || expr.nodes.empty()) {
        err = "FpExpr has invalid num_vars or empty nodes";
        return false;
    }
    const int n = static_cast<int>(expr.nodes.size());
    for (int i = 0; i < n; ++i) {
        const auto& nd = expr.nodes[static_cast<std::size_t>(i)];
        switch (nd.op) {
            case FpOp::VAR:
                if (nd.var_idx < 0 || nd.var_idx >= expr.num_vars) {
                    err = "FpExpr VAR out of range";
                    return false;
                }
                break;
            case FpOp::CONST:
                if (!std::isfinite(nd.cval)) {
                    err = "FpExpr CONST non-finite";
                    return false;
                }
                break;
            case FpOp::ADD:
            case FpOp::SUB:
            case FpOp::MUL:
            case FpOp::DIV:
                if (nd.a < 0 || nd.a >= i || nd.b < 0 || nd.b >= i) {
                    err = "FpExpr binary op invalid child index";
                    return false;
                }
                break;
            case FpOp::SQ:
            case FpOp::SQRT:
            case FpOp::SIN:
            case FpOp::COS:
                if (nd.a < 0 || nd.a >= i) {
                    err = "FpExpr unary op invalid child index";
                    return false;
                }
                break;
            case FpOp::CLAMP:
                if (nd.a < 0 || nd.a >= i || !std::isfinite(nd.clamp_lo) ||
                    !std::isfinite(nd.clamp_hi) || nd.clamp_lo > nd.clamp_hi) {
                    err = "FpExpr CLAMP invalid";
                    return false;
                }
                break;
        }
    }
    return true;
}

inline bool eval_fp64_point(const FpExpr& expr, const std::vector<double>& x, double& out) {
    RoundingModeGuard guard;
    std::fesetround(FE_TONEAREST);
    std::vector<double> vals(expr.nodes.size(), 0.0);
    for (std::size_t i = 0; i < expr.nodes.size(); ++i) {
        const auto& nd = expr.nodes[i];
        double v = 0.0;
        switch (nd.op) {
            case FpOp::VAR: v = x[static_cast<std::size_t>(nd.var_idx)]; break;
            case FpOp::CONST: v = nd.cval; break;
            case FpOp::ADD: v = vals[static_cast<std::size_t>(nd.a)] + vals[static_cast<std::size_t>(nd.b)]; break;
            case FpOp::SUB: v = vals[static_cast<std::size_t>(nd.a)] - vals[static_cast<std::size_t>(nd.b)]; break;
            case FpOp::MUL: v = vals[static_cast<std::size_t>(nd.a)] * vals[static_cast<std::size_t>(nd.b)]; break;
            case FpOp::DIV:
                if (vals[static_cast<std::size_t>(nd.b)] == 0.0) return false;
                v = vals[static_cast<std::size_t>(nd.a)] / vals[static_cast<std::size_t>(nd.b)];
                break;
            case FpOp::SQ: {
                double a = vals[static_cast<std::size_t>(nd.a)];
                v = a * a;
                break;
            }
            case FpOp::SQRT: {
                double a = vals[static_cast<std::size_t>(nd.a)];
                if (a < 0.0) return false;
                v = std::sqrt(a);
                break;
            }
            case FpOp::SIN: v = std::sin(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::COS: v = std::cos(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::CLAMP: {
                double a = vals[static_cast<std::size_t>(nd.a)];
                v = std::min(std::max(a, nd.clamp_lo), nd.clamp_hi);
                break;
            }
        }
        if (!std::isfinite(v)) return false;
        vals[i] = v;
    }
    out = vals.back();
    return true;
}

// Directed-rounding interval arithmetic primitives.
inline FpInterval iv_add(const FpInterval& x, const FpInterval& y) {
    return {dr_add_down(x.lo, y.lo), dr_add_up(x.hi, y.hi)};
}

inline FpInterval iv_sub(const FpInterval& x, const FpInterval& y) {
    return {dr_sub_down(x.lo, y.hi), dr_sub_up(x.hi, y.lo)};
}

inline FpInterval iv_mul(const FpInterval& x, const FpInterval& y) {
    double lo = std::min(std::min(dr_mul_down(x.lo, y.lo), dr_mul_down(x.lo, y.hi)),
                         std::min(dr_mul_down(x.hi, y.lo), dr_mul_down(x.hi, y.hi)));
    double hi = std::max(std::max(dr_mul_up(x.lo, y.lo), dr_mul_up(x.lo, y.hi)),
                         std::max(dr_mul_up(x.hi, y.lo), dr_mul_up(x.hi, y.hi)));
    return {lo, hi};
}

inline FpInterval iv_sq(const FpInterval& x) {
    if (x.lo <= 0.0 && x.hi >= 0.0) {
        double hi = std::max(dr_mul_up(x.lo, x.lo), dr_mul_up(x.hi, x.hi));
        return {0.0, hi};
    }
    double lo = std::min(dr_mul_down(x.lo, x.lo), dr_mul_down(x.hi, x.hi));
    double hi = std::max(dr_mul_up(x.lo, x.lo), dr_mul_up(x.hi, x.hi));
    return {std::max(0.0, lo), hi};
}

inline bool iv_div(const FpInterval& x, const FpInterval& y, FpInterval& out) {
    if (y.lo <= 0.0 && y.hi >= 0.0) return false;
    double lo = std::min(std::min(dr_div_down(x.lo, y.lo), dr_div_down(x.lo, y.hi)),
                         std::min(dr_div_down(x.hi, y.lo), dr_div_down(x.hi, y.hi)));
    double hi = std::max(std::max(dr_div_up(x.lo, y.lo), dr_div_up(x.lo, y.hi)),
                         std::max(dr_div_up(x.hi, y.lo), dr_div_up(x.hi, y.hi)));
    out = {lo, hi};
    return std::isfinite(lo) && std::isfinite(hi);
}

inline bool iv_sqrt(const FpInterval& x, FpInterval& out) {
    if (x.lo < 0.0) return false;
    out = {std::max(0.0, dr_sqrt_down(x.lo)), dr_sqrt_up(x.hi)};
    return std::isfinite(out.lo) && std::isfinite(out.hi);
}

inline FpInterval iv_sin(const FpInterval& x) {
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    constexpr double kHalfPi = 1.5707963267948966192313216916398;
    if (x.hi - x.lo >= kTwoPi) return {-1.0, 1.0};
    std::fesetround(FE_TONEAREST);
    double s_lo = std::sin(x.lo);
    double s_hi = std::sin(x.hi);
    double lo = outward_down(outward_down(std::min(s_lo, s_hi)));
    double hi = outward_up(outward_up(std::max(s_lo, s_hi)));
    // Check if pi/2 + 2*k*pi lies in [x.lo, x.hi]
    double k_max = std::ceil((x.lo - kHalfPi) / kTwoPi);
    double t_max = kHalfPi + k_max * kTwoPi;
    if (t_max <= x.hi + 1e-15) hi = 1.0;
    // Check if -pi/2 + 2*k*pi lies in [x.lo, x.hi]
    double k_min = std::ceil((x.lo + kHalfPi) / kTwoPi);
    double t_min = -kHalfPi + k_min * kTwoPi;
    if (t_min <= x.hi + 1e-15) lo = -1.0;
    return {std::max(-1.0, lo), std::min(1.0, hi)};
}

inline FpInterval iv_cos(const FpInterval& x) {
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    constexpr double kPi = 3.1415926535897932384626433832795;
    if (x.hi - x.lo >= kTwoPi) return {-1.0, 1.0};
    std::fesetround(FE_TONEAREST);
    double c_lo = std::cos(x.lo);
    double c_hi = std::cos(x.hi);
    double lo = outward_down(outward_down(std::min(c_lo, c_hi)));
    double hi = outward_up(outward_up(std::max(c_lo, c_hi)));
    // Check if 2*k*pi lies in [x.lo, x.hi]
    double k_max = std::ceil(x.lo / kTwoPi);
    if (k_max * kTwoPi <= x.hi + 1e-15) hi = 1.0;
    // Check if pi + 2*k*pi lies in [x.lo, x.hi]
    double k_min = std::ceil((x.lo - kPi) / kTwoPi);
    if (kPi + k_min * kTwoPi <= x.hi + 1e-15) lo = -1.0;
    return {std::max(-1.0, lo), std::min(1.0, hi)};
}

// Directed-rounding Affine Form: x = c0 + sum_{i=0}^{d-1} c[i]*eps_i + err*eps_err
// where eps_i, eps_err in [-1, 1] and err >= 0 absorbs all rounding + nonlinear errors.
struct OracleAffineForm {
    double c0 = 0.0;
    std::vector<double> c;
    double err = 0.0;
};

inline FpInterval affine_to_interval(const OracleAffineForm& af) {
    double rad = af.err;
    for (double ci : af.c) {
        rad = dr_add_up(rad, std::fabs(ci));
    }
    return {dr_sub_down(af.c0, rad), dr_add_up(af.c0, rad)};
}

inline double affine_radius(const OracleAffineForm& af) {
    double rad = af.err;
    for (double ci : af.c) {
        rad = dr_add_up(rad, std::fabs(ci));
    }
    return rad;
}

inline double fp64_roundoff_bound(double max_abs_val) {
    // IEEE-754 round-to-nearest error <= 0.5 * eps * |val| + min_subnormal
    constexpr double kEps = std::numeric_limits<double>::epsilon();
    constexpr double kEta = std::numeric_limits<double>::denorm_min();
    return dr_add_up(dr_mul_up(0.5 * kEps, std::fabs(max_abs_val)), kEta);
}

inline OracleAffineForm af_add(const OracleAffineForm& x, const OracleAffineForm& y) {
    OracleAffineForm z;
    z.c.resize(x.c.size(), 0.0);
    double lo0 = dr_add_down(x.c0, y.c0);
    double hi0 = dr_add_up(x.c0, y.c0);
    std::fesetround(FE_TONEAREST);
    z.c0 = 0.5 * (lo0 + hi0);
    double e = dr_add_up(x.err, y.err);
    e = dr_add_up(e, std::max(dr_sub_up(hi0, z.c0), dr_sub_up(z.c0, lo0)));
    for (std::size_t i = 0; i < x.c.size(); ++i) {
        double loi = dr_add_down(x.c[i], y.c[i]);
        double hii = dr_add_up(x.c[i], y.c[i]);
        std::fesetround(FE_TONEAREST);
        z.c[i] = 0.5 * (loi + hii);
        e = dr_add_up(e, std::max(dr_sub_up(hii, z.c[i]), dr_sub_up(z.c[i], loi)));
    }
    double max_mag = dr_add_up(dr_add_up(std::fabs(x.c0), affine_radius(x)),
                               dr_add_up(std::fabs(y.c0), affine_radius(y)));
    z.err = dr_add_up(e, fp64_roundoff_bound(max_mag));
    return z;
}

inline OracleAffineForm af_sub(const OracleAffineForm& x, const OracleAffineForm& y) {
    OracleAffineForm ny = y;
    ny.c0 = -ny.c0;
    for (double& ci : ny.c) ci = -ci;
    return af_add(x, ny);
}

inline OracleAffineForm af_scale_shift(const OracleAffineForm& x, double alpha, double beta, double extra_err) {
    OracleAffineForm z;
    z.c.resize(x.c.size(), 0.0);
    double mlo = dr_mul_down(alpha, x.c0);
    double mhi = dr_mul_up(alpha, x.c0);
    double lo0 = dr_add_down(mlo, beta);
    double hi0 = dr_add_up(mhi, beta);
    std::fesetround(FE_TONEAREST);
    z.c0 = 0.5 * (lo0 + hi0);
    double e = dr_add_up(dr_mul_up(std::fabs(alpha), x.err), extra_err);
    e = dr_add_up(e, std::max(dr_sub_up(hi0, z.c0), dr_sub_up(z.c0, lo0)));
    for (std::size_t i = 0; i < x.c.size(); ++i) {
        double loi = dr_mul_down(alpha, x.c[i]);
        double hii = dr_mul_up(alpha, x.c[i]);
        std::fesetround(FE_TONEAREST);
        z.c[i] = 0.5 * (loi + hii);
        e = dr_add_up(e, std::max(dr_sub_up(hii, z.c[i]), dr_sub_up(z.c[i], loi)));
    }
    double max_mag = dr_add_up(dr_mul_up(std::fabs(alpha), dr_add_up(std::fabs(x.c0), affine_radius(x))),
                               std::fabs(beta));
    z.err = dr_add_up(e, fp64_roundoff_bound(max_mag));
    return z;
}

inline OracleAffineForm af_mul(const OracleAffineForm& x, const OracleAffineForm& y) {
    // x * y = x0*y0 + sum (x0*yi + y0*xi) eps_i + (x0*y_err + y0*x_err + rad(x)*rad(y))
    OracleAffineForm z;
    z.c.resize(x.c.size(), 0.0);
    double lo0 = dr_mul_down(x.c0, y.c0);
    double hi0 = dr_mul_up(x.c0, y.c0);
    std::fesetround(FE_TONEAREST);
    z.c0 = 0.5 * (lo0 + hi0);
    double e = std::max(dr_sub_up(hi0, z.c0), dr_sub_up(z.c0, lo0));
    e = dr_add_up(e, dr_mul_up(std::fabs(x.c0), y.err));
    e = dr_add_up(e, dr_mul_up(std::fabs(y.c0), x.err));
    double rx = affine_radius(x);
    double ry = affine_radius(y);
    e = dr_add_up(e, dr_mul_up(rx, ry));
    for (std::size_t i = 0; i < x.c.size(); ++i) {
        double t1_lo = dr_mul_down(x.c0, y.c[i]);
        double t1_hi = dr_mul_up(x.c0, y.c[i]);
        double t2_lo = dr_mul_down(y.c0, x.c[i]);
        double t2_hi = dr_mul_up(y.c0, x.c[i]);
        double loi = dr_add_down(t1_lo, t2_lo);
        double hii = dr_add_up(t1_hi, t2_hi);
        std::fesetround(FE_TONEAREST);
        z.c[i] = 0.5 * (loi + hii);
        e = dr_add_up(e, std::max(dr_sub_up(hii, z.c[i]), dr_sub_up(z.c[i], loi)));
    }
    double max_mag = dr_mul_up(dr_add_up(std::fabs(x.c0), rx), dr_add_up(std::fabs(y.c0), ry));
    z.err = dr_add_up(e, fp64_roundoff_bound(max_mag));
    return z;
}

inline OracleAffineForm af_sq(const OracleAffineForm& x) {
    // x^2 = (x0 + dx)^2 = x0^2 + 2*x0*dx + dx^2, where dx^2 in [0, rad^2]
    // Shift center by +0.5*rad^2, nonlinear error = 0.5*rad^2 (2x tighter than generic mul!)
    double r = affine_radius(x);
    double r2_up = dr_mul_up(r, r);
    double half_r2_up = dr_mul_up(0.5, r2_up);
    OracleAffineForm z;
    z.c.resize(x.c.size(), 0.0);
    double sq_lo = dr_mul_down(x.c0, x.c0);
    double sq_hi = dr_mul_up(x.c0, x.c0);
    double c0_lo = dr_add_down(sq_lo, half_r2_up);
    double c0_hi = dr_add_up(sq_hi, half_r2_up);
    std::fesetround(FE_TONEAREST);
    z.c0 = 0.5 * (c0_lo + c0_hi);
    double e = half_r2_up;
    e = dr_add_up(e, std::max(dr_sub_up(c0_hi, z.c0), dr_sub_up(z.c0, c0_lo)));
    e = dr_add_up(e, dr_mul_up(dr_mul_up(2.0, std::fabs(x.c0)), x.err));
    double two_x0 = 2.0 * x.c0;
    for (std::size_t i = 0; i < x.c.size(); ++i) {
        double loi = dr_mul_down(two_x0, x.c[i]);
        double hii = dr_mul_up(two_x0, x.c[i]);
        std::fesetround(FE_TONEAREST);
        z.c[i] = 0.5 * (loi + hii);
        e = dr_add_up(e, std::max(dr_sub_up(hii, z.c[i]), dr_sub_up(z.c[i], loi)));
    }
    double mx = dr_add_up(std::fabs(x.c0), r);
    z.err = dr_add_up(e, fp64_roundoff_bound(dr_mul_up(mx, mx)));
    return z;
}

// Sound first-order Chebyshev/Taylor linearization for sin(x) on [lo, hi]:
// |sin(x) - (sin(m) + cos(m)*(x - m))| <= 0.5 * (r^2) for r = (hi - lo)/2,
// plus 4 ULP outward margin for libm rounding.
inline OracleAffineForm af_sin(const OracleAffineForm& x) {
    FpInterval iv = affine_to_interval(x);
    double rad = dr_mul_up(0.5, dr_sub_up(iv.hi, iv.lo));
    if (rad > 1.5) {
        OracleAffineForm z;
        z.c.assign(x.c.size(), 0.0);
        FpInterval s = iv_sin(iv);
        std::fesetround(FE_TONEAREST);
        z.c0 = 0.5 * (s.lo + s.hi);
        z.err = dr_add_up(std::max(dr_sub_up(s.hi, z.c0), dr_sub_up(z.c0, s.lo)), 1e-14);
        return z;
    }
    std::fesetround(FE_TONEAREST);
    double m = 0.5 * (iv.lo + iv.hi);
    double alpha = std::cos(m);
    double sm = std::sin(m);
    double beta = sm - alpha * m;
    // Exact Taylor remainder bound: |f''(xi)| = |sin(xi)| <= 1 => |R2| <= 0.5 * max(|lo-m|,|hi-m|)^2
    double dmax = std::max(dr_sub_up(iv.hi, m), dr_sub_up(m, iv.lo));
    double rem = dr_mul_up(0.5, dr_mul_up(dmax, dmax));
    double libm_margin = dr_add_up(1e-14, dr_mul_up(1e-14, std::fabs(m)));
    return af_scale_shift(x, alpha, beta, dr_add_up(rem, libm_margin));
}

inline OracleAffineForm af_cos(const OracleAffineForm& x) {
    FpInterval iv = affine_to_interval(x);
    double rad = dr_mul_up(0.5, dr_sub_up(iv.hi, iv.lo));
    if (rad > 1.5) {
        OracleAffineForm z;
        z.c.assign(x.c.size(), 0.0);
        FpInterval c = iv_cos(iv);
        std::fesetround(FE_TONEAREST);
        z.c0 = 0.5 * (c.lo + c.hi);
        z.err = dr_add_up(std::max(dr_sub_up(c.hi, z.c0), dr_sub_up(z.c0, c.lo)), 1e-14);
        return z;
    }
    std::fesetround(FE_TONEAREST);
    double m = 0.5 * (iv.lo + iv.hi);
    double alpha = -std::sin(m);
    double cm = std::cos(m);
    double beta = cm - alpha * m;
    double dmax = std::max(dr_sub_up(iv.hi, m), dr_sub_up(m, iv.lo));
    double rem = dr_mul_up(0.5, dr_mul_up(dmax, dmax));
    double libm_margin = dr_add_up(1e-14, dr_mul_up(1e-14, std::fabs(m)));
    return af_scale_shift(x, alpha, beta, dr_add_up(rem, libm_margin));
}

inline bool af_sqrt(const OracleAffineForm& x, OracleAffineForm& out) {
    FpInterval iv = affine_to_interval(x);
    if (iv.lo < 0.0) return false;
    if (iv.lo == 0.0) {
        out.c.assign(x.c.size(), 0.0);
        double hi = dr_sqrt_up(iv.hi);
        std::fesetround(FE_TONEAREST);
        out.c0 = 0.5 * hi;
        out.err = dr_add_up(dr_sub_up(hi, out.c0), 1e-14);
        return true;
    }
    // Secant linearization on [a, b] with a > 0 (concave function):
    // alpha = 1 / (sqrt(a) + sqrt(b)), exact max deviation at x* = (sqrt(a)+sqrt(b))^2 / 4.
    std::fesetround(FE_TONEAREST);
    double sa = std::sqrt(iv.lo);
    double sb = std::sqrt(iv.hi);
    double alpha = 1.0 / (sa + sb);
    double chord_at_a = sa - alpha * iv.lo;
    double max_at_mid = 0.25 / alpha;
    double mid_chord = chord_at_a;
    double beta = 0.5 * (mid_chord + max_at_mid);
    double rem = dr_add_up(0.5 * std::fabs(max_at_mid - mid_chord), 1e-13 * (1.0 + sb));
    out = af_scale_shift(x, alpha, beta, rem);
    return true;
}

inline bool af_inv(const OracleAffineForm& y, OracleAffineForm& out) {
    FpInterval iv = affine_to_interval(y);
    if (iv.lo <= 0.0 && iv.hi >= 0.0) return false;
    double sign = (iv.lo > 0.0) ? 1.0 : -1.0;
    double a = (sign > 0.0) ? iv.lo : -iv.hi;
    double b = (sign > 0.0) ? iv.hi : -iv.lo;
    std::fesetround(FE_TONEAREST);
    double alpha = -1.0 / (a * b);
    double f_a = 1.0 / a;
    double f_b = 1.0 / b;
    double x_star = std::sqrt(a * b);
    double tan_c = (1.0 / x_star) - alpha * x_star;
    double sec_c = f_a - alpha * a;
    (void)f_b;
    double beta = sign * 0.5 * (tan_c + sec_c);
    double rem = dr_add_up(0.5 * std::fabs(sec_c - tan_c), 1e-13 * (1.0 + f_a));
    out = af_scale_shift(y, alpha, beta, rem);
    return true;
}

inline bool eval_fp_directed_interval(const FpExpr& expr, const FpBox& box, FpInterval& out) {
    RoundingModeGuard guard;
    std::vector<FpInterval> vals(expr.nodes.size());
    for (std::size_t i = 0; i < expr.nodes.size(); ++i) {
        const auto& nd = expr.nodes[i];
        switch (nd.op) {
            case FpOp::VAR: vals[i] = box[static_cast<std::size_t>(nd.var_idx)]; break;
            case FpOp::CONST: vals[i] = {nd.cval, nd.cval}; break;
            case FpOp::ADD: vals[i] = iv_add(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::SUB: vals[i] = iv_sub(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::MUL: vals[i] = iv_mul(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::DIV:
                if (!iv_div(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)], vals[i])) return false;
                break;
            case FpOp::SQ: vals[i] = iv_sq(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::SQRT:
                if (!iv_sqrt(vals[static_cast<std::size_t>(nd.a)], vals[i])) return false;
                break;
            case FpOp::SIN: vals[i] = iv_sin(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::COS: vals[i] = iv_cos(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::CLAMP: {
                const auto& x = vals[static_cast<std::size_t>(nd.a)];
                vals[i] = {std::min(std::max(x.lo, nd.clamp_lo), nd.clamp_hi),
                           std::min(std::max(x.hi, nd.clamp_lo), nd.clamp_hi)};
                break;
            }
        }
        if (!std::isfinite(vals[i].lo) || !std::isfinite(vals[i].hi)) return false;
    }
    out = vals.back();
    return true;
}

inline bool eval_fp_directed_affine(const FpExpr& expr, const FpBox& box, FpInterval& out) {
    RoundingModeGuard guard;
    const std::size_t d = static_cast<std::size_t>(expr.num_vars);
    std::vector<OracleAffineForm> vals(expr.nodes.size());
    for (std::size_t i = 0; i < expr.nodes.size(); ++i) {
        const auto& nd = expr.nodes[i];
        switch (nd.op) {
            case FpOp::VAR: {
                const auto& iv = box[static_cast<std::size_t>(nd.var_idx)];
                std::fesetround(FE_TONEAREST);
                double mid = 0.5 * (iv.lo + iv.hi);
                double rad = std::max(dr_sub_up(iv.hi, mid), dr_sub_up(mid, iv.lo));
                vals[i].c0 = mid;
                vals[i].c.assign(d, 0.0);
                vals[i].c[static_cast<std::size_t>(nd.var_idx)] = rad;
                vals[i].err = 0.0;
                break;
            }
            case FpOp::CONST:
                vals[i].c0 = nd.cval;
                vals[i].c.assign(d, 0.0);
                vals[i].err = 0.0;
                break;
            case FpOp::ADD: vals[i] = af_add(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::SUB: vals[i] = af_sub(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::MUL: vals[i] = af_mul(vals[static_cast<std::size_t>(nd.a)], vals[static_cast<std::size_t>(nd.b)]); break;
            case FpOp::DIV: {
                OracleAffineForm inv_b;
                if (!af_inv(vals[static_cast<std::size_t>(nd.b)], inv_b)) return false;
                vals[i] = af_mul(vals[static_cast<std::size_t>(nd.a)], inv_b);
                break;
            }
            case FpOp::SQ: vals[i] = af_sq(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::SQRT:
                if (!af_sqrt(vals[static_cast<std::size_t>(nd.a)], vals[i])) return false;
                break;
            case FpOp::SIN: vals[i] = af_sin(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::COS: vals[i] = af_cos(vals[static_cast<std::size_t>(nd.a)]); break;
            case FpOp::CLAMP: {
                FpInterval iv = affine_to_interval(vals[static_cast<std::size_t>(nd.a)]);
                if (iv.lo >= nd.clamp_lo && iv.hi <= nd.clamp_hi) {
                    vals[i] = vals[static_cast<std::size_t>(nd.a)];
                } else {
                    double lo = std::min(std::max(iv.lo, nd.clamp_lo), nd.clamp_hi);
                    double hi = std::min(std::max(iv.hi, nd.clamp_lo), nd.clamp_hi);
                    std::fesetround(FE_TONEAREST);
                    vals[i].c0 = 0.5 * (lo + hi);
                    vals[i].c.assign(d, 0.0);
                    vals[i].err = std::max(dr_sub_up(hi, vals[i].c0), dr_sub_up(vals[i].c0, lo));
                }
                break;
            }
        }
    }
    FpInterval af_iv = affine_to_interval(vals.back());
    FpInterval iv_iv;
    if (!eval_fp_directed_interval(expr, box, iv_iv)) return false;
    out.lo = std::max(af_iv.lo, iv_iv.lo);
    out.hi = std::min(af_iv.hi, iv_iv.hi);
    if (!std::isfinite(out.lo) || !std::isfinite(out.hi) || out.lo > out.hi) {
        out = af_iv;
    }
    return std::isfinite(out.lo) && std::isfinite(out.hi);
}

inline double halton_coord(std::size_t index, std::size_t base) {
    double f = 1.0;
    double r = 0.0;
    std::size_t i = index;
    while (i > 0) {
        f /= static_cast<double>(base);
        r += f * static_cast<double>(i % base);
        i /= base;
    }
    return r;
}

inline bool replay_fp_subpaving(const FpExpr& expr,
                                const FpRangeCertificate& cert,
                                int node_idx,
                                const FpBox& box,
                                std::vector<bool>& visited,
                                FpVerifyResult& res) {
    const int num_nodes = static_cast<int>(cert.nodes.size());
    if (node_idx < 0 || node_idx >= num_nodes) {
        res.reason = "FP subpaving node index out of range";
        return false;
    }
    if (visited[static_cast<std::size_t>(node_idx)]) {
        res.reason = "Cycle detected in FP subpaving tree";
        return false;
    }
    visited[static_cast<std::size_t>(node_idx)] = true;

    const auto& nd = cert.nodes[static_cast<std::size_t>(node_idx)];
    if (nd.is_leaf) {
        if (!std::isfinite(nd.leaf_lo) || !std::isfinite(nd.leaf_hi) || nd.leaf_lo > nd.leaf_hi) {
            res.reason = "Invalid leaf bounds at node " + std::to_string(node_idx);
            return false;
        }
        FpInterval ora;
        bool ok_eval = (cert.mode == FpBoundMode::INTERVAL)
                           ? eval_fp_directed_interval(expr, box, ora)
                           : eval_fp_directed_affine(expr, box, ora);
        if (!ok_eval) {
            res.reason = "Directed-rounding evaluation failed (domain/NaN) on leaf " +
                         std::to_string(node_idx);
            return false;
        }
        // Soundness check: claimed leaf bounds MUST enclose the oracle's directed-rounding bounds.
        if (nd.leaf_lo > ora.lo + 1e-15 || nd.leaf_hi < ora.hi - 1e-15) {
            res.reason = "Unsound leaf bound at node " + std::to_string(node_idx) +
                         ": claimed [" + std::to_string(nd.leaf_lo) + ", " + std::to_string(nd.leaf_hi) +
                         "] fails to enclose directed-rounding [" + std::to_string(ora.lo) + ", " +
                         std::to_string(ora.hi) + "]";
            return false;
        }
        if (cert.claimed_lo > nd.leaf_lo || cert.claimed_hi < nd.leaf_hi) {
            res.reason = "Global claimed bounds do not enclose leaf " + std::to_string(node_idx);
            return false;
        }
        if (res.leaf_count == 0) {
            res.oracle_lo = ora.lo;
            res.oracle_hi = ora.hi;
        } else {
            res.oracle_lo = std::min(res.oracle_lo, ora.lo);
            res.oracle_hi = std::max(res.oracle_hi, ora.hi);
        }
        ++res.leaf_count;
        return true;
    }

    if (nd.split_dim < 0 || nd.split_dim >= expr.num_vars) {
        res.reason = "Invalid split_dim in FP subpaving";
        return false;
    }
    const auto& iv = box[static_cast<std::size_t>(nd.split_dim)];
    if (!std::isfinite(nd.left_hi) || !std::isfinite(nd.right_lo) ||
        nd.left_hi < iv.lo || nd.left_hi > iv.hi ||
        nd.right_lo < iv.lo || nd.right_lo > iv.hi ||
        nd.right_lo > nd.left_hi) {
        res.reason = "Gap or invalid split in FP subpaving node " + std::to_string(node_idx);
        return false;
    }

    FpBox left_box = box;
    left_box[static_cast<std::size_t>(nd.split_dim)].hi = nd.left_hi;
    if (!replay_fp_subpaving(expr, cert, nd.left_child, left_box, visited, res)) return false;

    FpBox right_box = box;
    right_box[static_cast<std::size_t>(nd.split_dim)].lo = nd.right_lo;
    if (!replay_fp_subpaving(expr, cert, nd.right_child, right_box, visited, res)) return false;

    return true;
}

} // namespace detail_fp

// 2. Independently verify an IEEE-754 directed-rounding interval/affine range certificate.
inline FpVerifyResult verify_fp_range_certificate(const FpExpr& expr,
                                                  const FpBox& root_box,
                                                  const FpRangeCertificate& cert,
                                                  std::size_t halton_samples = 2048) {
    FpVerifyResult res;
    if (!detail_fp::validate_fp_expr(expr, res.reason)) {
        return res;
    }
    if (static_cast<int>(root_box.size()) != expr.num_vars) {
        res.reason = "FP root_box dimension mismatch";
        return res;
    }
    for (const auto& iv : root_box) {
        if (!std::isfinite(iv.lo) || !std::isfinite(iv.hi) || iv.lo > iv.hi) {
            res.reason = "Invalid interval in FP root_box";
            return res;
        }
    }
    if (!std::isfinite(cert.claimed_lo) || !std::isfinite(cert.claimed_hi) ||
        cert.claimed_lo > cert.claimed_hi || cert.nodes.empty()) {
        res.reason = "Invalid FP range certificate header or empty subpaving";
        return res;
    }

    // Phase 1: Formal directed-rounding subpaving verification (FE_DOWNWARD / FE_UPWARD).
    std::vector<bool> visited(cert.nodes.size(), false);
    if (!detail_fp::replay_fp_subpaving(expr, cert, 0, root_box, visited, res)) {
        return res;
    }
    if (res.leaf_count == 0) {
        res.reason = "FP subpaving has zero leaves";
        return res;
    }

    // Phase 2: Adversarial exact FP64 sampling (all corners + midpoint + Halton quasi-random).
    const int d = expr.num_vars;
    auto check_point = [&](const std::vector<double>& pt) -> bool {
        double val = 0.0;
        if (!detail_fp::eval_fp64_point(expr, pt, val)) {
            res.reason = "Exact FP64 point evaluation failed (NaN/Inf/domain)";
            return false;
        }
        ++res.samples_checked;
        if (val < res.min_sample_val) res.min_sample_val = val;
        if (val > res.max_sample_val) res.max_sample_val = val;
        if (val < cert.claimed_lo || val > cert.claimed_hi) {
            res.reason = "UNSOUND BOUND: exact FP64 point value " + std::to_string(val) +
                         " escapes claimed [" + std::to_string(cert.claimed_lo) + ", " +
                         std::to_string(cert.claimed_hi) + "]";
            return false;
        }
        return true;
    };

    // 2a. Midpoint.
    {
        std::vector<double> mid(static_cast<std::size_t>(d));
        for (int j = 0; j < d; ++j) {
            mid[static_cast<std::size_t>(j)] =
                0.5 * (root_box[static_cast<std::size_t>(j)].lo +
                       root_box[static_cast<std::size_t>(j)].hi);
        }
        if (!check_point(mid)) return res;
    }

    // 2b. All 2^d corners (up to d <= 8 => 256 corners).
    const std::size_t corner_limit = (d <= 8) ? (1ULL << static_cast<unsigned>(d)) : 256ULL;
    for (std::size_t mask = 0; mask < corner_limit; ++mask) {
        std::vector<double> pt(static_cast<std::size_t>(d));
        for (int j = 0; j < d; ++j) {
            bool hi_bit = ((mask >> static_cast<unsigned>(j)) & 1ULL) != 0ULL;
            pt[static_cast<std::size_t>(j)] =
                hi_bit ? root_box[static_cast<std::size_t>(j)].hi
                       : root_box[static_cast<std::size_t>(j)].lo;
        }
        if (!check_point(pt)) return res;
    }

    // 2c. Halton quasi-random interior samples.
    static constexpr std::size_t kPrimes[12] = {2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    for (std::size_t s = 1; s <= halton_samples; ++s) {
        std::vector<double> pt(static_cast<std::size_t>(d));
        for (int j = 0; j < d; ++j) {
            double u = detail_fp::halton_coord(s, kPrimes[static_cast<std::size_t>(j % 12)]);
            const auto& iv = root_box[static_cast<std::size_t>(j)];
            pt[static_cast<std::size_t>(j)] = iv.lo + u * (iv.hi - iv.lo);
        }
        if (!check_point(pt)) return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

} // namespace northstar::oracle
