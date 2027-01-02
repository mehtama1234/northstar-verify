#pragma once

#include "../oracle/nn_timed_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace northstar::nn_verify {

using namespace northstar::oracle;

enum class NnStatus : int {
    SAFE = 0,
    UNSAFE = 1,
    UNKNOWN = -1
};

inline const char* nn_status_str(NnStatus s) {
    switch (s) {
        case NnStatus::SAFE: return "SAFE";
        case NnStatus::UNSAFE: return "UNSAFE";
        default: return "UNKNOWN";
    }
}

struct NnBenchmark {
    std::string name;
    std::string domain;
    ReluMlp net;
    NnSafetySpec spec;
    NnStatus expected_status = NnStatus::SAFE;
};

struct NnVerifyResult {
    std::string name;
    std::string domain;
    NnStatus status = NnStatus::UNKNOWN;
    bool certified = false;
    double solve_ms = 0.0;
    double ibp_lo = 0.0;
    double ibp_hi = 0.0;
    double ibp_width = 0.0;
    double crown_lo = 0.0;
    double crown_hi = 0.0;
    double crown_width = 0.0;
    double bnb_lo = 0.0;
    double bnb_hi = 0.0;
    double bnb_width = 0.0;
    double crown_tightening_ratio = 1.0;
    double bnb_tightening_ratio = 1.0;
    uint64_t bnb_leaves = 0;
    uint64_t bnb_nodes = 0;
    uint64_t samples_checked = 0;
    double worst_sample_margin = 0.0;
    NnSafeCert safe_cert;
    NnCounterexampleCert counterexample;
    std::string oracle_reason;
};

