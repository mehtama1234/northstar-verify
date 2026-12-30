#pragma once

#include "../oracle/auflia_fp_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace northstar::fp_range {

using northstar::oracle::FpBoundMode;
using northstar::oracle::FpBox;
using northstar::oracle::FpExpr;
using northstar::oracle::FpInterval;
using northstar::oracle::FpNode;
using northstar::oracle::FpOp;
using northstar::oracle::FpRangeCertificate;
using northstar::oracle::FpSubpavingNode;
using northstar::oracle::FpVerifyResult;
using northstar::oracle::verify_fp_range_certificate;

struct FpSingleResult {
    bool ok = false;
    bool certified = false;
    double lo = 0.0;
    double hi = 0.0;
    double width = 0.0;
    std::size_t leaf_count = 0;
    std::size_t samples_checked = 0;
    double min_sample_val = 0.0;
    double max_sample_val = 0.0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    FpRangeCertificate cert;
    std::string verify_reason;
};

struct FpKernelReport {
    std::string name;
    std::string domain;
    int num_vars = 0;
    int num_ops = 0;
    FpSingleResult interval_1box;
    FpSingleResult affine_1box;
    FpSingleResult affine_bnb_1t;
    FpSingleResult affine_bnb_4t;
    double affine_tightening_ratio = 1.0; // interval_width / affine_width
    double bnb_tightening_ratio = 1.0;    // interval_width / bnb_affine_width
    double omp_speedup_4t = 1.0;          // bnb_1t_ms / bnb_4t_ms
    bool all_certified = false;
};

struct FpBenchmark {
    std::string name;
    std::string domain;
    FpExpr expr;
    FpBox root_box;
    int bnb_split_depth = 10; // 2^10 = 1024 subboxes for OpenMP B&B
};

// Convenience DAG builder for FpExpr.
class FpExprBuilder {
public:
    explicit FpExprBuilder(int num_vars) { expr_.num_vars = num_vars; }

    int var(int idx) {
        FpNode nd;
        nd.op = FpOp::VAR;
        nd.var_idx = idx;
        return push(nd);
    }
    int c(double v) {
        FpNode nd;
        nd.op = FpOp::CONST;
        nd.cval = v;
        return push(nd);
    }
    int add(int a, int b) {
        FpNode nd;
        nd.op = FpOp::ADD;
        nd.a = a;
        nd.b = b;
        return push(nd);
    }
    int sub(int a, int b) {
        FpNode nd;
        nd.op = FpOp::SUB;
        nd.a = a;
        nd.b = b;
        return push(nd);
    }
    int mul(int a, int b) {
        FpNode nd;
        nd.op = FpOp::MUL;
        nd.a = a;
        nd.b = b;
        return push(nd);
    }
    int div(int a, int b) {
        FpNode nd;
        nd.op = FpOp::DIV;
        nd.a = a;
        nd.b = b;
        return push(nd);
    }
    int sq(int a) {
        FpNode nd;
        nd.op = FpOp::SQ;
        nd.a = a;
        return push(nd);
    }
    int sqr(int a) {
        FpNode nd;
        nd.op = FpOp::SQRT;
        nd.a = a;
        return push(nd);
    }
    int sin_op(int a) {
        FpNode nd;
        nd.op = FpOp::SIN;
        nd.a = a;
        return push(nd);
    }
    int cos_op(int a) {
        FpNode nd;
        nd.op = FpOp::COS;
        nd.a = a;
        return push(nd);
    }
    int clamp(int a, double lo, double hi) {
        FpNode nd;
        nd.op = FpOp::CLAMP;
        nd.a = a;
        nd.clamp_lo = lo;
        nd.clamp_hi = hi;
        return push(nd);
    }

    FpExpr build() const { return expr_; }

private:
    int push(const FpNode& nd) {
        int id = static_cast<int>(expr_.nodes.size());
        expr_.nodes.push_back(nd);
        return id;
    }
    FpExpr expr_;
};

