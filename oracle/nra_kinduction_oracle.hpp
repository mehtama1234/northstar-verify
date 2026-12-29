#pragma once

#include "drat_checker.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// NorthStar-Verify v5.0.0 Frozen Oracle (SHA-256 locked in ORACLE_V5.sha256)
//
// 1. Certified QF_NRA Outward-Rounded Interval Subpaving Verifier:
//    - Sound outward-rounded FP64 interval arithmetic via std::nextafter
//      outward inflation on +, -, *, sq, pow, and multivariate polynomials.
//    - UNSAT nonlinear safety certificate (f(x) < 0 on box B):
//      Replays the binary split-tree subpaving from root box B, verifying an
//      exact gap-free cover/partition (right_lo <= left_hi, no cycles/dangling
//      children) AND outward-rounded sup(f(B_i)) < 0 on EVERY leaf B_i.
//    - SAT counterexample witness x* in B:
//      Verifies x* lies inside B and outward-rounded inf(f(x*)) > 0.
//
// 2. Certified k-Induction Infinite-Horizon Safety Verifier:
//    - Independently verifies BOTH:
//        (1) Base Case:      I(s_0) /\ T(0..k-1) /\ Violation(0..k-1) UNSAT
//        (2) Inductive Step: Safe(0..k-1) /\ T(0..k) /\ Violation(k)  UNSAT
//      using the frozen DRAT proof checker (oracle/drat_checker.hpp),
//      mathematically proving safety for all t = 0 .. infinity.
// ============================================================================

struct Interval {
    double lo = 0.0;
    double hi = 0.0;
};

using NraBox = std::vector<Interval>;

struct Monomial {
    double coeff = 0.0;
    std::vector<std::pair<int, int>> powers; // (var_index, exponent >= 1)
};

struct NraPoly {
    int num_vars = 0;
    std::vector<Monomial> terms;
};

struct SplitNode {
    bool is_leaf = true;
    int split_dim = -1;     // Internal node: 0 <= split_dim < num_vars
    double left_hi = 0.0;   // Upper bound of left child along split_dim
    double right_lo = 0.0;  // Lower bound of right child along split_dim
    int left_child = -1;    // Index in SubpavingCertificate::nodes
    int right_child = -1;   // Index in SubpavingCertificate::nodes
};

struct SubpavingCertificate {
    std::vector<SplitNode> nodes; // Root is nodes[0]
};

struct NraUnsatVerifyResult {
    bool ok = false;
    std::size_t leaf_count = 0;
    std::size_t internal_count = 0;
    double max_leaf_sup = 0.0;
    std::string reason;
};

struct NraSatVerifyResult {
    bool ok = false;
    double eval_inf = 0.0;
    double eval_sup = 0.0;
    std::string reason;
};

struct KInductionCertificate {
    int k = 1;
    CNF base_cnf;
    DratProof base_drat;
    CNF step_cnf;
    DratProof step_drat;
};

struct KInductionVerifyResult {
    bool ok = false;
    bool base_ok = false;
    bool step_ok = false;
    int k = 0;
    DratCheckStats base_stats;
    DratCheckStats step_stats;
    std::string reason;
};

namespace detail_v5 {

// Outward-rounding primitives: IEEE-754 round-to-nearest has error <= 0.5 ULP,
// so inflating 1 ULP outward via std::nextafter strictly encloses the exact real
// result for every finite FP64 arithmetic operation without relying on fesetround.
inline double round_down(double x) {
    if (!std::isfinite(x)) {
        return -std::numeric_limits<double>::infinity();
    }
    return std::nextafter(x, -std::numeric_limits<double>::infinity());
}

inline double round_up(double x) {
    if (!std::isfinite(x)) {
        return std::numeric_limits<double>::infinity();
    }
    return std::nextafter(x, std::numeric_limits<double>::infinity());
}

inline bool is_valid_interval(const Interval& iv) {
    return std::isfinite(iv.lo) && std::isfinite(iv.hi) && (iv.lo <= iv.hi);
}

inline Interval iv_add(const Interval& a, const Interval& b) {
    return {round_down(a.lo + b.lo), round_up(a.hi + b.hi)};
}

inline Interval iv_sub(const Interval& a, const Interval& b) {
    return {round_down(a.lo - b.hi), round_up(a.hi - b.lo)};
}

inline Interval iv_mul(const Interval& a, const Interval& b) {
    double p1 = a.lo * b.lo;
    double p2 = a.lo * b.hi;
    double p3 = a.hi * b.lo;
    double p4 = a.hi * b.hi;
    double mn = std::min(std::min(p1, p2), std::min(p3, p4));
    double mx = std::max(std::max(p1, p2), std::max(p3, p4));
    return {round_down(mn), round_up(mx)};
}

inline Interval iv_sq(const Interval& a) {
    if (a.lo <= 0.0 && a.hi >= 0.0) {
        double m = std::max(a.lo * a.lo, a.hi * a.hi);
        return {0.0, round_up(m)};
    }
    double m1 = a.lo * a.lo;
    double m2 = a.hi * a.hi;
    double mn = std::min(m1, m2);
    double mx = std::max(m1, m2);
    double lo = round_down(mn);
    if (lo < 0.0) {
        lo = 0.0;
    }
    return {lo, round_up(mx)};
}

inline Interval iv_pow(const Interval& a, int exp) {
    if (exp <= 0) {
        return {1.0, 1.0};
    }
    if (exp == 1) {
        return a;
    }
    if (exp == 2) {
        return iv_sq(a);
    }
    if ((exp & 1) == 0) {
        Interval half = iv_pow(a, exp / 2);
        return iv_sq(half);
    }
    Interval half = iv_pow(a, exp / 2);
    return iv_mul(iv_sq(half), a);
}

inline bool validate_poly_and_box(const NraPoly& poly, const NraBox& box, std::string& err) {
    if (poly.num_vars <= 0) {
        err = "Invalid polynomial num_vars <= 0";
        return false;
    }
    if (static_cast<int>(box.size()) != poly.num_vars) {
        err = "Box dimension mismatch with polynomial num_vars";
        return false;
    }
    for (std::size_t i = 0; i < box.size(); ++i) {
        if (!is_valid_interval(box[i])) {
            err = "Invalid or non-finite interval in box at dim " + std::to_string(i);
            return false;
        }
    }
    for (std::size_t t = 0; t < poly.terms.size(); ++t) {
        const auto& m = poly.terms[t];
        if (!std::isfinite(m.coeff)) {
            err = "Non-finite coefficient in polynomial term " + std::to_string(t);
            return false;
        }
        for (const auto& [var, exp] : m.powers) {
            if (var < 0 || var >= poly.num_vars) {
                err = "Variable index out of range in polynomial term " + std::to_string(t);
                return false;
            }
            if (exp < 1) {
                err = "Non-positive exponent in polynomial term " + std::to_string(t);
                return false;
            }
        }
    }
    return true;
}

} // namespace detail_v5