namespace detail {

// Outward-rounded Naive Interval Bound Propagation (IBP) on margin c^T f(x) - threshold.
inline std::pair<double, double> compute_ibp_margin_bounds(const ReluMlp& net,
                                                           const NnSafetySpec& spec,
                                                           const std::vector<double>& box_lo,
                                                           const std::vector<double>& box_hi) {
    std::vector<double> cur_lo = box_lo;
    std::vector<double> cur_hi = box_hi;
    for (const auto& L : net.layers) {
        std::vector<double> nxt_lo(static_cast<std::size_t>(L.out_dim), 0.0);
        std::vector<double> nxt_hi(static_cast<std::size_t>(L.out_dim), 0.0);
        for (int i = 0; i < L.out_dim; ++i) {
            double lo = L.b[static_cast<std::size_t>(i)];
            double hi = L.b[static_cast<std::size_t>(i)];
            const std::size_t row = static_cast<std::size_t>(i) * static_cast<std::size_t>(L.in_dim);
            for (int j = 0; j < L.in_dim; ++j) {
                const double w = L.W[row + static_cast<std::size_t>(j)];
                if (w >= 0.0) {
                    lo = nn_add_down(lo, nn_mul_down(w, cur_lo[static_cast<std::size_t>(j)]));
                    hi = nn_add_up(hi, nn_mul_up(w, cur_hi[static_cast<std::size_t>(j)]));
                } else {
                    lo = nn_add_down(lo, nn_mul_down(w, cur_hi[static_cast<std::size_t>(j)]));
                    hi = nn_add_up(hi, nn_mul_up(w, cur_lo[static_cast<std::size_t>(j)]));
                }
            }
            if (L.has_relu) {
                lo = std::max(0.0, lo);
                hi = std::max(0.0, hi);
            }
            nxt_lo[static_cast<std::size_t>(i)] = lo;
            nxt_hi[static_cast<std::size_t>(i)] = hi;
        }
        cur_lo = std::move(nxt_lo);
        cur_hi = std::move(nxt_hi);
    }
    double m_lo = -spec.threshold;
    double m_hi = -spec.threshold;
    for (int i = 0; i < net.output_dim; ++i) {
        const double ci = spec.c[static_cast<std::size_t>(i)];
        if (ci >= 0.0) {
            m_lo = nn_add_down(m_lo, nn_mul_down(ci, cur_lo[static_cast<std::size_t>(i)]));
            m_hi = nn_add_up(m_hi, nn_mul_up(ci, cur_hi[static_cast<std::size_t>(i)]));
        } else {
            m_lo = nn_add_down(m_lo, nn_mul_down(ci, cur_hi[static_cast<std::size_t>(i)]));
            m_hi = nn_add_up(m_hi, nn_mul_up(ci, cur_lo[static_cast<std::size_t>(i)]));
        }
    }
    return {m_lo, m_hi};
}

// Compute outward-rounded CROWN relaxation + [lb, ub] + input sensitivity vector on a box.
struct CrownLeafEval {
    NnLeafCert leaf_cert;
    double lb = 0.0;
    double ub = 0.0;
    std::vector<double> input_sensitivity;
};

inline CrownLeafEval eval_crown_on_box(const ReluMlp& net,
                                       const NnSafetySpec& spec,
                                       const std::vector<double>& box_lo,
                                       const std::vector<double>& box_hi) {
    CrownLeafEval out;
    out.leaf_cert.box_lo = box_lo;
    out.leaf_cert.box_hi = box_hi;

    const std::size_t num_hidden = net.layers.size() - 1;
    out.leaf_cert.layer_relax.reserve(num_hidden);

    for (std::size_t li = 0; li < num_hidden; ++li) {
        const auto& L = net.layers[li];
        const std::size_t m = static_cast<std::size_t>(L.out_dim);
        CrownLayerRelaxCert rel;
        rel.pre_lo.assign(m, 0.0);
        rel.pre_hi.assign(m, 0.0);
        rel.lower_slope.assign(m, 0.0);
        rel.lower_intercept.assign(m, 0.0);
        rel.upper_slope.assign(m, 0.0);
        rel.upper_intercept.assign(m, 0.0);

        for (int i = 0; i < L.out_dim; ++i) {
            std::vector<double> e_i(m, 0.0);
            e_i[static_cast<std::size_t>(i)] = 1.0;
            auto [l, u] = oracle::detail::independent_crown_backprop(
                net, static_cast<int>(li), e_i, 0.0, out.leaf_cert.layer_relax, box_lo, box_hi);
            rel.pre_lo[static_cast<std::size_t>(i)] = l;
            rel.pre_hi[static_cast<std::size_t>(i)] = u;

            if (u <= 0.0) {
                rel.lower_slope[static_cast<std::size_t>(i)] = 0.0;
                rel.lower_intercept[static_cast<std::size_t>(i)] = 0.0;
                rel.upper_slope[static_cast<std::size_t>(i)] = 0.0;
                rel.upper_intercept[static_cast<std::size_t>(i)] = 0.0;
            } else if (l >= 0.0) {
                rel.lower_slope[static_cast<std::size_t>(i)] = 1.0;
                rel.lower_intercept[static_cast<std::size_t>(i)] = 0.0;
                rel.upper_slope[static_cast<std::size_t>(i)] = 1.0;
                rel.upper_intercept[static_cast<std::size_t>(i)] = 0.0;
            } else {
                // Unstable ReLU: l < 0 < u.
                // Adaptive area-minimizing lower slope alpha in {0, 1}.
                rel.lower_slope[static_cast<std::size_t>(i)] = (u > -l) ? 1.0 : 0.0;
                rel.lower_intercept[static_cast<std::size_t>(i)] = 0.0;

                // Outward-rounded upper secant: lambda * z + mu >= ReLU(z) for z in [l, u].
                const double denom = u - l;
                const double lambda = std::clamp(u / denom, 0.0, 1.0);
                const double mu_l = nn_mul_up(-lambda, l);
                const double mu_u = nn_sub_up(u, nn_mul_down(lambda, u));
                const double mu = std::max(0.0, std::max(mu_l, mu_u));
                rel.upper_slope[static_cast<std::size_t>(i)] = lambda;
                rel.upper_intercept[static_cast<std::size_t>(i)] = mu;
            }
        }
        out.leaf_cert.layer_relax.push_back(std::move(rel));
    }

    auto [lb, ub] = oracle::detail::independent_crown_backprop(
        net,
        static_cast<int>(net.layers.size()) - 1,
        spec.c,
        -spec.threshold,
        out.leaf_cert.layer_relax,
        box_lo,
        box_hi);

    out.lb = lb;
    out.ub = ub;
    out.leaf_cert.claimed_lb = lb;

    // Input sensitivity via midpoint gradient * box width for smart B&B branching.
    std::vector<double> mid(box_lo.size(), 0.0);
    for (std::size_t d = 0; d < box_lo.size(); ++d) {
        mid[d] = 0.5 * (box_lo[d] + box_hi[d]);
    }
    std::vector<double> grad = oracle::detail::eval_nn_margin_grad(net, spec, mid);
    out.input_sensitivity.assign(box_lo.size(), 0.0);
    for (std::size_t d = 0; d < box_lo.size(); ++d) {
        const double w = box_hi[d] - box_lo[d];
        out.input_sensitivity[d] = (std::abs(grad[d]) + 1e-6) * w;
    }
    return out;
}

// Fast PGD adversarial counterexample search on [box_lo, box_hi].
inline bool find_pgd_counterexample(const ReluMlp& net,
                                    const NnSafetySpec& spec,
                                    const std::vector<double>& box_lo,
                                    const std::vector<double>& box_hi,
                                    int num_restarts,
                                    int num_steps,
                                    std::vector<double>& out_x_star) {
    static constexpr std::array<uint64_t, 8> kPrimes = {2, 3, 5, 7, 11, 13, 17, 19};
    const int d = net.input_dim;
    auto check_x = [&](const std::vector<double>& x) -> bool {
        if (eval_nn_margin(net, spec, x) < 0.0) {
            out_x_star = x;
            return true;
        }
        return false;
    };

    // Midpoint first
    std::vector<double> mid(static_cast<std::size_t>(d), 0.0);
    for (int i = 0; i < d; ++i) {
        mid[static_cast<std::size_t>(i)] =
            0.5 * (box_lo[static_cast<std::size_t>(i)] + box_hi[static_cast<std::size_t>(i)]);
    }
    if (check_x(mid)) return true;

    for (int r = 0; r < num_restarts; ++r) {
        std::vector<double> x(static_cast<std::size_t>(d), 0.0);
        for (int i = 0; i < d; ++i) {
            const double u = oracle::detail::halton_v8(
                static_cast<uint64_t>(r + 1), kPrimes[static_cast<std::size_t>(i) % kPrimes.size()]);
            x[static_cast<std::size_t>(i)] =
                box_lo[static_cast<std::size_t>(i)] +
                u * (box_hi[static_cast<std::size_t>(i)] - box_lo[static_cast<std::size_t>(i)]);
        }
        for (int step = 0; step < num_steps; ++step) {
            if (check_x(x)) return true;
            std::vector<double> g = oracle::detail::eval_nn_margin_grad(net, spec, x);
            const double lr = 0.3 / (1.0 + 0.08 * static_cast<double>(step));
            for (int i = 0; i < d; ++i) {
                const double span = box_hi[static_cast<std::size_t>(i)] - box_lo[static_cast<std::size_t>(i)];
                const double sgn = (g[static_cast<std::size_t>(i)] > 0.0) ? 1.0
                                 : (g[static_cast<std::size_t>(i)] < 0.0) ? -1.0 : 0.0;
                double nx = x[static_cast<std::size_t>(i)] - lr * span * sgn;
                x[static_cast<std::size_t>(i)] =
                    std::clamp(nx, box_lo[static_cast<std::size_t>(i)], box_hi[static_cast<std::size_t>(i)]);
            }
        }
        if (check_x(x)) return true;
    }
    return false;
}

} // namespace detail

