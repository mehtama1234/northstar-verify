#pragma once

#include "../oracle/nra_kinduction_oracle.hpp"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace northstar::nra {

using oracle::Interval;
using oracle::Monomial;
using oracle::NraBox;
using oracle::NraPoly;
using oracle::NraSatVerifyResult;
using oracle::NraUnsatVerifyResult;
using oracle::SplitNode;
using oracle::SubpavingCertificate;
using oracle::eval_poly_outward;
using oracle::verify_nra_sat_witness;
using oracle::verify_nra_unsat_subpaving;

enum class NraStatus {
    UNSAT,   // f(x) < 0 everywhere on root_box (certified gap-free subpaving)
    SAT,     // exists x* in root_box with f(x*) > 0 (certified outward witness)
    UNKNOWN
};

inline const char* nra_status_str(NraStatus s) {
    switch (s) {
        case NraStatus::UNSAT: return "UNSAT";
        case NraStatus::SAT: return "SAT";
        case NraStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct NraBenchmark {
    std::string name;
    std::string domain;
    NraPoly poly;
    NraBox box;
    NraStatus expected_status = NraStatus::UNSAT;
};

struct NraSolveResult {
    std::string name;
    std::string domain;
    NraStatus status = NraStatus::UNKNOWN;
    bool certified = false;
    std::size_t leaf_count = 0;
    std::size_t tree_nodes = 0;
    double max_leaf_sup = 0.0;
    std::vector<double> witness;
    double witness_inf = 0.0;
    double witness_sup = 0.0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    SubpavingCertificate cert;
    std::string reason;
};

// Certified QF_NRA Interval Branch-and-Bound Nonlinear Safety Prover.
// Uses outward-rounded interval arithmetic to either:
//   - Construct a gap-free binary split-tree subpaving proving f(x) < 0 on root_box, OR
//   - Synthesize a concrete counterexample x* in root_box with outward inf(f(x*)) > 0.
// Every output is independently verified by the frozen oracle/nra_kinduction_oracle.hpp.
inline NraSolveResult solve_and_certify_nra(const std::string& name,
                                            const std::string& domain,
                                            const NraPoly& poly,
                                            const NraBox& root_box,
                                            std::size_t max_nodes = 250000) {
    NraSolveResult out;
    out.name = name;
    out.domain = domain;

    auto t0 = std::chrono::steady_clock::now();

    if (poly.num_vars <= 0 || static_cast<int>(root_box.size()) != poly.num_vars) {
        out.status = NraStatus::UNKNOWN;
        out.reason = "Invalid polynomial or box dimensions";
        return out;
    }

    auto try_point_witness = [&](const std::vector<double>& pt) -> bool {
        NraBox pbox(pt.size());
        for (std::size_t i = 0; i < pt.size(); ++i) {
            pbox[i] = {pt[i], pt[i]};
        }
        Interval iv = eval_poly_outward(poly, pbox);
        if (std::isfinite(iv.lo) && iv.lo > 0.0) {
            out.status = NraStatus::SAT;
            out.witness = pt;
            return true;
        }
        return false;
    };

    SubpavingCertificate cert;
    cert.nodes.reserve(1024);
    cert.nodes.push_back(SplitNode{true, -1, 0.0, 0.0, -1, -1});

    struct QueueItem {
        double sup;
        int node_idx;
        NraBox box;
        bool operator<(const QueueItem& other) const {
            return sup < other.sup; // max-heap by sup(f(B))
        }
    };

    Interval root_iv = eval_poly_outward(poly, root_box);
    if (!std::isfinite(root_iv.lo) || !std::isfinite(root_iv.hi)) {
        out.status = NraStatus::UNKNOWN;
        out.reason = "Non-finite root evaluation";
        return out;
    }

    std::priority_queue<QueueItem> pq;
    pq.push({root_iv.hi, 0, root_box});

    bool found_sat = false;
    bool hit_limit = false;

    while (!pq.empty()) {
        QueueItem cur = pq.top();
        pq.pop();

        if (cur.sup < 0.0) {
            // Already certified as a safe leaf.
            continue;
        }

        // Probe midpoint for a concrete SAT counterexample.
        std::vector<double> mid_pt(static_cast<std::size_t>(poly.num_vars));
        for (int d = 0; d < poly.num_vars; ++d) {
            const auto du = static_cast<std::size_t>(d);
            mid_pt[du] = cur.box[du].lo + 0.5 * (cur.box[du].hi - cur.box[du].lo);
        }
        if (try_point_witness(mid_pt)) {
            found_sat = true;
            break;
        }

        // Also probe lower corner if needed.
        std::vector<double> lo_pt(static_cast<std::size_t>(poly.num_vars));
        for (int d = 0; d < poly.num_vars; ++d) {
            lo_pt[static_cast<std::size_t>(d)] = cur.box[static_cast<std::size_t>(d)].lo;
        }
        if (try_point_witness(lo_pt)) {
            found_sat = true;
            break;
        }

        if (cert.nodes.size() + 2 > max_nodes) {
            hit_limit = true;
            break;
        }

        // Choose widest dimension to bisect.
        int best_dim = -1;
        double best_width = -1.0;
        for (int d = 0; d < poly.num_vars; ++d) {
            const auto du = static_cast<std::size_t>(d);
            double w = cur.box[du].hi - cur.box[du].lo;
            double m = cur.box[du].lo + 0.5 * w;
            if (w > best_width && cur.box[du].lo < m && m < cur.box[du].hi) {
                best_width = w;
                best_dim = d;
            }
        }
        if (best_dim < 0) {
            hit_limit = true;
            break;
        }

        const auto du = static_cast<std::size_t>(best_dim);
        double mid = cur.box[du].lo + 0.5 * (cur.box[du].hi - cur.box[du].lo);

        int left_idx = static_cast<int>(cert.nodes.size());
        cert.nodes.push_back(SplitNode{true, -1, 0.0, 0.0, -1, -1});
        int right_idx = static_cast<int>(cert.nodes.size());
        cert.nodes.push_back(SplitNode{true, -1, 0.0, 0.0, -1, -1});

        SplitNode& parent = cert.nodes[static_cast<std::size_t>(cur.node_idx)];
        parent.is_leaf = false;
        parent.split_dim = best_dim;
        parent.left_hi = mid;
        parent.right_lo = mid;
        parent.left_child = left_idx;
        parent.right_child = right_idx;

        NraBox left_box = cur.box;
        left_box[du].hi = mid;
        Interval left_iv = eval_poly_outward(poly, left_box);

        NraBox right_box = cur.box;
        right_box[du].lo = mid;
        Interval right_iv = eval_poly_outward(poly, right_box);

        if (left_iv.hi >= 0.0) {
            pq.push({left_iv.hi, left_idx, std::move(left_box)});
        }
        if (right_iv.hi >= 0.0) {
            pq.push({right_iv.hi, right_idx, std::move(right_box)});
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    out.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    auto tv0 = std::chrono::steady_clock::now();
    if (found_sat) {
        NraSatVerifyResult vr = verify_nra_sat_witness(poly, root_box, out.witness);
        out.certified = vr.ok;
        out.witness_inf = vr.eval_inf;
        out.witness_sup = vr.eval_sup;
        out.reason = vr.reason;
    } else if (!hit_limit) {
        out.status = NraStatus::UNSAT;
        NraUnsatVerifyResult vr = verify_nra_unsat_subpaving(poly, root_box, cert);
        out.certified = vr.ok;
        out.leaf_count = vr.leaf_count;
        out.tree_nodes = cert.nodes.size();
        out.max_leaf_sup = vr.max_leaf_sup;
        out.reason = vr.reason;
        out.cert = std::move(cert);
    } else {
        out.status = NraStatus::UNKNOWN;
        out.certified = false;
        out.reason = "Reached node budget before closing subpaving";
    }
    auto tv1 = std::chrono::steady_clock::now();
    out.verify_ms = std::chrono::duration<double, std::milli>(tv1 - tv0).count();

    return out;
}

// 6 Nonlinear Control & Physics Obligations (4 UNSAT certified subpavings + 2 SAT counterexamples).
inline std::vector<NraBenchmark> build_nra_control_suite() {
    std::vector<NraBenchmark> suite;

    // 1. UNSAT: Damped Pendulum Lyapunov Stability V_dot(x, y) < 0
    //    Dynamics: x' = y, y' = -x + x^3/6 - 1.5*y; V = 0.5*x^2 - x^4/24 + 0.5*y^2 + 0.5*x*y
    //    V_dot(x, y) = -0.5*x^2 + (1/12)*x^4 - y^2 - 0.75*x*y < 0 on [0.4, 1.2] x [-0.5, 0.5]
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {
            {-0.5, {{0, 2}}},
            {1.0 / 12.0, {{0, 4}}},
            {-1.0, {{1, 2}}},
            {-0.75, {{0, 1}, {1, 1}}}
        };
        NraBox b = {{0.4, 1.2}, {-0.5, 0.5}};
        suite.push_back({"NRA-Pendulum-Lyapunov-Safe", "Nonlinear-Lyapunov", p, b, NraStatus::UNSAT});
    }

    // 2. UNSAT: Quadrotor 3D Attitude Barrier f(phi, theta, p) < 0
    //    f(phi, theta, p) = phi^2 + theta^2 - 0.8*phi*theta + 0.2*p^2 - 0.50 < 0
    //    on flight envelope [0.1, 0.6] x [0.1, 0.6] x [-0.4, 0.4]
    {
        NraPoly p;
        p.num_vars = 3;
        p.terms = {
            {1.0, {{0, 2}}},
            {1.0, {{1, 2}}},
            {-0.8, {{0, 1}, {1, 1}}},
            {0.2, {{2, 2}}},
            {-0.50, {}}
        };
        NraBox b = {{0.1, 0.6}, {0.1, 0.6}, {-0.4, 0.4}};
        suite.push_back({"NRA-Quadrotor-Attitude-Barrier-Safe", "Quadrotor-CBF", p, b, NraStatus::UNSAT});
    }

    // 3. UNSAT: Nonlinear Collision-Avoidance Ring x^2 + y^2 > R^2 (R = 2.0)
    //    f(x, y) = 4.0 - x^2 - y^2 < 0 on safe corridor [1.5, 3.0] x [1.5, 3.0]
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {
            {4.0, {}},
            {-1.0, {{0, 2}}},
            {-1.0, {{1, 2}}}
        };
        NraBox b = {{1.5, 3.0}, {1.5, 3.0}};
        suite.push_back({"NRA-Collision-Avoidance-Ring-Safe", "Collision-Ring", p, b, NraStatus::UNSAT});
    }

    // 4. UNSAT: Rosenbrock Lower-Bound R(x, y) = (1-x)^2 + 100*(y - x^2)^2 > 0.20
    //    f(x, y) = 0.20 - ((1-x)^2 + 100*(y - x^2)^2)
    //            = -0.80 + 2*x - x^2 - 100*y^2 + 200*x^2*y - 100*x^4 < 0
    //    on [-1.0, 0.5] x [-0.5, 1.5]
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {
            {-0.80, {}},
            {2.0, {{0, 1}}},
            {-1.0, {{0, 2}}},
            {-100.0, {{1, 2}}},
            {200.0, {{0, 2}, {1, 1}}},
            {-100.0, {{0, 4}}}
        };
        NraBox b = {{-1.0, 0.5}, {-0.5, 1.5}};
        suite.push_back({"NRA-Rosenbrock-LowerBound-Safe", "Global-Opt-Bound", p, b, NraStatus::UNSAT});
    }

    // 5. SAT: Damped Pendulum Outside Region of Attraction (V_dot > 0 counterexample)
    //    Same V_dot on unsafe box [0.4, 3.0] x [-0.5, 0.5]
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {
            {-0.5, {{0, 2}}},
            {1.0 / 12.0, {{0, 4}}},
            {-1.0, {{1, 2}}},
            {-0.75, {{0, 1}, {1, 1}}}
        };
        NraBox b = {{0.4, 3.0}, {-0.5, 0.5}};
        suite.push_back({"NRA-Pendulum-Unsafe-ROA-CE", "Nonlinear-Lyapunov", p, b, NraStatus::SAT});
    }

    // 6. SAT: Collision-Avoidance Ring Breach (x^2 + y^2 < R^2 counterexample)
    //    f(x, y) = 4.0 - x^2 - y^2 > 0 on unsafe box [0.5, 3.0] x [0.5, 3.0]
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {
            {4.0, {}},
            {-1.0, {{0, 2}}},
            {-1.0, {{1, 2}}}
        };
        NraBox b = {{0.5, 3.0}, {0.5, 3.0}};
        suite.push_back({"NRA-Collision-Ring-Breach-CE", "Collision-Ring", p, b, NraStatus::SAT});
    }

    return suite;
}

} // namespace northstar::nra