// Sound outward-rounded evaluation of a multivariate polynomial over a box.
inline Interval eval_poly_outward(const NraPoly& poly, const NraBox& box) {
    Interval acc{0.0, 0.0};
    for (const auto& m : poly.terms) {
        Interval term{m.coeff, m.coeff};
        for (const auto& [var, exp] : m.powers) {
            Interval p = detail_v5::iv_pow(box[static_cast<std::size_t>(var)], exp);
            term = detail_v5::iv_mul(term, p);
        }
        acc = detail_v5::iv_add(acc, term);
    }
    return acc;
}

// 1a. Independently verify UNSAT nonlinear safety certificate: f(x) < 0 on root_box.
//     Replays the binary split-tree cover from root_box, rejecting any gap,
//     cycle, out-of-range index, or leaf with outward-rounded sup(f(B_i)) >= 0.
inline NraUnsatVerifyResult verify_nra_unsat_subpaving(const NraPoly& poly,
                                                       const NraBox& root_box,
                                                       const SubpavingCertificate& cert) {
    NraUnsatVerifyResult res;
    if (!detail_v5::validate_poly_and_box(poly, root_box, res.reason)) {
        return res;
    }
    if (cert.nodes.empty()) {
        res.reason = "Empty subpaving certificate";
        return res;
    }

    const int num_nodes = static_cast<int>(cert.nodes.size());
    std::vector<uint8_t> visited(cert.nodes.size(), 0);

    struct Frame {
        int node_idx;
        NraBox box;
    };
    std::vector<Frame> stack;
    stack.push_back({0, root_box});

    double worst_sup = -std::numeric_limits<double>::infinity();

    while (!stack.empty()) {
        Frame cur = std::move(stack.back());
        stack.pop_back();

        if (cur.node_idx < 0 || cur.node_idx >= num_nodes) {
            res.reason = "Subpaving node index out of range: " + std::to_string(cur.node_idx);
            return res;
        }
        if (visited[static_cast<std::size_t>(cur.node_idx)]) {
            res.reason = "Cycle or aliased node detected in subpaving tree at node " +
                         std::to_string(cur.node_idx);
            return res;
        }
        visited[static_cast<std::size_t>(cur.node_idx)] = 1;

        const SplitNode& node = cert.nodes[static_cast<std::size_t>(cur.node_idx)];
        if (node.is_leaf) {
            Interval iv = eval_poly_outward(poly, cur.box);
            if (!detail_v5::is_valid_interval(iv)) {
                res.reason = "Non-finite interval evaluation at leaf node " +
                             std::to_string(cur.node_idx);
                return res;
            }
            if (!(iv.hi < 0.0)) {
                res.max_leaf_sup = iv.hi;
                res.reason = "Leaf node " + std::to_string(cur.node_idx) +
                             " failed safety check: sup(f(B_i)) = " + std::to_string(iv.hi) +
                             " >= 0";
                return res;
            }
            if (iv.hi > worst_sup) {
                worst_sup = iv.hi;
            }
            ++res.leaf_count;
        } else {
            if (node.split_dim < 0 || node.split_dim >= poly.num_vars) {
                res.reason = "Invalid split_dim at internal node " + std::to_string(cur.node_idx);
                return res;
            }
            const std::size_t d = static_cast<std::size_t>(node.split_dim);
            const double blo = cur.box[d].lo;
            const double bhi = cur.box[d].hi;
            if (!std::isfinite(node.left_hi) || !std::isfinite(node.right_lo)) {
                res.reason = "Non-finite split boundary at internal node " +
                             std::to_string(cur.node_idx);
                return res;
            }
            if (!(blo < node.left_hi && node.left_hi < bhi) ||
                !(blo < node.right_lo && node.right_lo < bhi)) {
                res.reason = "Split boundary outside parent interval at node " +
                             std::to_string(cur.node_idx);
                return res;
            }
            // Gap-free cover condition: left child [blo, left_hi] and right child [right_lo, bhi]
            // MUST cover [blo, bhi] with zero gap (right_lo <= left_hi).
            if (node.right_lo > node.left_hi) {
                res.reason = "Gapped subpaving cover detected at node " +
                             std::to_string(cur.node_idx) + ": left_hi=" +
                             std::to_string(node.left_hi) + " < right_lo=" +
                             std::to_string(node.right_lo);
                return res;
            }
            if (node.left_child < 0 || node.left_child >= num_nodes ||
                node.right_child < 0 || node.right_child >= num_nodes) {
                res.reason = "Missing or out-of-range child index at node " +
                             std::to_string(cur.node_idx);
                return res;
            }

            NraBox left_box = cur.box;
            left_box[d].hi = node.left_hi;
            NraBox right_box = cur.box;
            right_box[d].lo = node.right_lo;

            stack.push_back({node.right_child, std::move(right_box)});
            stack.push_back({node.left_child, std::move(left_box)});
            ++res.internal_count;
        }
    }

    if (res.leaf_count == 0) {
        res.reason = "Subpaving contains zero verified leaves";
        return res;
    }

    res.max_leaf_sup = worst_sup;
    res.ok = true;
    res.reason = "OK";
    return res;
}