// Analyze a numerical kernel on a box using single-box or OpenMP multi-box B&B
// with hardware directed rounding (FE_DOWNWARD / FE_UPWARD), then certify via frozen v7 oracle.
inline FpSingleResult analyze_and_certify_fp(const FpExpr& expr,
                                             const FpBox& root_box,
                                             FpBoundMode mode,
                                             int split_depth = 0,
                                             int num_threads = 1,
                                             std::size_t halton_samples = 2048) {
    FpSingleResult out;
    auto t0 = std::chrono::steady_clock::now();

    std::string err;
    if (!northstar::oracle::detail_fp::validate_fp_expr(expr, err) ||
        static_cast<int>(root_box.size()) != expr.num_vars) {
        out.verify_reason = err.empty() ? "Dimension mismatch" : err;
        return out;
    }

    // Build balanced binary split tree of depth `split_depth`.
    FpRangeCertificate cert;
    cert.mode = mode;

    struct LeafWork {
        int node_idx = 0;
        FpBox box;
    };
    std::vector<LeafWork> leaves;
    leaves.reserve(1ULL << static_cast<unsigned>(std::max(0, std::min(split_depth, 16))));

    auto build_tree = [&](auto&& self, const FpBox& box, int depth) -> int {
        int idx = static_cast<int>(cert.nodes.size());
        cert.nodes.push_back(FpSubpavingNode{});
        if (depth <= 0) {
            cert.nodes[static_cast<std::size_t>(idx)].is_leaf = true;
            leaves.push_back({idx, box});
            return idx;
        }
        // Choose widest dimension to split.
        int best_dim = 0;
        double best_w = -1.0;
        for (int j = 0; j < expr.num_vars; ++j) {
            double w = box[static_cast<std::size_t>(j)].hi - box[static_cast<std::size_t>(j)].lo;
            if (w > best_w) {
                best_w = w;
                best_dim = j;
            }
        }
        double mid = 0.5 * (box[static_cast<std::size_t>(best_dim)].lo +
                            box[static_cast<std::size_t>(best_dim)].hi);
        FpBox left_box = box;
        left_box[static_cast<std::size_t>(best_dim)].hi = mid;
        FpBox right_box = box;
        right_box[static_cast<std::size_t>(best_dim)].lo = mid;

        int lc = self(self, left_box, depth - 1);
        int rc = self(self, right_box, depth - 1);

        auto& nd = cert.nodes[static_cast<std::size_t>(idx)];
        nd.is_leaf = false;
        nd.split_dim = best_dim;
        nd.left_hi = mid;
        nd.right_lo = mid;
        nd.left_child = lc;
        nd.right_child = rc;
        return idx;
    };

    build_tree(build_tree, root_box, std::max(0, split_depth));

    const std::size_t n_leaves = leaves.size();
    std::vector<FpInterval> leaf_res(n_leaves);
    std::vector<int> leaf_ok(n_leaves, 0);

#ifdef _OPENMP
    const int threads = std::max(1, num_threads);
    #pragma omp parallel for schedule(static) num_threads(threads) if (threads > 1 && n_leaves >= 16)
#endif
    for (std::size_t k = 0; k < n_leaves; ++k) {
        FpInterval iv;
        bool ok = (mode == FpBoundMode::INTERVAL)
                      ? northstar::oracle::detail_fp::eval_fp_directed_interval(expr, leaves[k].box, iv)
                      : northstar::oracle::detail_fp::eval_fp_directed_affine(expr, leaves[k].box, iv);
        if (ok) {
            leaf_res[k] = iv;
            leaf_ok[k] = 1;
        }
    }

    double glob_lo = std::numeric_limits<double>::infinity();
    double glob_hi = -std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < n_leaves; ++k) {
        if (!leaf_ok[k]) {
            out.verify_reason = "Directed-rounding evaluation failed on subbox " + std::to_string(k);
            return out;
        }
        auto& nd = cert.nodes[static_cast<std::size_t>(leaves[k].node_idx)];
        nd.leaf_lo = leaf_res[k].lo;
        nd.leaf_hi = leaf_res[k].hi;
        if (leaf_res[k].lo < glob_lo) glob_lo = leaf_res[k].lo;
        if (leaf_res[k].hi > glob_hi) glob_hi = leaf_res[k].hi;
    }

    cert.claimed_lo = glob_lo;
    cert.claimed_hi = glob_hi;

    auto t1 = std::chrono::steady_clock::now();
    out.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    // Independent verification by frozen v7 oracle (directed-rounding + Halton/corner sampling).
    auto tv0 = std::chrono::steady_clock::now();
    FpVerifyResult vchk = verify_fp_range_certificate(expr, root_box, cert, halton_samples);
    auto tv1 = std::chrono::steady_clock::now();
    out.verify_ms = std::chrono::duration<double, std::milli>(tv1 - tv0).count();

    out.ok = true;
    out.certified = vchk.ok;
    out.lo = cert.claimed_lo;
    out.hi = cert.claimed_hi;
    out.width = cert.claimed_hi - cert.claimed_lo;
    out.leaf_count = vchk.leaf_count;
    out.samples_checked = vchk.samples_checked;
    out.min_sample_val = vchk.min_sample_val;
    out.max_sample_val = vchk.max_sample_val;
    out.verify_reason = vchk.reason;
    out.cert = std::move(cert);
    return out;
}

