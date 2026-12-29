#pragma once

#include "farkas_oracle.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// NorthStar-Verify v6.0.0 Frozen Oracle (SHA-256 locked in ORACLE_V6.sha256)
//
// 1. Certified QF_EUF Congruence-Closure Proof & Model Verifier:
//    - UNSAT proof verifier: independently checks formal equality proof steps
//      (AXIOM, REFL, SYMM, TRANS, CONG) deriving lhs == rhs from ground
//      equalities and uninterpreted function symbols to contradict an asserted
//      disequality lhs != rhs (zero false positives, zero forward references).
//    - SAT model verifier: verifies every asserted equality, disequality, and
//      function-congruence axiom holds under the returned partition.
//
// 2. Certified QF_LIA Integer Branch-and-Bound Proof-Tree & Witness Verifier:
//    - SAT integer witness: verifies integrality (|x_i - round(x_i)| < 1e-12)
//      AND primal feasibility A x <= b (max_viol < 1e-9 via frozen farkas_oracle).
//    - UNSAT branch-and-bound proof tree: replays the binary proof tree from
//      the root, verifying every internal node branches cleanly on a valid
//      integer variable x_j <= left_upper vs x_j >= right_lower with zero gap
//      in Z (right_lower <= left_upper + 1) and EVERY leaf carries an
//      independent Farkas LP infeasibility certificate verified by frozen
//      oracle/farkas_oracle.hpp (y >= -1e-12, ||y^T A||_inf < 1e-9, y^T b < -1e-7).
// ============================================================================

// ----------------------------------------------------------------------------
// 1. Certified QF_EUF Congruence-Closure Verifier
// ----------------------------------------------------------------------------

struct EufTerm {
    std::string symbol;      // constant or uninterpreted function symbol name
    std::vector<int> args;   // argument term IDs (empty for 0-ary constants)
};

struct EufEq {
    int lhs = -1;
    int rhs = -1;
};

struct EufInstance {
    std::vector<EufTerm> terms;       // term IDs 0 .. terms.size() - 1
    std::vector<EufEq> equalities;    // asserted equalities lhs == rhs
    std::vector<EufEq> disequalities; // asserted disequalities lhs != rhs
};

enum class EufProofRule {
    AXIOM, // asserts equalities[axiom_index]: lhs == rhs
    REFL,  // derives t == t
    SYMM,  // from premise[0] (a == b), derives b == a
    TRANS, // from premise[0] (a == b) and premise[1] (b == c), derives a == c
    CONG   // from premises[k] (arg_L[k] == arg_R[k]) for all k, derives f(arg_L) == f(arg_R)
};

struct EufProofStep {
    EufProofRule rule = EufProofRule::REFL;
    int lhs = -1;
    int rhs = -1;
    int axiom_index = -1;        // used iff rule == AXIOM
    std::vector<int> premises;   // strictly earlier step indices (< current step index)
};

struct EufUnsatProof {
    int disequality_index = -1;       // index into inst.disequalities contradicted
    std::vector<EufProofStep> steps;  // final step must prove diseq.lhs == diseq.rhs
};

struct EufVerifyResult {
    bool ok = false;
    std::size_t steps_checked = 0;
    std::size_t num_classes = 0;
    std::string reason;
};

namespace detail_v6 {

inline bool validate_euf_instance(const EufInstance& inst, std::string& err) {
    const int n = static_cast<int>(inst.terms.size());
    if (n <= 0) {
        err = "EUF instance has no terms";
        return false;
    }
    for (int i = 0; i < n; ++i) {
        const auto& t = inst.terms[static_cast<std::size_t>(i)];
        if (t.symbol.empty()) {
            err = "EUF term " + std::to_string(i) + " has empty symbol";
            return false;
        }
        for (int a : t.args) {
            if (a < 0 || a >= n) {
                err = "EUF term " + std::to_string(i) + " has out-of-range arg " + std::to_string(a);
                return false;
            }
        }
    }
    for (std::size_t i = 0; i < inst.equalities.size(); ++i) {
        const auto& eq = inst.equalities[i];
        if (eq.lhs < 0 || eq.lhs >= n || eq.rhs < 0 || eq.rhs >= n) {
            err = "EUF equality " + std::to_string(i) + " has out-of-range term ID";
            return false;
        }
    }
    for (std::size_t i = 0; i < inst.disequalities.size(); ++i) {
        const auto& deq = inst.disequalities[i];
        if (deq.lhs < 0 || deq.lhs >= n || deq.rhs < 0 || deq.rhs >= n) {
            err = "EUF disequality " + std::to_string(i) + " has out-of-range term ID";
            return false;
        }
    }
    return true;
}

} // namespace detail_v6