// Main v19 Certified Neural-Network Robustness Verifier (CROWN + 4-Core OpenMP B&B).
inline NnVerifyResult verify_nn_robustness(const std::string& name,
                                           const std::string& domain,
                                           const ReluMlp& net,
                                           const NnSafetySpec& spec,
                                           int max_bnb_leaves = 128,
                                           int num_threads = 4) {
    auto t0 = std::chrono::steady_clock::now();
    NnVerifyResult res;
    res.name = name;
    res.domain = domain;

    if (!validate_mlp_and_spec(net, spec)) {
        res.status = NnStatus::UNKNOWN;
        res.oracle_reason = "invalid MLP or safety spec";
        return res;
    }

    const int d = net.input_dim;
    std::vector<double> root_lo(static_cast<std::size_t>(d), 0.0);
    std::vector<double> root_hi(static_cast<std::size_t>(d), 0.0);
    for (int i = 0; i < d; ++i) {
        root_lo[static_cast<std::size_t>(i)] =
            nn_sub_down(spec.x0[static_cast<std::size_t>(i)], spec.eps[static_cast<std::size_t>(i)]);
        root_hi[static_cast<std::size_t>(i)] =
            nn_add_up(spec.x0[static_cast<std::size_t>(i)], spec.eps[static_cast<std::size_t>(i)]);
    }

    // 1. Baseline naive IBP bounds for tightening ratio comparison.
    auto [ibp_lo, ibp_hi] = detail::compute_ibp_margin_bounds(net, spec, root_lo, root_hi);
    res.ibp_lo = ibp_lo;
    res.ibp_hi = ibp_hi;
    res.ibp_width = std::max(1e-12, ibp_hi - ibp_lo);

    // 2. Root outward-rounded CROWN bounds.
    auto root_eval = detail::eval_crown_on_box(net, spec, root_lo, root_hi);
    res.crown_lo = root_eval.lb;
    res.crown_hi = root_eval.ub;
    res.crown_width = std::max(1e-12, root_eval.ub - root_eval.lb);
    res.crown_tightening_ratio = res.ibp_width / res.crown_width;

    // 3. Fast PGD falsification check (catches UNSAFE controllers immediately).
    std::vector<double> x_ce;
    if (detail::find_pgd_counterexample(net, spec, root_lo, root_hi, 16, 25, x_ce)) {
        res.status = NnStatus::UNSAFE;
        res.counterexample.x_star = x_ce;
        res.bnb_lo = root_eval.lb;
        res.bnb_hi = root_eval.ub;
        res.bnb_width = res.crown_width;
        res.bnb_tightening_ratio = res.crown_tightening_ratio;
        res.bnb_leaves = 1;
        res.bnb_nodes = 1;
        NnOracleStats ostats;
        res.certified = verify_nn_counterexample(net, spec, res.counterexample, &ostats);
        res.samples_checked = ostats.samples_checked;
        res.worst_sample_margin = ostats.worst_sample_margin;
        res.oracle_reason = ostats.reason;
        auto t1 = std::chrono::steady_clock::now();
        res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        return res;
    }

    // 4. Branch-and-Bound tree construction (4-core OpenMP parallel batch expansion).
    struct OpenLeaf {
        int node_idx = 0;
        std::vector<double> box_lo;
        std::vector<double> box_hi;
        detail::CrownLeafEval eval;
    };

    NnSafeCert cert;
    cert.root_idx = 0;
    NnProofNode root_node;
    root_node.kind = NnNodeKind::LEAF;
    root_node.leaf = root_eval.leaf_cert;
    cert.nodes.push_back(std::move(root_node));

    std::vector<OpenLeaf> leaves;
    leaves.push_back(OpenLeaf{0, root_lo, root_hi, std::move(root_eval)});

    while (static_cast<int>(leaves.size()) < max_bnb_leaves) {
        // Check if all leaves are already certified SAFE (lb >= 0).
        std::vector<std::size_t> unsafe_indices;
        for (std::size_t i = 0; i < leaves.size(); ++i) {
            if (leaves[i].eval.lb < 0.0) {
                unsafe_indices.push_back(i);
            }
        }
        if (unsafe_indices.empty()) break;

        // Sort unresolved leaves by lowest lb first, expand up to batch_size in parallel.
        std::sort(unsafe_indices.begin(), unsafe_indices.end(), [&](std::size_t a, std::size_t b) {
            return leaves[a].eval.lb < leaves[b].eval.lb;
        });
        const int remaining_budget = max_bnb_leaves - static_cast<int>(leaves.size());
        const std::size_t batch = std::min<std::size_t>(
            unsafe_indices.size(),
            static_cast<std::size_t>(std::max(1, std::min(num_threads * 2, remaining_budget))));

        struct SplitJob {
            std::size_t leaf_pos = 0;
            int parent_node_idx = 0;
            int split_dim = 0;
            double split_val = 0.0;
            std::vector<double> left_lo, left_hi;
            std::vector<double> right_lo, right_hi;
        };
        std::vector<SplitJob> jobs;
        jobs.reserve(batch);
        for (std::size_t bi = 0; bi < batch; ++bi) {
            const std::size_t pos = unsafe_indices[bi];
            const auto& lf = leaves[pos];
            int best_dim = 0;
            double best_score = -1.0;
            for (int j = 0; j < d; ++j) {
                const double w = lf.box_hi[static_cast<std::size_t>(j)] - lf.box_lo[static_cast<std::size_t>(j)];
                if (w <= 1e-12) continue;
                const double sc = lf.eval.input_sensitivity[static_cast<std::size_t>(j)];
                if (sc > best_score) {
                    best_score = sc;
                    best_dim = j;
                }
            }
            const double lo_d = lf.box_lo[static_cast<std::size_t>(best_dim)];
            const double hi_d = lf.box_hi[static_cast<std::size_t>(best_dim)];
            const double mid_d = 0.5 * (lo_d + hi_d);
            if (!(mid_d > lo_d && mid_d < hi_d)) continue;

            SplitJob job;
            job.leaf_pos = pos;
            job.parent_node_idx = lf.node_idx;
            job.split_dim = best_dim;
            job.split_val = mid_d;
            job.left_lo = lf.box_lo;
            job.left_hi = lf.box_hi;
            job.left_hi[static_cast<std::size_t>(best_dim)] = mid_d;
            job.right_lo = lf.box_lo;
            job.right_lo[static_cast<std::size_t>(best_dim)] = mid_d;
            job.right_hi = lf.box_hi;
            jobs.push_back(std::move(job));
        }
        if (jobs.empty()) break;

        // Evaluate 2 * jobs.size() child boxes in parallel via OpenMP.
        const std::size_t num_children = jobs.size() * 2;
        std::vector<detail::CrownLeafEval> child_evals(num_children);
        std::vector<int> child_ce_found(num_children, 0);
        std::vector<std::vector<double>> child_ce_x(num_children);

        #ifdef _OPENMP
        #pragma omp parallel for num_threads(num_threads) schedule(dynamic)
        #endif
        for (std::size_t ci = 0; ci < num_children; ++ci) {
            const auto& job = jobs[ci / 2];
            const auto& blo = (ci % 2 == 0) ? job.left_lo : job.right_lo;
            const auto& bhi = (ci % 2 == 0) ? job.left_hi : job.right_hi;
            child_evals[ci] = detail::eval_crown_on_box(net, spec, blo, bhi);
            if (child_evals[ci].lb < 0.0) {
                std::vector<double> cx;
                if (detail::find_pgd_counterexample(net, spec, blo, bhi, 2, 10, cx)) {
                    child_ce_found[ci] = 1;
                    child_ce_x[ci] = std::move(cx);
                }
            }
        }

        // Check if any child discovered a genuine counterexample.
        for (std::size_t ci = 0; ci < num_children; ++ci) {
            if (child_ce_found[ci]) {
                res.status = NnStatus::UNSAFE;
                res.counterexample.x_star = child_ce_x[ci];
                NnOracleStats ostats;
                res.certified = verify_nn_counterexample(net, spec, res.counterexample, &ostats);
                res.samples_checked = ostats.samples_checked;
                res.worst_sample_margin = ostats.worst_sample_margin;
                res.oracle_reason = ostats.reason;
                auto t1 = std::chrono::steady_clock::now();
                res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
                return res;
            }
        }

        // Commit split jobs into proof tree and update active leaves.
        std::vector<uint8_t> replaced(leaves.size(), 0);
        std::vector<OpenLeaf> new_leaves;
        new_leaves.reserve(leaves.size() + jobs.size());
        for (std::size_t ji = 0; ji < jobs.size(); ++ji) {
            replaced[jobs[ji].leaf_pos] = 1;
            const int left_idx = static_cast<int>(cert.nodes.size());
            NnProofNode lnode;
            lnode.kind = NnNodeKind::LEAF;
            lnode.leaf = child_evals[2 * ji].leaf_cert;
            cert.nodes.push_back(std::move(lnode));

            const int right_idx = static_cast<int>(cert.nodes.size());
            NnProofNode rnode;
            rnode.kind = NnNodeKind::LEAF;
            rnode.leaf = child_evals[2 * ji + 1].leaf_cert;
            cert.nodes.push_back(std::move(rnode));

            auto& pnode = cert.nodes[static_cast<std::size_t>(jobs[ji].parent_node_idx)];
            pnode.kind = NnNodeKind::INPUT_SPLIT;
            pnode.split_dim = jobs[ji].split_dim;
            pnode.split_val = jobs[ji].split_val;
            pnode.left_child = left_idx;
            pnode.right_child = right_idx;
            pnode.leaf = NnLeafCert{};

            new_leaves.push_back(OpenLeaf{left_idx, std::move(jobs[ji].left_lo),
                                          std::move(jobs[ji].left_hi), std::move(child_evals[2 * ji])});
            new_leaves.push_back(OpenLeaf{right_idx, std::move(jobs[ji].right_lo),
                                          std::move(jobs[ji].right_hi), std::move(child_evals[2 * ji + 1])});
        }
        for (std::size_t i = 0; i < leaves.size(); ++i) {
            if (!replaced[i]) {
                new_leaves.push_back(std::move(leaves[i]));
            }
        }
        leaves = std::move(new_leaves);
    }

    // Aggregate B&B bounds across all leaves.
    double global_lb = std::numeric_limits<double>::infinity();
    double global_ub = -std::numeric_limits<double>::infinity();
    for (const auto& lf : leaves) {
        global_lb = std::min(global_lb, lf.eval.lb);
        global_ub = std::max(global_ub, lf.eval.ub);
    }
    cert.global_min_lb = global_lb;
    res.bnb_lo = global_lb;
    res.bnb_hi = global_ub;
    res.bnb_width = std::max(1e-12, global_ub - global_lb);
    res.bnb_tightening_ratio = res.ibp_width / res.bnb_width;
    res.bnb_leaves = leaves.size();
    res.bnb_nodes = cert.nodes.size();
    res.safe_cert = std::move(cert);

    if (global_lb >= 0.0) {
        res.status = NnStatus::SAFE;
        NnOracleStats ostats;
        res.certified = verify_nn_safe_certificate(net, spec, res.safe_cert, true, &ostats, 2048);
        res.samples_checked = ostats.samples_checked;
        res.worst_sample_margin = ostats.worst_sample_margin;
        res.oracle_reason = ostats.reason;
    } else {
        res.status = NnStatus::UNKNOWN;
        res.certified = false;
        res.oracle_reason = "B&B leaf budget exhausted without proving SAFE or finding counterexample";
    }

    auto t1 = std::chrono::steady_clock::now();
    res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

// ============================================================================
// Deterministic Safety-Critical ReLU MLP Benchmark Suite (7 Controllers)
// ============================================================================
namespace detail {

inline ReluMlp make_deterministic_controller(int in_dim,
                                             int h1,
                                             int h2,
                                             int out_dim,
                                             uint64_t seed,
                                             double weight_scale,
                                             const std::vector<double>& out_bias_shift) {
    auto next_u = [&seed]() -> double {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        uint32_t v = static_cast<uint32_t>((seed >> 32) & 0xFFFFFFFFu);
        return (static_cast<double>(v) / 4294967295.0) * 2.0 - 1.0;
    };

    ReluMlp net;
    net.input_dim = in_dim;
    net.output_dim = out_dim;

    // Layer 0: in_dim -> h1 (ReLU)
    ReluLayer l0;
    l0.in_dim = in_dim;
    l0.out_dim = h1;
    l0.has_relu = true;
    l0.W.resize(static_cast<std::size_t>(h1 * in_dim));
    l0.b.resize(static_cast<std::size_t>(h1));
    for (int i = 0; i < h1; ++i) {
        for (int j = 0; j < in_dim; ++j) {
            // Mix opposing signs so IBP wraps heavily while CROWN cancels linear correlations.
            l0.W[static_cast<std::size_t>(i * in_dim + j)] = weight_scale * next_u();
        }
        l0.b[static_cast<std::size_t>(i)] = 0.25 * next_u();
    }

    // Layer 1: h1 -> h2 (ReLU)
    ReluLayer l1;
    l1.in_dim = h1;
    l1.out_dim = h2;
    l1.has_relu = true;
    l1.W.resize(static_cast<std::size_t>(h2 * h1));
    l1.b.resize(static_cast<std::size_t>(h2));
    for (int i = 0; i < h2; ++i) {
        for (int j = 0; j < h1; ++j) {
            l1.W[static_cast<std::size_t>(i * h1 + j)] = (weight_scale * 0.75) * next_u();
        }
        l1.b[static_cast<std::size_t>(i)] = 0.20 * next_u();
    }

    // Layer 2: h2 -> out_dim (Linear)
    // Include strong opposing weights from shared hidden features so IBP blows up
    // while CROWN preserves linear cancellations across layers.
    ReluLayer l2;
    l2.in_dim = h2;
    l2.out_dim = out_dim;
    l2.has_relu = false;
    l2.W.resize(static_cast<std::size_t>(out_dim * h2));
    l2.b.resize(static_cast<std::size_t>(out_dim));
    for (int i = 0; i < out_dim; ++i) {
        for (int j = 0; j < h2; ++j) {
            l2.W[static_cast<std::size_t>(i * h2 + j)] = (weight_scale * 0.65) * next_u();
        }
        l2.b[static_cast<std::size_t>(i)] =
            (i < static_cast<int>(out_bias_shift.size())) ? out_bias_shift[static_cast<std::size_t>(i)] : 0.0;
    }

    net.layers = {std::move(l0), std::move(l1), std::move(l2)};
    return net;
}

} // namespace detail

inline std::vector<NnBenchmark> build_nn_benchmark_suite() {
    std::vector<NnBenchmark> suite;

    // 1. ACAS-Xu-style Aircraft Collision Avoidance MLP (SAFE)
    {
        NnBenchmark b;
        b.name = "NN-ACAS-Xu-Collision-Avoidance";
        b.domain = "Avionics";
        b.net = detail::make_deterministic_controller(5, 16, 16, 2, 0xAC450001ULL, 0.85, {1.8, -0.4});
        b.spec.x0 = {0.5, -0.2, 0.1, 0.4, -0.3};
        b.spec.eps = {0.10, 0.10, 0.10, 0.10, 0.10};
        b.spec.c = {1.0, -1.0}; // clear-of-conflict score >= strong-left score
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 2. Inverted Pendulum Stabilizer MLP (SAFE)
    {
        NnBenchmark b;
        b.name = "NN-Inverted-Pendulum-Stabilizer";
        b.domain = "Robotics";
        b.net = detail::make_deterministic_controller(4, 16, 12, 1, 0x9E0D0002ULL, 0.90, {1.4});
        b.spec.x0 = {0.15, -0.10, 0.05, 0.08};
        b.spec.eps = {0.12, 0.12, 0.12, 0.12};
        b.spec.c = {1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 3. Power-Grid Frequency Droop NN Controller (SAFE)
    {
        NnBenchmark b;
        b.name = "NN-PowerGrid-Frequency-Droop";
        b.domain = "PowerGrid";
        b.net = detail::make_deterministic_controller(4, 16, 16, 1, 0x671D0003ULL, 0.95, {2.1});
        b.spec.x0 = {-0.25, 0.10, 0.30, -0.15};
        b.spec.eps = {0.11, 0.11, 0.11, 0.11};
        b.spec.c = {1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 4. Battery Thermal Guard NN (SAFE)
    {
        NnBenchmark b;
        b.name = "NN-Battery-Thermal-Guard";
        b.domain = "Energy/BMS";
        b.net = detail::make_deterministic_controller(4, 16, 12, 1, 0xBA770004ULL, 0.85, {1.6});
        b.spec.x0 = {0.40, 0.35, -0.20, 0.10};
        b.spec.eps = {0.12, 0.12, 0.12, 0.12};
        b.spec.c = {1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 5. Autonomous Drone Geofence Controller NN (SAFE)
    {
        NnBenchmark b;
        b.name = "NN-Drone-Geofence-Controller";
        b.domain = "Aerospace";
        b.net = detail::make_deterministic_controller(6, 20, 16, 2, 0xD20E0005ULL, 0.80, {2.2, -0.5});
        b.spec.x0 = {0.30, -0.25, 0.20, -0.10, 0.15, -0.05};
        b.spec.eps = {0.09, 0.09, 0.09, 0.09, 0.09, 0.09};
        b.spec.c = {1.0, -1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 6. Autonomous Lane-Keeping Controller requiring 4-Core B&B Refinement (SAFE)
    // Constructed so root CROWN is slightly negative due to ReLU non-convexity,
    // while B&B splits prove margin >= 0 across the entire L-inf box!
    {
        NnBenchmark b;
        b.name = "NN-LaneKeep-BnB-Refined";
        b.domain = "Autonomous";
        ReluMlp net;
        net.input_dim = 3;
        net.output_dim = 1;
        // Layer 0: 3 -> 8 ReLU (creates a non-convex V-shape around 0 whose minimum is > 0)
        ReluLayer l0;
        l0.in_dim = 3;
        l0.out_dim = 8;
        l0.has_relu = true;
        l0.W = {
             1.5,  0.4, -0.2,
            -1.5, -0.4,  0.2,
             0.3,  1.4,  0.3,
            -0.3, -1.4, -0.3,
             0.5, -0.5,  1.2,
            -0.5,  0.5, -1.2,
             1.0,  1.0,  0.0,
            -1.0, -1.0,  0.0
        };
        l0.b = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};

        // Layer 1: 8 -> 6 ReLU
        ReluLayer l1;
        l1.in_dim = 8;
        l1.out_dim = 6;
        l1.has_relu = true;
        l1.W = {
            1.0, 1.0, -0.2, -0.2,  0.1,  0.1,  0.0,  0.0,
            0.0, 0.0,  1.0,  1.0, -0.2, -0.2,  0.1,  0.1,
            0.1, 0.1,  0.0,  0.0,  1.0,  1.0, -0.2, -0.2,
            0.2, -0.3, 0.2, -0.3,  0.2, -0.3,  0.5,  0.5,
           -0.3, 0.2, -0.3,  0.2, -0.3,  0.2,  0.5,  0.5,
            0.5, 0.5,  0.5,  0.5,  0.5,  0.5, -0.4, -0.4
        };
        l1.b = {0.1, 0.1, 0.1, 0.0, 0.0, 0.0};

        // Layer 2: 6 -> 1 Linear
        ReluLayer l2;
        l2.in_dim = 6;
        l2.out_dim = 1;
        l2.has_relu = false;
        // Positive sum of absolute-value-like features minus a small negative linear coupling
        l2.W = {0.9, 0.8, 0.7, -0.35, -0.35, 0.5};
        l2.b = {0.06};

        net.layers = {std::move(l0), std::move(l1), std::move(l2)};
        b.net = std::move(net);
        b.spec.x0 = {0.0, 0.0, 0.0};
        b.spec.eps = {0.5, 0.5, 0.5};
        b.spec.c = {1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::SAFE;
        suite.push_back(std::move(b));
    }

    // 7. Perturbed Unsafe Collision Controller (UNSAFE — exact counterexample)
    {
        NnBenchmark b;
        b.name = "NN-Perturbed-Controller-UNSAFE";
        b.domain = "Avionics/Bug";
        b.net = detail::make_deterministic_controller(5, 16, 16, 2, 0xBAD00007ULL, 1.05, {0.15, 0.10});
        b.spec.x0 = {0.2, -0.1, 0.0, 0.1, -0.2};
        b.spec.eps = {0.35, 0.35, 0.35, 0.35, 0.35};
        b.spec.c = {1.0, -1.0};
        b.spec.threshold = 0.0;
        b.expected_status = NnStatus::UNSAFE;
        suite.push_back(std::move(b));
    }

    return suite;
}

} // namespace northstar::nn_verify