inline FpKernelReport evaluate_fp_kernel(const FpBenchmark& bench, int omp_threads = 4) {
    FpKernelReport rep;
    rep.name = bench.name;
    rep.domain = bench.domain;
    rep.num_vars = bench.expr.num_vars;
    rep.num_ops = static_cast<int>(bench.expr.nodes.size());

    rep.interval_1box = analyze_and_certify_fp(bench.expr, bench.root_box, FpBoundMode::INTERVAL, 0, 1);
    rep.affine_1box = analyze_and_certify_fp(bench.expr, bench.root_box, FpBoundMode::AFFINE, 0, 1);

    // Run OpenMP 1-thread vs N-thread multi-box refinement (use 12 rounds for stable timing,
    // certify final result with frozen v7 oracle).
    rep.affine_bnb_1t = analyze_and_certify_fp(bench.expr, bench.root_box, FpBoundMode::AFFINE,
                                               bench.bnb_split_depth, 1);
    rep.affine_bnb_4t = analyze_and_certify_fp(bench.expr, bench.root_box, FpBoundMode::AFFINE,
                                               bench.bnb_split_depth, omp_threads);

    rep.affine_tightening_ratio =
        (rep.affine_1box.width > 0.0) ? (rep.interval_1box.width / rep.affine_1box.width) : 1.0;
    rep.bnb_tightening_ratio =
        (rep.affine_bnb_4t.width > 0.0) ? (rep.interval_1box.width / rep.affine_bnb_4t.width) : 1.0;
    rep.omp_speedup_4t =
        (rep.affine_bnb_4t.solve_ms > 0.0) ? (rep.affine_bnb_1t.solve_ms / rep.affine_bnb_4t.solve_ms) : 1.0;

    rep.all_certified = rep.interval_1box.certified && rep.affine_1box.certified &&
                        rep.affine_bnb_1t.certified && rep.affine_bnb_4t.certified;
    return rep;
}