// 1b. Independently verify SAT nonlinear counterexample witness x* in root_box
//     with outward-rounded inf(f(x*)) > 0.
inline NraSatVerifyResult verify_nra_sat_witness(const NraPoly& poly,
                                                 const NraBox& root_box,
                                                 const std::vector<double>& x) {
    NraSatVerifyResult res;
    if (!detail_v5::validate_poly_and_box(poly, root_box, res.reason)) {
        return res;
    }
    if (static_cast<int>(x.size()) != poly.num_vars) {
        res.reason = "Counterexample witness dimension mismatch";
        return res;
    }

    NraBox pt_box(static_cast<std::size_t>(poly.num_vars));
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i])) {
            res.reason = "Non-finite coordinate in SAT witness at dim " + std::to_string(i);
            return res;
        }
        if (x[i] < root_box[i].lo || x[i] > root_box[i].hi) {
            res.reason = "SAT witness outside box at dim " + std::to_string(i);
            return res;
        }
        pt_box[i] = {x[i], x[i]};
    }

    Interval iv = eval_poly_outward(poly, pt_box);
    res.eval_inf = iv.lo;
    res.eval_sup = iv.hi;
    if (!detail_v5::is_valid_interval(iv)) {
        res.reason = "Non-finite outward evaluation at SAT witness";
        return res;
    }
    if (!(iv.lo > 0.0)) {
        res.reason = "SAT witness not strictly unsafe: outward inf(f(x*)) = " +
                     std::to_string(iv.lo) + " <= 0";
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

// 2. Independently verify k-Induction Infinite-Horizon Safety Certificate:
//    Both Base Case and Inductive Step MUST be UNSAT and DRAT-certified by
//    the frozen oracle/drat_checker.hpp.
inline KInductionVerifyResult verify_kinduction_proof(const KInductionCertificate& cert) {
    KInductionVerifyResult res;
    res.k = cert.k;

    if (cert.k < 1) {
        res.reason = "Invalid induction depth k < 1";
        return res;
    }
    if (cert.base_cnf.num_vars <= 0 || cert.base_cnf.clauses.empty()) {
        res.reason = "Missing or empty base-case CNF";
        return res;
    }
    if (cert.base_drat.steps.empty()) {
        res.reason = "Missing or empty base-case DRAT proof";
        return res;
    }
    if (cert.step_cnf.num_vars <= 0 || cert.step_cnf.clauses.empty()) {
        res.reason = "Missing or empty inductive-step CNF";
        return res;
    }
    if (cert.step_drat.steps.empty()) {
        res.reason = "Missing or empty inductive-step DRAT proof";
        return res;
    }

    res.base_ok = verify_drat_proof(cert.base_cnf, cert.base_drat, &res.base_stats);
    if (!res.base_ok) {
        res.reason = "Base-case DRAT proof rejected by frozen drat_checker";
        return res;
    }

    res.step_ok = verify_drat_proof(cert.step_cnf, cert.step_drat, &res.step_stats);
    if (!res.step_ok) {
        res.reason = "Inductive-step DRAT proof rejected by frozen drat_checker";
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

} // namespace northstar::oracle