// 1a. Independently verify a formal QF_EUF UNSAT congruence-closure proof.
inline EufVerifyResult verify_euf_unsat_proof(const EufInstance& inst,
                                              const EufUnsatProof& proof) {
    EufVerifyResult res;
    if (!detail_v6::validate_euf_instance(inst, res.reason)) {
        return res;
    }

    const int num_terms = static_cast<int>(inst.terms.size());
    const int num_eqs = static_cast<int>(inst.equalities.size());
    const int num_diseqs = static_cast<int>(inst.disequalities.size());

    if (proof.disequality_index < 0 || proof.disequality_index >= num_diseqs) {
        res.reason = "Invalid disequality_index in EUF UNSAT proof";
        return res;
    }
    if (proof.steps.empty()) {
        res.reason = "EUF UNSAT proof has zero steps";
        return res;
    }

    const int num_steps = static_cast<int>(proof.steps.size());
    for (int i = 0; i < num_steps; ++i) {
        const auto& st = proof.steps[static_cast<std::size_t>(i)];
        if (st.lhs < 0 || st.lhs >= num_terms || st.rhs < 0 || st.rhs >= num_terms) {
            res.reason = "Step " + std::to_string(i) + " has out-of-range lhs/rhs term ID";
            return res;
        }
        for (int p : st.premises) {
            if (p < 0 || p >= i) {
                res.reason = "Step " + std::to_string(i) + " references invalid/non-earlier premise " +
                             std::to_string(p);
                return res;
            }
        }

        switch (st.rule) {
            case EufProofRule::AXIOM: {
                if (!st.premises.empty()) {
                    res.reason = "Step " + std::to_string(i) + " AXIOM must have 0 premises";
                    return res;
                }
                if (st.axiom_index < 0 || st.axiom_index >= num_eqs) {
                    res.reason = "Step " + std::to_string(i) + " AXIOM has out-of-range axiom_index";
                    return res;
                }
                const auto& ax = inst.equalities[static_cast<std::size_t>(st.axiom_index)];
                if (ax.lhs != st.lhs || ax.rhs != st.rhs) {
                    res.reason = "Step " + std::to_string(i) + " AXIOM does not match asserted equality";
                    return res;
                }
                break;
            }
            case EufProofRule::REFL: {
                if (!st.premises.empty()) {
                    res.reason = "Step " + std::to_string(i) + " REFL must have 0 premises";
                    return res;
                }
                if (st.lhs != st.rhs) {
                    res.reason = "Step " + std::to_string(i) + " REFL requires lhs == rhs";
                    return res;
                }
                break;
            }
            case EufProofRule::SYMM: {
                if (st.premises.size() != 1) {
                    res.reason = "Step " + std::to_string(i) + " SYMM requires exactly 1 premise";
                    return res;
                }
                const auto& p0 = proof.steps[static_cast<std::size_t>(st.premises[0])];
                if (p0.lhs != st.rhs || p0.rhs != st.lhs) {
                    res.reason = "Step " + std::to_string(i) + " SYMM premise mismatch";
                    return res;
                }
                break;
            }
            case EufProofRule::TRANS: {
                if (st.premises.size() != 2) {
                    res.reason = "Step " + std::to_string(i) + " TRANS requires exactly 2 premises";
                    return res;
                }
                const auto& p0 = proof.steps[static_cast<std::size_t>(st.premises[0])];
                const auto& p1 = proof.steps[static_cast<std::size_t>(st.premises[1])];
                if (p0.lhs != st.lhs || p0.rhs != p1.lhs || p1.rhs != st.rhs) {
                    res.reason = "Step " + std::to_string(i) + " TRANS chain mismatch";
                    return res;
                }
                break;
            }
            case EufProofRule::CONG: {
                const auto& tL = inst.terms[static_cast<std::size_t>(st.lhs)];
                const auto& tR = inst.terms[static_cast<std::size_t>(st.rhs)];
                if (tL.symbol != tR.symbol) {
                    res.reason = "Step " + std::to_string(i) + " CONG function symbol mismatch (" +
                                 tL.symbol + " vs " + tR.symbol + ")";
                    return res;
                }
                if (tL.args.size() != tR.args.size()) {
                    res.reason = "Step " + std::to_string(i) + " CONG arity mismatch";
                    return res;
                }
                if (st.premises.size() != tL.args.size()) {
                    res.reason = "Step " + std::to_string(i) + " CONG premise count does not match arity";
                    return res;
                }
                for (std::size_t k = 0; k < tL.args.size(); ++k) {
                    const auto& pk = proof.steps[static_cast<std::size_t>(st.premises[k])];
                    if (pk.lhs != tL.args[k] || pk.rhs != tR.args[k]) {
                        res.reason = "Step " + std::to_string(i) + " CONG arg " + std::to_string(k) +
                                     " premise mismatch";
                        return res;
                    }
                }
                break;
            }
        }
        ++res.steps_checked;
    }

    const auto& last = proof.steps.back();
    const auto& target = inst.disequalities[static_cast<std::size_t>(proof.disequality_index)];
    if (last.lhs != target.lhs || last.rhs != target.rhs) {
        res.reason = "Final EUF proof step does not derive target disequality lhs == rhs";
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

// 1b. Independently verify a QF_EUF SAT partition / finite interpretation.
inline EufVerifyResult verify_euf_sat_model(const EufInstance& inst,
                                            const std::vector<int>& partition) {
    EufVerifyResult res;
    if (!detail_v6::validate_euf_instance(inst, res.reason)) {
        return res;
    }
    const std::size_t n = inst.terms.size();
    if (partition.size() != n) {
        res.reason = "EUF SAT partition size mismatch";
        return res;
    }

    // 1. Check all asserted equalities hold under partition.
    for (std::size_t i = 0; i < inst.equalities.size(); ++i) {
        const auto& eq = inst.equalities[i];
        if (partition[static_cast<std::size_t>(eq.lhs)] !=
            partition[static_cast<std::size_t>(eq.rhs)]) {
            res.reason = "EUF SAT partition violates asserted equality " + std::to_string(i);
            return res;
        }
    }

    // 2. Check all asserted disequalities hold under partition.
    for (std::size_t i = 0; i < inst.disequalities.size(); ++i) {
        const auto& deq = inst.disequalities[i];
        if (partition[static_cast<std::size_t>(deq.lhs)] ==
            partition[static_cast<std::size_t>(deq.rhs)]) {
            res.reason = "EUF SAT partition violates asserted disequality " + std::to_string(i);
            return res;
        }
    }

    // 3. Check function congruence axiom across all terms.
    using FuncKey = std::pair<std::string, std::vector<int>>;
    std::map<FuncKey, int> interp;
    std::set<int> classes;
    for (std::size_t i = 0; i < n; ++i) {
        int val = partition[i];
        classes.insert(val);
        const auto& t = inst.terms[i];
        std::vector<int> mapped_args;
        mapped_args.reserve(t.args.size());
        for (int a : t.args) {
            mapped_args.push_back(partition[static_cast<std::size_t>(a)]);
        }
        FuncKey key{t.symbol, std::move(mapped_args)};
        auto it = interp.find(key);
        if (it == interp.end()) {
            interp.emplace(std::move(key), val);
        } else if (it->second != val) {
            res.reason = "EUF SAT partition violates function congruence for symbol '" + t.symbol + "'";
            return res;
        }
    }

    res.ok = true;
    res.num_classes = classes.size();
    res.reason = "OK";
    return res;
}

// ----------------------------------------------------------------------------
// 2. Certified QF_LIA Integer Branch-and-Bound Proof-Tree Verifier
// ----------------------------------------------------------------------------

struct LiaSatVerifyResult {
    bool ok = false;
    double max_integrality_err = 0.0;
    double max_primal_violation = 0.0;
    std::string reason;
};

struct LiaBnbNode {
    bool is_leaf = false;

    // Internal branching node:
    //   left child adds:  +x[branch_var] <= left_upper
    //   right child adds: -x[branch_var] <= -right_lower  (i.e. x[branch_var] >= right_lower)
    // Soundness over Z requires: right_lower <= left_upper + 1 (zero gap in Z).
    int branch_var = -1;
    int64_t left_upper = 0;
    int64_t right_lower = 1;
    int left_child = -1;
    int right_child = -1;

    // Leaf node: Farkas certificate y for local LP (base rows followed by path branch rows).
    std::vector<double> farkas_y;
};

struct LiaBnbProofTree {
    int root = 0;
    std::vector<LiaBnbNode> nodes;
};

struct LiaUnsatVerifyResult {
    bool ok = false;
    std::size_t leaf_count = 0;
    std::size_t internal_count = 0;
    std::size_t max_depth = 0;
    double worst_yTA_inf = 0.0;
    double max_yTb = -std::numeric_limits<double>::infinity();
    std::string reason;
};

// 2a. Independently verify QF_LIA SAT integer witness:
//     |x_j - round(x_j)| < 1e-12 AND A x <= b (max_viol < 1e-9).
inline LiaSatVerifyResult verify_lia_sat_model(const LraInstance& inst,
                                               const std::vector<double>& x,
                                               double int_tol = 1e-12,
                                               double primal_tol = 1e-9) {
    LiaSatVerifyResult res;
    if (!detail_v4::validate_matrix_ab(inst, res.reason)) {
        return res;
    }
    const std::size_t n = static_cast<std::size_t>(inst.num_vars);
    if (x.size() != n) {
        res.reason = "LIA SAT witness size mismatch";
        return res;
    }
    double max_int_err = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        if (!std::isfinite(x[j])) {
            res.reason = "Non-finite value in LIA SAT witness";
            return res;
        }
        double err = std::fabs(x[j] - std::round(x[j]));
        if (err > max_int_err) {
            max_int_err = err;
        }
    }
    res.max_integrality_err = max_int_err;
    if (!(max_int_err < int_tol)) {
        res.reason = "LIA witness violates integrality: max|x_j - round(x_j)| = " +
                     std::to_string(max_int_err) + " >= " + std::to_string(int_tol);
        return res;
    }

    LraPrimalVerifyResult pchk = verify_lra_primal(inst, x, primal_tol);
    res.max_primal_violation = pchk.max_violation;
    if (!pchk.ok) {
        res.reason = "LIA primal feasibility failed: " + pchk.reason;
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

namespace detail_v6 {

inline bool replay_lia_bnb_node(const LiaBnbProofTree& tree,
                                int node_idx,
                                std::size_t depth,
                                LraInstance& local_inst,
                                std::vector<bool>& visited,
                                LiaUnsatVerifyResult& res) {
    const int num_nodes = static_cast<int>(tree.nodes.size());
    if (node_idx < 0 || node_idx >= num_nodes) {
        res.reason = "LIA B&B node index out of range: " + std::to_string(node_idx);
        return false;
    }
    if (visited[static_cast<std::size_t>(node_idx)]) {
        res.reason = "Cycle or shared-node revisit detected in LIA B&B proof tree at node " +
                     std::to_string(node_idx);
        return false;
    }
    visited[static_cast<std::size_t>(node_idx)] = true;
    if (depth > res.max_depth) {
        res.max_depth = depth;
    }

    const auto& node = tree.nodes[static_cast<std::size_t>(node_idx)];
    if (node.is_leaf) {
        FarkasVerifyResult fchk = verify_farkas_certificate(local_inst, node.farkas_y);
        if (!fchk.ok) {
            res.reason = "Leaf node " + std::to_string(node_idx) +
                         " Farkas verification failed: " + fchk.reason;
            return false;
        }
        ++res.leaf_count;
        if (fchk.yTA_inf_norm > res.worst_yTA_inf) {
            res.worst_yTA_inf = fchk.yTA_inf_norm;
        }
        if (fchk.yTb > res.max_yTb) {
            res.max_yTb = fchk.yTb;
        }
        return true;
    }

    // Internal branching node validation.
    if (node.branch_var < 0 || node.branch_var >= local_inst.num_vars) {
        res.reason = "Internal node " + std::to_string(node_idx) +
                     " has invalid branch_var " + std::to_string(node.branch_var);
        return false;
    }

    // Ensure integer bounds are representable exactly in IEEE-754 double (|val| <= 2^50).
    constexpr int64_t MAX_EXACT_BOUND = (1LL << 50);
    if (node.left_upper < -MAX_EXACT_BOUND || node.left_upper > MAX_EXACT_BOUND ||
        node.right_lower < -MAX_EXACT_BOUND || node.right_lower > MAX_EXACT_BOUND) {
        res.reason = "Internal node " + std::to_string(node_idx) +
                     " branch bound exceeds exact FP64 integer range";
        return false;
    }

    // Zero-gap check in Z: every integer z must satisfy z <= left_upper OR z >= right_lower.
    if (node.right_lower > node.left_upper + 1) {
        res.reason = "Internal node " + std::to_string(node_idx) +
                     " has integer gap between left_upper=" + std::to_string(node.left_upper) +
                     " and right_lower=" + std::to_string(node.right_lower);
        return false;
    }

    ++res.internal_count;

    // Left child: x[branch_var] <= left_upper
    {
        std::vector<double> row(static_cast<std::size_t>(local_inst.num_vars), 0.0);
        row[static_cast<std::size_t>(node.branch_var)] = 1.0;
        local_inst.A.push_back(std::move(row));
        local_inst.b.push_back(static_cast<double>(node.left_upper));
        bool ok_left = replay_lia_bnb_node(tree, node.left_child, depth + 1, local_inst, visited, res);
        local_inst.A.pop_back();
        local_inst.b.pop_back();
        if (!ok_left) return false;
    }

    // Right child: -x[branch_var] <= -right_lower  (x[branch_var] >= right_lower)
    {
        std::vector<double> row(static_cast<std::size_t>(local_inst.num_vars), 0.0);
        row[static_cast<std::size_t>(node.branch_var)] = -1.0;
        local_inst.A.push_back(std::move(row));
        local_inst.b.push_back(-static_cast<double>(node.right_lower));
        bool ok_right = replay_lia_bnb_node(tree, node.right_child, depth + 1, local_inst, visited, res);
        local_inst.A.pop_back();
        local_inst.b.pop_back();
        if (!ok_right) return false;
    }

    return true;
}

} // namespace detail_v6

// 2b. Independently verify QF_LIA UNSAT Branch-and-Bound proof tree.
inline LiaUnsatVerifyResult verify_lia_unsat_proof(const LraInstance& inst,
                                                   const LiaBnbProofTree& tree) {
    LiaUnsatVerifyResult res;
    if (!detail_v4::validate_matrix_ab(inst, res.reason)) {
        return res;
    }
    if (tree.nodes.empty()) {
        res.reason = "LIA B&B proof tree is empty";
        return res;
    }
    if (tree.root < 0 || tree.root >= static_cast<int>(tree.nodes.size())) {
        res.reason = "LIA B&B proof tree root index out of range";
        return res;
    }

    LraInstance local_inst = inst;
    std::vector<bool> visited(tree.nodes.size(), false);
    if (!detail_v6::replay_lia_bnb_node(tree, tree.root, 0, local_inst, visited, res)) {
        return res;
    }
    if (res.leaf_count == 0) {
        res.reason = "LIA B&B proof tree has zero verified leaves";
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

} // namespace northstar::oracle