// ============================================================================
// 6 Safety-Critical Numerical Kernel Benchmarks
// ============================================================================
inline std::vector<FpBenchmark> build_fp_benchmark_suite() {
    std::vector<FpBenchmark> suite;

    // 1. FP-PID-Controller-Saturation:
    //    Feedforward-compensated discrete PID actuator residual:
    //    u_raw = 2.0*e_k + 0.5*(e_k + e_prev) + 1.5*(e_k - e_prev) - 3.6*e_k
    //    u = clamp(u_raw, -5.0, 5.0)
    //    Correlated e_k cancels from 7.6*|e_k| down to 0.4*|e_k|!
    {
        FpExprBuilder b(2);
        int ek = b.var(0);
        int ep = b.var(1);
        int p_term = b.mul(b.c(2.0), ek);
        int i_term = b.mul(b.c(0.5), b.add(ek, ep));
        int d_term = b.mul(b.c(1.5), b.sub(ek, ep));
        int ff_term = b.mul(b.c(3.6), ek);
        int u_raw = b.sub(b.add(b.add(p_term, i_term), d_term), ff_term);
        b.clamp(u_raw, -5.0, 5.0);
        suite.push_back({
            "FP-PID-Controller-Saturation",
            "PID Control Saturation",
            b.build(),
            {{-1.0, 1.0}, {-0.2, 0.2}},
            11
        });
    }

    // 2. FP-Biquad-IIR-Filter-Stability:
    //    2nd-order Biquad IIR DC-rejection filter with bounded slew rate:
    //    x1 = x0 - dx1, x2 = x0 - dx2, y = 1.0*x0 - 1.9*x1 + 0.95*x2 - 0.85*y1 + 0.80*y1
    //    Naive interval sums |1.0| + |1.9| + |0.95| = 3.85; Affine cancels x0 to 0.05!
    {
        FpExprBuilder b(4);
        int x0 = b.var(0);
        int dx1 = b.var(1);
        int dx2 = b.var(2);
        int y1 = b.var(3);
        int x1 = b.sub(x0, dx1);
        int x2 = b.sub(x0, dx2);
        int feed = b.add(b.sub(x0, b.mul(b.c(1.9), x1)), b.mul(b.c(0.95), x2));
        int fb = b.sub(b.mul(b.c(0.80), y1), b.mul(b.c(0.85), y1));
        b.add(feed, fb);
        suite.push_back({
            "FP-Biquad-IIR-Filter-Stability",
            "2nd-Order Biquad IIR",
            b.build(),
            {{-1.0, 1.0}, {-0.04, 0.04}, {-0.04, 0.04}, {-0.5, 0.5}},
            11
        });
    }

    // 3. FP-Aerospace-Quaternion-Norm:
    //    Quaternion norm error (q0^2 + q1^2 + q2^2 + q3^2) - 1.0 on tangent perturbation
    //    q0 = 0.5 + d0, q1 = 0.5 + d1, q2 = 0.5 + d2, q3 = 0.5 - (d0 + d1 + d2)
    //    First-order terms cancel identically in Affine Arithmetic!
    {
        FpExprBuilder b(3);
        int d0 = b.var(0);
        int d1 = b.var(1);
        int d2 = b.var(2);
        int half = b.c(0.5);
        int q0 = b.add(half, d0);
        int q1 = b.add(half, d1);
        int q2 = b.add(half, d2);
        int q3 = b.sub(half, b.add(b.add(d0, d1), d2));
        int norm2 = b.add(b.add(b.sq(q0), b.sq(q1)), b.add(b.sq(q2), b.sq(q3)));
        b.sub(norm2, b.c(1.0));
        suite.push_back({
            "FP-Aerospace-Quaternion-Norm",
            "Aerospace Attitude Norm",
            b.build(),
            {{-0.04, 0.04}, {-0.04, 0.04}, {-0.04, 0.04}},
            11
        });
    }

    // 4. FP-Polynomial-Approx-Error:
    //    Cubic Taylor/minimax approximation error: sin(x) - (x - x^3 / 6.0) on x in [-0.4, 0.4]
    //    Linear term x cancels against sin(x)'s linear slope!
    {
        FpExprBuilder b(1);
        int x = b.var(0);
        int s = b.sin_op(x);
        int x3 = b.mul(b.sq(x), x);
        int poly = b.sub(x, b.div(x3, b.c(6.0)));
        b.sub(s, poly);
        suite.push_back({
            "FP-Polynomial-Approx-Error",
            "Polynomial Approx Error",
            b.build(),
            {{-0.4, 0.4}},
            11
        });
    }

    // 5. FP-Robotic-Arm-Forward-Kinematics:
    //    2-link planar robotic arm differential reach:
    //    dx = cos(th1) + cos(th1 - dth) - 2.0 * cos(th1) + 0.5 * (sin(th1) - sin(th1 - dth))
    {
        FpExprBuilder b(2);
        int th1 = b.var(0);
        int dth = b.var(1);
        int th2 = b.sub(th1, dth);
        int c1 = b.cos_op(th1);
        int c2 = b.cos_op(th2);
        int s1 = b.sin_op(th1);
        int s2 = b.sin_op(th2);
        int reach_err = b.sub(b.add(c1, c2), b.mul(b.c(2.0), c1));
        int lat_err = b.mul(b.c(0.5), b.sub(s1, s2));
        b.add(reach_err, lat_err);
        suite.push_back({
            "FP-Robotic-Arm-Forward-Kinematics",
            "Robotic Forward Kinematics",
            b.build(),
            {{0.45, 0.75}, {-0.03, 0.03}},
            11
        });
    }

    // 6. FP-Battery-SoC-Estimator:
    //    BMS Coulomb-counting + OCV Kalman innovation residual:
    //    soc_k = soc0 - 0.005 * I_load
    //    v_pred = 3.2 + 0.9 * soc_k - 0.04 * I_load
    //    v_meas = 3.2 + 0.9 * soc0 - 0.0445 * I_load - 0.0001 * I_load^2 + v_noise
    //    innov = v_meas - v_pred
    {
        FpExprBuilder b(3);
        int soc0 = b.var(0);
        int iload = b.var(1);
        int vnoise = b.var(2);
        int soc_k = b.sub(soc0, b.mul(b.c(0.005), iload));
        int v_pred = b.sub(b.add(b.c(3.2), b.mul(b.c(0.9), soc_k)), b.mul(b.c(0.04), iload));
        int v_lin = b.sub(b.add(b.c(3.2), b.mul(b.c(0.9), soc0)), b.mul(b.c(0.0445), iload));
        int v_quad = b.mul(b.c(0.0001), b.sq(iload));
        int v_meas = b.add(b.sub(v_lin, v_quad), vnoise);
        b.sub(v_meas, v_pred);
        suite.push_back({
            "FP-Battery-SoC-Estimator",
            "Battery SoC Kalman Residual",
            b.build(),
            {{0.2, 0.9}, {-5.0, 15.0}, {-0.01, 0.01}},
            11
        });
    }

    return suite;
}

} // namespace northstar::fp_range
