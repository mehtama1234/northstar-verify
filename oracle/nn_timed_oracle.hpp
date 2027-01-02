#pragma once

#include <algorithm>
#include <array>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// Frozen v8.0.0 Oracle — Part 1:
// Certified Neural-Network Robustness Oracle (CROWN + B&B + 2048+ Adversarial)
// ============================================================================

struct RoundingGuardV8 {
    int prev_mode = FE_TONEAREST;
    explicit RoundingGuardV8(int mode) {
        prev_mode = std::fegetround();
        std::fesetround(mode);
    }
    ~RoundingGuardV8() { std::fesetround(prev_mode); }
    RoundingGuardV8(const RoundingGuardV8&) = delete;
    RoundingGuardV8& operator=(const RoundingGuardV8&) = delete;
};

inline double nn_add_down(double a, double b) {
    RoundingGuardV8 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double nn_add_up(double a, double b) {
    RoundingGuardV8 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double nn_sub_down(double a, double b) {
    RoundingGuardV8 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double nn_sub_up(double a, double b) {
    RoundingGuardV8 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double nn_mul_down(double a, double b) {
    RoundingGuardV8 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double nn_mul_up(double a, double b) {
    RoundingGuardV8 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double nn_div_down(double a, double b) {
    RoundingGuardV8 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double nn_div_up(double a, double b) {
    RoundingGuardV8 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

struct ReluLayer {
    int in_dim = 0;
    int out_dim = 0;
    std::vector<double> W; // row-major out_dim * in_dim
    std::vector<double> b; // length out_dim
    bool has_relu = true;
};

struct ReluMlp {
    int input_dim = 0;
    int output_dim = 0;
    std::vector<ReluLayer> layers;
};

struct NnSafetySpec {
    std::vector<double> x0;   // input center
    std::vector<double> eps;  // per-dimension L-inf perturbation radius >= 0
    std::vector<double> c;    // linear output weight vector (length output_dim)
    double threshold = 0.0;   // safety property: c^T f(x) >= threshold
};

inline bool validate_mlp_and_spec(const ReluMlp& net, const NnSafetySpec& spec) {
    if (net.input_dim <= 0 || net.output_dim <= 0 || net.layers.empty()) return false;
    if (static_cast<int>(spec.x0.size()) != net.input_dim) return false;
    if (static_cast<int>(spec.eps.size()) != net.input_dim) return false;
    if (static_cast<int>(spec.c.size()) != net.output_dim) return false;
    if (!std::isfinite(spec.threshold)) return false;
    for (int i = 0; i < net.input_dim; ++i) {
        if (!std::isfinite(spec.x0[static_cast<std::size_t>(i)]) ||
            !std::isfinite(spec.eps[static_cast<std::size_t>(i)]) ||
            spec.eps[static_cast<std::size_t>(i)] < 0.0) {
            return false;
        }
    }
    for (double ci : spec.c) {
        if (!std::isfinite(ci)) return false;
    }
    int cur = net.input_dim;
    for (std::size_t li = 0; li < net.layers.size(); ++li) {
        const auto& L = net.layers[li];
        if (L.in_dim != cur || L.out_dim <= 0) return false;
        if (static_cast<int>(L.W.size()) != L.in_dim * L.out_dim) return false;
        if (static_cast<int>(L.b.size()) != L.out_dim) return false;
        for (double w : L.W) {
            if (!std::isfinite(w)) return false;
        }
        for (double bi : L.b) {
            if (!std::isfinite(bi)) return false;
        }
        cur = L.out_dim;
    }
    if (cur != net.output_dim) return false;
    if (net.layers.back().has_relu) return false; // output layer must be linear
    return true;
}

inline std::vector<double> eval_relu_mlp(const ReluMlp& net, const std::vector<double>& x) {
    std::vector<double> cur = x;
    for (const auto& L : net.layers) {
        std::vector<double> nxt(static_cast<std::size_t>(L.out_dim), 0.0);
        for (int i = 0; i < L.out_dim; ++i) {
            double acc = L.b[static_cast<std::size_t>(i)];
            const std::size_t row = static_cast<std::size_t>(i) * static_cast<std::size_t>(L.in_dim);
            for (int j = 0; j < L.in_dim; ++j) {
                acc += L.W[row + static_cast<std::size_t>(j)] * cur[static_cast<std::size_t>(j)];
            }
            if (L.has_relu && acc < 0.0) acc = 0.0;
            nxt[static_cast<std::size_t>(i)] = acc;
        }
        cur = std::move(nxt);
    }
    return cur;
}

inline double eval_nn_margin(const ReluMlp& net, const NnSafetySpec& spec, const std::vector<double>& x) {
    std::vector<double> y = eval_relu_mlp(net, x);
    double dot = 0.0;
    for (int i = 0; i < net.output_dim; ++i) {
        dot += spec.c[static_cast<std::size_t>(i)] * y[static_cast<std::size_t>(i)];
    }
    return dot - spec.threshold;
}

// Per-layer triangle relaxation parameters provided by the verifier for a leaf.
struct CrownLayerRelaxCert {
    std::vector<double> pre_lo;
    std::vector<double> pre_hi;
    std::vector<double> lower_slope;
    std::vector<double> lower_intercept;
    std::vector<double> upper_slope;
    std::vector<double> upper_intercept;
};

struct NnLeafCert {
    std::vector<double> box_lo;
    std::vector<double> box_hi;
    std::vector<CrownLayerRelaxCert> layer_relax; // one per hidden layer (has_relu == true)
    double claimed_lb = 0.0;
};

enum class NnNodeKind : int {
    LEAF = 0,
    INPUT_SPLIT = 1
};

struct NnProofNode {
    NnNodeKind kind = NnNodeKind::LEAF;
    int split_dim = -1;
    double split_val = 0.0;
    int left_child = -1;
    int right_child = -1;
    NnLeafCert leaf;
};

struct NnSafeCert {
    int root_idx = 0;
    std::vector<NnProofNode> nodes;
    double global_min_lb = 0.0;
};

struct NnCounterexampleCert {
    std::vector<double> x_star;
};

struct NnOracleStats {
    bool ok = false;
    uint64_t leaves_checked = 0;
    uint64_t relus_checked = 0;
    uint64_t samples_checked = 0;
    double oracle_min_lb = std::numeric_limits<double>::infinity();
    double worst_sample_margin = std::numeric_limits<double>::infinity();
    std::string reason;
};

namespace detail {

inline double halton_v8(uint64_t idx, uint64_t base) {
    double f = 1.0;
    double r = 0.0;
    while (idx > 0) {
        f /= static_cast<double>(base);
        r += f * static_cast<double>(idx % base);
        idx /= base;
    }
    return r;
}

// Compute exact gradient of margin m(x) w.r.t. x (subgradient at ReLU kinks) for PGD attacks.
inline std::vector<double> eval_nn_margin_grad(const ReluMlp& net,
                                               const NnSafetySpec& spec,
                                               const std::vector<double>& x) {
    const std::size_t Lcnt = net.layers.size();
    std::vector<std::vector<double>> pre(Lcnt);
    std::vector<std::vector<double>> act(Lcnt + 1);
    act[0] = x;
    for (std::size_t li = 0; li < Lcnt; ++li) {
        const auto& L = net.layers[li];
        pre[li].assign(static_cast<std::size_t>(L.out_dim), 0.0);
        act[li + 1].assign(static_cast<std::size_t>(L.out_dim), 0.0);
        for (int i = 0; i < L.out_dim; ++i) {
            double acc = L.b[static_cast<std::size_t>(i)];
            const std::size_t row = static_cast<std::size_t>(i) * static_cast<std::size_t>(L.in_dim);
            for (int j = 0; j < L.in_dim; ++j) {
                acc += L.W[row + static_cast<std::size_t>(j)] * act[li][static_cast<std::size_t>(j)];
            }
            pre[li][static_cast<std::size_t>(i)] = acc;
            act[li + 1][static_cast<std::size_t>(i)] = (L.has_relu && acc < 0.0) ? 0.0 : acc;
        }
    }
    std::vector<double> g = spec.c;
    for (int li = static_cast<int>(Lcnt) - 1; li >= 0; --li) {
        const auto& L = net.layers[static_cast<std::size_t>(li)];
        if (L.has_relu) {
            for (int i = 0; i < L.out_dim; ++i) {
                if (pre[static_cast<std::size_t>(li)][static_cast<std::size_t>(i)] <= 0.0) {
                    g[static_cast<std::size_t>(i)] = 0.0;
                }
            }
        }
        std::vector<double> g_prev(static_cast<std::size_t>(L.in_dim), 0.0);
        for (int i = 0; i < L.out_dim; ++i) {
            const double gi = g[static_cast<std::size_t>(i)];
            const std::size_t row = static_cast<std::size_t>(i) * static_cast<std::size_t>(L.in_dim);
            for (int j = 0; j < L.in_dim; ++j) {
                g_prev[static_cast<std::size_t>(j)] += gi * L.W[row + static_cast<std::size_t>(j)];
            }
        }
        g = std::move(g_prev);
    }
    return g;
}

// Independently compute outward-rounded lower and upper bounds on a linear combination
// A^T x + d_lo / d_up over box [box_lo, box_hi].
inline double outward_min_linear_on_box(const std::vector<double>& a_lo,
                                        const std::vector<double>& a_hi,
                                        double bias_lo,
                                        const std::vector<double>& box_lo,
                                        const std::vector<double>& box_hi) {
    double acc = bias_lo;
    for (std::size_t j = 0; j < box_lo.size(); ++j) {
        // Minimize over a in [a_lo[j], a_hi[j]] and x in [box_lo[j], box_hi[j]].
        double p1 = nn_mul_down(a_lo[j], box_lo[j]);
        double p2 = nn_mul_down(a_lo[j], box_hi[j]);
        double p3 = nn_mul_down(a_hi[j], box_lo[j]);
        double p4 = nn_mul_down(a_hi[j], box_hi[j]);
        double m = std::min(std::min(p1, p2), std::min(p3, p4));
        acc = nn_add_down(acc, m);
    }
    return acc;
}

inline double outward_max_linear_on_box(const std::vector<double>& a_lo,
                                        const std::vector<double>& a_hi,
                                        double bias_hi,
                                        const std::vector<double>& box_lo,
                                        const std::vector<double>& box_hi) {
    double acc = bias_hi;
    for (std::size_t j = 0; j < box_lo.size(); ++j) {
        double p1 = nn_mul_up(a_lo[j], box_lo[j]);
        double p2 = nn_mul_up(a_lo[j], box_hi[j]);
        double p3 = nn_mul_up(a_hi[j], box_lo[j]);
        double p4 = nn_mul_up(a_hi[j], box_hi[j]);
        double m = std::max(std::max(p1, p2), std::max(p3, p4));
        acc = nn_add_up(acc, m);
    }
    return acc;
}

// Verify a single linear relaxation (ls * z + li <= ReLU(z) <= us * z + ui) on [l, u]
// using outward-rounded endpoint checks at z in {l, 0, u}.
inline bool verify_relu_relaxation_sound(double l, double u,
                                         double ls, double li,
                                         double us, double ui) {
    if (!std::isfinite(l) || !std::isfinite(u) || l > u) return false;
    if (!std::isfinite(ls) || !std::isfinite(li) || !std::isfinite(us) || !std::isfinite(ui)) return false;

    auto check_point = [&](double z) -> bool {
        const double rz = (z > 0.0) ? z : 0.0;
        const double lo_val_up = nn_add_up(nn_mul_up(ls, z), li);
        const double hi_val_dn = nn_add_down(nn_mul_down(us, z), ui);
        // Must satisfy lo_val <= rz <= hi_val with zero unsoundness.
        if (lo_val_up > rz + 1e-12) return false;
        if (hi_val_dn < rz - 1e-12) return false;
        return true;
    };

    if (!check_point(l)) return false;
    if (!check_point(u)) return false;
    if (l < 0.0 && u > 0.0) {
        if (!check_point(0.0)) return false;
    }
    return true;
}

// Independently compute outward-rounded backward CROWN lower/upper bound for a
// linear functional `w_init^T z_{target_layer} + b_init` given already-verified
// relaxations for layers 0 .. target_layer-1.
inline std::pair<double, double> independent_crown_backprop(
    const ReluMlp& net,
    int target_layer,
    const std::vector<double>& w_init,
    double b_init,
    const std::vector<CrownLayerRelaxCert>& verified_relax,
    const std::vector<double>& box_lo,
    const std::vector<double>& box_hi) {
    // Track interval-valued backward dual coefficients [A_lo, A_hi] and scalar biases
    // for lower bound (A_l_lo, A_l_hi, d_l) and upper bound (A_u_lo, A_u_hi, d_u).
    std::vector<double> Al_lo = w_init;
    std::vector<double> Al_hi = w_init;
    double dl = b_init;

    std::vector<double> Au_lo = w_init;
    std::vector<double> Au_hi = w_init;
    double du = b_init;

    for (int li = target_layer; li >= 0; --li) {
        const auto& L = net.layers[static_cast<std::size_t>(li)];

        // 1. Propagate through affine layer: z_li = W * h_{li-1} + b
        for (int i = 0; i < L.out_dim; ++i) {
            const double bi = L.b[static_cast<std::size_t>(i)];
            double l1 = nn_mul_down(Al_lo[static_cast<std::size_t>(i)], bi);
            double l2 = nn_mul_down(Al_hi[static_cast<std::size_t>(i)], bi);
            dl = nn_add_down(dl, std::min(l1, l2));

            double u1 = nn_mul_up(Au_lo[static_cast<std::size_t>(i)], bi);
            double u2 = nn_mul_up(Au_hi[static_cast<std::size_t>(i)], bi);
            du = nn_add_up(du, std::max(u1, u2));
        }

        std::vector<double> next_Al_lo(static_cast<std::size_t>(L.in_dim), 0.0);
        std::vector<double> next_Al_hi(static_cast<std::size_t>(L.in_dim), 0.0);
        std::vector<double> next_Au_lo(static_cast<std::size_t>(L.in_dim), 0.0);
        std::vector<double> next_Au_hi(static_cast<std::size_t>(L.in_dim), 0.0);

        for (int i = 0; i < L.out_dim; ++i) {
            const double alo = Al_lo[static_cast<std::size_t>(i)];
            const double ahi = Al_hi[static_cast<std::size_t>(i)];
            const double ulo = Au_lo[static_cast<std::size_t>(i)];
            const double uhi = Au_hi[static_cast<std::size_t>(i)];
            const std::size_t row = static_cast<std::size_t>(i) * static_cast<std::size_t>(L.in_dim);
            for (int j = 0; j < L.in_dim; ++j) {
                const double w = L.W[row + static_cast<std::size_t>(j)];
                const double lp1 = nn_mul_down(alo, w);
                const double lp2 = nn_mul_down(ahi, w);
                const double lq1 = nn_mul_up(alo, w);
                const double lq2 = nn_mul_up(ahi, w);
                next_Al_lo[static_cast<std::size_t>(j)] =
                    nn_add_down(next_Al_lo[static_cast<std::size_t>(j)], std::min(lp1, lp2));
                next_Al_hi[static_cast<std::size_t>(j)] =
                    nn_add_up(next_Al_hi[static_cast<std::size_t>(j)], std::max(lq1, lq2));

                const double up1 = nn_mul_down(ulo, w);
                const double up2 = nn_mul_down(uhi, w);
                const double uq1 = nn_mul_up(ulo, w);
                const double uq2 = nn_mul_up(uhi, w);
                next_Au_lo[static_cast<std::size_t>(j)] =
                    nn_add_down(next_Au_lo[static_cast<std::size_t>(j)], std::min(up1, up2));
                next_Au_hi[static_cast<std::size_t>(j)] =
                    nn_add_up(next_Au_hi[static_cast<std::size_t>(j)], std::max(uq1, uq2));
            }
        }

        Al_lo = std::move(next_Al_lo);
        Al_hi = std::move(next_Al_hi);
        Au_lo = std::move(next_Au_lo);
        Au_hi = std::move(next_Au_hi);

        // 2. If previous layer (li - 1) has ReLU, propagate through its verified relaxation.
        if (li > 0 && net.layers[static_cast<std::size_t>(li - 1)].has_relu) {
            const auto& rel = verified_relax[static_cast<std::size_t>(li - 1)];
            const int prev_dim = L.in_dim;
            for (int j = 0; j < prev_dim; ++j) {
                const double ls = rel.lower_slope[static_cast<std::size_t>(j)];
                const double lbi = rel.lower_intercept[static_cast<std::size_t>(j)];
                const double us = rel.upper_slope[static_cast<std::size_t>(j)];
                const double ubi = rel.upper_intercept[static_cast<std::size_t>(j)];

                // For lower bound: if coeff >= 0 use lower relaxation; if coeff <= 0 use upper relaxation;
                // if interval straddles 0, split conservatively.
                {
                    const double a_lo = Al_lo[static_cast<std::size_t>(j)];
                    const double a_hi = Al_hi[static_cast<std::size_t>(j)];
                    if (a_lo >= 0.0) {
                        const double p1 = nn_mul_down(a_lo, ls);
                        const double p2 = nn_mul_down(a_hi, ls);
                        const double q1 = nn_mul_up(a_lo, ls);
                        const double q2 = nn_mul_up(a_hi, ls);
                        Al_lo[static_cast<std::size_t>(j)] = std::min(p1, p2);
                        Al_hi[static_cast<std::size_t>(j)] = std::max(q1, q2);
                        dl = nn_add_down(dl, std::min(nn_mul_down(a_lo, lbi), nn_mul_down(a_hi, lbi)));
                    } else if (a_hi <= 0.0) {
                        const double p1 = nn_mul_down(a_lo, us);
                        const double p2 = nn_mul_down(a_hi, us);
                        const double q1 = nn_mul_up(a_lo, us);
                        const double q2 = nn_mul_up(a_hi, us);
                        Al_lo[static_cast<std::size_t>(j)] = std::min(p1, p2);
                        Al_hi[static_cast<std::size_t>(j)] = std::max(q1, q2);
                        dl = nn_add_down(dl, std::min(nn_mul_down(a_lo, ubi), nn_mul_down(a_hi, ubi)));
                    } else {
                        // Straddling 0: conservatively bound a * ReLU(z) from below using pre_hi >= 0.
                        const double r_hi = std::max(0.0, rel.pre_hi[static_cast<std::size_t>(j)]);
                        dl = nn_add_down(dl, nn_mul_down(a_lo, r_hi));
                        Al_lo[static_cast<std::size_t>(j)] = 0.0;
                        Al_hi[static_cast<std::size_t>(j)] = 0.0;
                    }
                }

                // For upper bound: if coeff >= 0 use upper relaxation; if coeff <= 0 use lower relaxation.
                {
                    const double a_lo = Au_lo[static_cast<std::size_t>(j)];
                    const double a_hi = Au_hi[static_cast<std::size_t>(j)];
                    if (a_lo >= 0.0) {
                        const double p1 = nn_mul_down(a_lo, us);
                        const double p2 = nn_mul_down(a_hi, us);
                        const double q1 = nn_mul_up(a_lo, us);
                        const double q2 = nn_mul_up(a_hi, us);
                        Au_lo[static_cast<std::size_t>(j)] = std::min(p1, p2);
                        Au_hi[static_cast<std::size_t>(j)] = std::max(q1, q2);
                        du = nn_add_up(du, std::max(nn_mul_up(a_lo, ubi), nn_mul_up(a_hi, ubi)));
                    } else if (a_hi <= 0.0) {
                        const double p1 = nn_mul_down(a_lo, ls);
                        const double p2 = nn_mul_down(a_hi, ls);
                        const double q1 = nn_mul_up(a_lo, ls);
                        const double q2 = nn_mul_up(a_hi, ls);
                        Au_lo[static_cast<std::size_t>(j)] = std::min(p1, p2);
                        Au_hi[static_cast<std::size_t>(j)] = std::max(q1, q2);
                        du = nn_add_up(du, std::max(nn_mul_up(a_lo, lbi), nn_mul_up(a_hi, lbi)));
                    } else {
                        const double r_hi = std::max(0.0, rel.pre_hi[static_cast<std::size_t>(j)]);
                        du = nn_add_up(du, nn_mul_up(a_hi, r_hi));
                        Au_lo[static_cast<std::size_t>(j)] = 0.0;
                        Au_hi[static_cast<std::size_t>(j)] = 0.0;
                    }
                }
            }
        }
    }

    const double lb = outward_min_linear_on_box(Al_lo, Al_hi, dl, box_lo, box_hi);
    const double ub = outward_max_linear_on_box(Au_lo, Au_hi, du, box_lo, box_hi);
    return {lb, ub};
}

inline bool verify_nn_leaf(const ReluMlp& net,
                           const NnSafetySpec& spec,
                           const std::vector<double>& expected_lo,
                           const std::vector<double>& expected_hi,
                           const NnLeafCert& leaf,
                           bool require_safe,
                           NnOracleStats* stats,
                           double* out_oracle_lb) {
    if (leaf.box_lo.size() != expected_lo.size() || leaf.box_hi.size() != expected_hi.size()) {
        if (stats) stats->reason = "leaf box dimension mismatch";
        return false;
    }
    for (std::size_t d = 0; d < expected_lo.size(); ++d) {
        if (!std::isfinite(leaf.box_lo[d]) || !std::isfinite(leaf.box_hi[d])) {
            if (stats) stats->reason = "non-finite leaf box";
            return false;
        }
        // Leaf box must cover the expected partition box.
        if (leaf.box_lo[d] > expected_lo[d] + 1e-15 || leaf.box_hi[d] < expected_hi[d] - 1e-15) {
            if (stats) stats->reason = "leaf box fails to cover partition";
            return false;
        }
    }

    const std::size_t num_hidden = net.layers.size() - 1;
    if (leaf.layer_relax.size() != num_hidden) {
        if (stats) stats->reason = "layer_relax count mismatch";
        return false;
    }

    std::vector<CrownLayerRelaxCert> verified_relax;
    verified_relax.reserve(num_hidden);

    // Layer-by-layer independent pre-activation bound + triangle-relaxation verification.
    for (std::size_t li = 0; li < num_hidden; ++li) {
        const auto& L = net.layers[li];
        const auto& cert_rel = leaf.layer_relax[li];
        const std::size_t m = static_cast<std::size_t>(L.out_dim);
        if (cert_rel.pre_lo.size() != m || cert_rel.pre_hi.size() != m ||
            cert_rel.lower_slope.size() != m || cert_rel.lower_intercept.size() != m ||
            cert_rel.upper_slope.size() != m || cert_rel.upper_intercept.size() != m) {
            if (stats) stats->reason = "layer_relax vector size mismatch";
            return false;
        }

        for (int i = 0; i < L.out_dim; ++i) {
            std::vector<double> e_i(m, 0.0);
            e_i[static_cast<std::size_t>(i)] = 1.0;
            auto [indep_lo, indep_hi] = independent_crown_backprop(
                net, static_cast<int>(li), e_i, 0.0, verified_relax, leaf.box_lo, leaf.box_hi);

            const double c_lo = cert_rel.pre_lo[static_cast<std::size_t>(i)];
            const double c_hi = cert_rel.pre_hi[static_cast<std::size_t>(i)];
            if (!std::isfinite(c_lo) || !std::isfinite(c_hi) || c_lo > c_hi) {
                if (stats) stats->reason = "invalid pre-activation bounds";
                return false;
            }
            // Certificate's [c_lo, c_hi] must contain the oracle's independent [indep_lo, indep_hi]
            // (i.e. certificate cannot forge tighter pre-activation bounds than outward CROWN).
            if (c_lo > indep_lo + 1e-11 || c_hi < indep_hi - 1e-11) {
                if (stats) stats->reason = "forged pre-activation bounds tighter than outward CROWN";
                return false;
            }

            if (!verify_relu_relaxation_sound(
                    c_lo, c_hi,
                    cert_rel.lower_slope[static_cast<std::size_t>(i)],
                    cert_rel.lower_intercept[static_cast<std::size_t>(i)],
                    cert_rel.upper_slope[static_cast<std::size_t>(i)],
                    cert_rel.upper_intercept[static_cast<std::size_t>(i)])) {
                if (stats) stats->reason = "unsound ReLU triangle relaxation on [l, u]";
                return false;
            }
            if (stats) stats->relus_checked++;
        }
        verified_relax.push_back(cert_rel);
    }

    // Independently backpropagate output margin c^T f(x) - threshold.
    auto [oracle_lb, oracle_ub] = independent_crown_backprop(
        net,
        static_cast<int>(net.layers.size()) - 1,
        spec.c,
        -spec.threshold,
        verified_relax,
        leaf.box_lo,
        leaf.box_hi);
    (void)oracle_ub;

    if (!std::isfinite(oracle_lb) || !std::isfinite(leaf.claimed_lb)) {
        if (stats) stats->reason = "non-finite leaf lower bound";
        return false;
    }
    // Reject forged overly-tight claimed lower bound.
    if (leaf.claimed_lb > oracle_lb + 1e-11) {
        if (stats) stats->reason = "forged leaf claimed_lb exceeds outward-rounded CROWN bound";
        return false;
    }
    if (require_safe && oracle_lb < 0.0) {
        if (stats) stats->reason = "leaf oracle_lb < 0 (not certified SAFE)";
        return false;
    }
    if (out_oracle_lb) *out_oracle_lb = oracle_lb;
    if (stats) stats->leaves_checked++;
    return true;
}

inline bool verify_nn_tree_rec(const ReluMlp& net,
                               const NnSafetySpec& spec,
                               const NnSafeCert& cert,
                               int node_idx,
                               const std::vector<double>& box_lo,
                               const std::vector<double>& box_hi,
                               bool require_safe,
                               std::vector<uint8_t>& visited,
                               NnOracleStats* stats,
                               double* min_oracle_lb) {
    if (node_idx < 0 || node_idx >= static_cast<int>(cert.nodes.size())) {
        if (stats) stats->reason = "invalid proof node index";
        return false;
    }
    if (visited[static_cast<std::size_t>(node_idx)]) {
        if (stats) stats->reason = "cycle detected in NN proof tree";
        return false;
    }
    visited[static_cast<std::size_t>(node_idx)] = 1;

    const auto& node = cert.nodes[static_cast<std::size_t>(node_idx)];
    if (node.kind == NnNodeKind::LEAF) {
        double leaf_lb = 0.0;
        if (!verify_nn_leaf(net, spec, box_lo, box_hi, node.leaf, require_safe, stats, &leaf_lb)) {
            return false;
        }
        *min_oracle_lb = std::min(*min_oracle_lb, leaf_lb);
        return true;
    }

    if (node.kind == NnNodeKind::INPUT_SPLIT) {
        if (node.split_dim < 0 || node.split_dim >= net.input_dim) {
            if (stats) stats->reason = "invalid split_dim";
            return false;
        }
        const std::size_t d = static_cast<std::size_t>(node.split_dim);
        if (!std::isfinite(node.split_val) || node.split_val <= box_lo[d] || node.split_val >= box_hi[d]) {
            if (stats) stats->reason = "split_val outside box interior";
            return false;
        }
        std::vector<double> left_hi = box_hi;
        left_hi[d] = node.split_val;
        std::vector<double> right_lo = box_lo;
        right_lo[d] = node.split_val;

        if (!verify_nn_tree_rec(net, spec, cert, node.left_child, box_lo, left_hi,
                                require_safe, visited, stats, min_oracle_lb)) {
            return false;
        }
        if (!verify_nn_tree_rec(net, spec, cert, node.right_child, right_lo, box_hi,
                                require_safe, visited, stats, min_oracle_lb)) {
            return false;
        }
        return true;
    }

    if (stats) stats->reason = "unknown NnNodeKind";
    return false;
}

} // namespace detail

// Independent Frozen Oracle for v19 SAFE / Lower-Bound Certificates.
inline bool verify_nn_safe_certificate(const ReluMlp& net,
                                       const NnSafetySpec& spec,
                                       const NnSafeCert& cert,
                                       bool require_safe = true,
                                       NnOracleStats* stats = nullptr,
                                       uint64_t min_samples = 2048) {
    if (stats) *stats = NnOracleStats{};
    if (!validate_mlp_and_spec(net, spec)) {
        if (stats) stats->reason = "invalid MLP or safety spec";
        return false;
    }
    if (cert.nodes.empty() || !std::isfinite(cert.global_min_lb)) {
        if (stats) stats->reason = "empty certificate or non-finite global_min_lb";
        return false;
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

    std::vector<uint8_t> visited(cert.nodes.size(), 0);
    double min_oracle_lb = std::numeric_limits<double>::infinity();
    if (!detail::verify_nn_tree_rec(net, spec, cert, cert.root_idx, root_lo, root_hi,
                                    require_safe, visited, stats, &min_oracle_lb)) {
        return false;
    }

    if (cert.global_min_lb > min_oracle_lb + 1e-11) {
        if (stats) stats->reason = "forged global_min_lb exceeds oracle leaf minimum";
        return false;
    }
    if (require_safe && (min_oracle_lb < 0.0 || cert.global_min_lb < 0.0)) {
        if (stats) stats->reason = "global_min_lb < 0 (not SAFE)";
        return false;
    }

    // Cross-check against >= 2048 adversarial corner + Halton + PGD samples.
    static constexpr std::array<uint64_t, 12> kPrimes = {
        2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37
    };
    double worst_sample = std::numeric_limits<double>::infinity();
    uint64_t sample_count = 0;

    auto check_sample = [&](const std::vector<double>& x) -> bool {
        const double m = eval_nn_margin(net, spec, x);
        if (!std::isfinite(m)) return false;
        worst_sample = std::min(worst_sample, m);
        ++sample_count;
        if (m < cert.global_min_lb - 1e-11) return false;
        if (require_safe && m < -1e-12) return false;
        return true;
    };

    // 1. Center point
    if (!check_sample(spec.x0)) {
        if (stats) {
            stats->samples_checked = sample_count;
            stats->worst_sample_margin = worst_sample;
            stats->reason = "center sample violated claimed lower bound";
        }
        return false;
    }

    // 2. Corners (up to 256 deterministic corners)
    const uint64_t num_corners = (d <= 8) ? (1ULL << d) : 256ULL;
    for (uint64_t mask = 0; mask < num_corners; ++mask) {
        std::vector<double> x(static_cast<std::size_t>(d), 0.0);
        for (int i = 0; i < d; ++i) {
            bool hi_bit = ((mask >> (i % 64)) & 1ULL) != 0ULL;
            if (d > 8) {
                hi_bit = (((mask * 2654435761ULL + static_cast<uint64_t>(i) * 40503ULL) >> 7) & 1ULL) != 0ULL;
            }
            x[static_cast<std::size_t>(i)] = hi_bit
                ? (spec.x0[static_cast<std::size_t>(i)] + spec.eps[static_cast<std::size_t>(i)])
                : (spec.x0[static_cast<std::size_t>(i)] - spec.eps[static_cast<std::size_t>(i)]);
        }
        if (!check_sample(x)) {
            if (stats) {
                stats->samples_checked = sample_count;
                stats->worst_sample_margin = worst_sample;
                stats->reason = "corner sample violated claimed lower bound";
            }
            return false;
        }
    }

    // 3. Adversarial Projected Gradient Descent (PGD) attacks (16 restarts x 20 steps = 320 samples)
    for (int restart = 0; restart < 16; ++restart) {
        std::vector<double> x(static_cast<std::size_t>(d), 0.0);
        for (int i = 0; i < d; ++i) {
            const double u = detail::halton_v8(static_cast<uint64_t>(restart + 1),
                                               kPrimes[static_cast<std::size_t>(i) % kPrimes.size()]);
            x[static_cast<std::size_t>(i)] =
                spec.x0[static_cast<std::size_t>(i)] + (2.0 * u - 1.0) * spec.eps[static_cast<std::size_t>(i)];
        }
        for (int step = 0; step < 20; ++step) {
            if (!check_sample(x)) {
                if (stats) {
                    stats->samples_checked = sample_count;
                    stats->worst_sample_margin = worst_sample;
                    stats->reason = "PGD adversarial sample violated claimed lower bound";
                }
                return false;
            }
            std::vector<double> g = detail::eval_nn_margin_grad(net, spec, x);
            const double lr = 0.25 / (1.0 + 0.1 * static_cast<double>(step));
            for (int i = 0; i < d; ++i) {
                const double sgn = (g[static_cast<std::size_t>(i)] > 0.0) ? 1.0
                                 : (g[static_cast<std::size_t>(i)] < 0.0) ? -1.0 : 0.0;
                double nx = x[static_cast<std::size_t>(i)] - lr * spec.eps[static_cast<std::size_t>(i)] * sgn;
                const double lo_i = spec.x0[static_cast<std::size_t>(i)] - spec.eps[static_cast<std::size_t>(i)];
                const double hi_i = spec.x0[static_cast<std::size_t>(i)] + spec.eps[static_cast<std::size_t>(i)];
                x[static_cast<std::size_t>(i)] = std::clamp(nx, lo_i, hi_i);
            }
        }
    }

    // 4. Fill remaining samples up to >= min_samples (2048+) with Halton low-discrepancy sequence
    uint64_t h_idx = 32;
    while (sample_count < min_samples) {
        std::vector<double> x(static_cast<std::size_t>(d), 0.0);
        for (int i = 0; i < d; ++i) {
            const double u = detail::halton_v8(h_idx, kPrimes[static_cast<std::size_t>(i) % kPrimes.size()]);
            x[static_cast<std::size_t>(i)] =
                spec.x0[static_cast<std::size_t>(i)] + (2.0 * u - 1.0) * spec.eps[static_cast<std::size_t>(i)];
        }
        ++h_idx;
        if (!check_sample(x)) {
            if (stats) {
                stats->samples_checked = sample_count;
                stats->worst_sample_margin = worst_sample;
                stats->reason = "Halton sample violated claimed lower bound";
            }
            return false;
        }
    }

    if (stats) {
        stats->ok = true;
        stats->samples_checked = sample_count;
        stats->oracle_min_lb = min_oracle_lb;
        stats->worst_sample_margin = worst_sample;
        stats->reason = "CROWN+BnB+PGD certified";
    }
    return true;
}

// Independent Frozen Oracle for v19 UNSAFE Counterexample Witness.
inline bool verify_nn_counterexample(const ReluMlp& net,
                                     const NnSafetySpec& spec,
                                     const NnCounterexampleCert& ce,
                                     NnOracleStats* stats = nullptr) {
    if (stats) *stats = NnOracleStats{};
    if (!validate_mlp_and_spec(net, spec)) {
        if (stats) stats->reason = "invalid MLP or safety spec";
        return false;
    }
    if (static_cast<int>(ce.x_star.size()) != net.input_dim) {
        if (stats) stats->reason = "counterexample dimension mismatch";
        return false;
    }
    for (int i = 0; i < net.input_dim; ++i) {
        const double xi = ce.x_star[static_cast<std::size_t>(i)];
        if (!std::isfinite(xi)) {
            if (stats) stats->reason = "non-finite counterexample coordinate";
            return false;
        }
        const double lo_i = spec.x0[static_cast<std::size_t>(i)] - spec.eps[static_cast<std::size_t>(i)];
        const double hi_i = spec.x0[static_cast<std::size_t>(i)] + spec.eps[static_cast<std::size_t>(i)];
        if (xi < lo_i - 1e-14 || xi > hi_i + 1e-14) {
            if (stats) stats->reason = "counterexample outside L-inf ball";
            return false;
        }
    }
    const double margin = eval_nn_margin(net, spec, ce.x_star);
    if (!std::isfinite(margin) || margin >= 0.0) {
        if (stats) {
            stats->worst_sample_margin = margin;
            stats->reason = "counterexample does not violate safety spec (margin >= 0)";
        }
        return false;
    }
    if (stats) {
        stats->ok = true;
        stats->samples_checked = 1;
        stats->worst_sample_margin = margin;
        stats->reason = "UNSAFE counterexample verified";
    }
    return true;
}

// ============================================================================
// Frozen v8.0.0 Oracle — Part 2:
// Certified Timed-Automata DBM Safety & WCET Oracle (v20)
// ============================================================================

struct DbmEntry {
    int64_t val = 0;
    bool strict = false; // false => <= val, true => < val
    bool is_inf = true;  // true => < +infinity

    static constexpr DbmEntry inf() { return DbmEntry{0, true, true}; }
    static constexpr DbmEntry le(int64_t v) { return DbmEntry{v, false, false}; }
    static constexpr DbmEntry lt(int64_t v) { return DbmEntry{v, true, false}; }
};

inline bool dbm_entry_less(const DbmEntry& a, const DbmEntry& b) {
    if (a.is_inf) return false;
    if (b.is_inf) return true;
    if (a.val != b.val) return a.val < b.val;
    return a.strict && !b.strict;
}

inline bool dbm_entry_leq(const DbmEntry& a, const DbmEntry& b) {
    return !dbm_entry_less(b, a);
}

inline DbmEntry dbm_entry_min(const DbmEntry& a, const DbmEntry& b) {
    return dbm_entry_less(a, b) ? a : b;
}

inline DbmEntry dbm_entry_add(const DbmEntry& a, const DbmEntry& b) {
    if (a.is_inf || b.is_inf) return DbmEntry::inf();
    __int128 s = static_cast<__int128>(a.val) + static_cast<__int128>(b.val);
    constexpr __int128 kLim = static_cast<__int128>(1) << 60;
    if (s > kLim) return DbmEntry::inf();
    if (s < -kLim) s = -kLim;
    return DbmEntry{static_cast<int64_t>(s), a.strict || b.strict, false};
}

// Clock constraint: c_ci - c_cj <=(or <) bound, where clock 0 is constant 0.
struct ClockConstraint {
    int ci = 0;
    int cj = 0;
    int64_t bound = 0;
    bool strict = false;
};

struct TimedEdge {
    int src = 0;
    int dst = 0;
    std::string label;
    std::vector<ClockConstraint> guards;
    std::vector<int> resets; // clock indices in 1..num_clocks reset to 0
};

struct TimedAutomaton {
    int num_locations = 0;
    int num_clocks = 0; // clocks 1..num_clocks; 0 is reference zero clock
    int initial_location = 0;
    std::vector<std::string> location_names;
    std::vector<bool> is_bad_location;
    std::vector<std::vector<ClockConstraint>> invariants;
    std::vector<TimedEdge> edges;
};

struct SymbolicZone {
    int location = 0;
    int dim = 0; // num_clocks + 1
    std::vector<DbmEntry> mat; // row-major dim * dim

    const DbmEntry& at(int i, int j) const {
        return mat[static_cast<std::size_t>(i) * static_cast<std::size_t>(dim) + static_cast<std::size_t>(j)];
    }
    DbmEntry& at(int i, int j) {
        return mat[static_cast<std::size_t>(i) * static_cast<std::size_t>(dim) + static_cast<std::size_t>(j)];
    }
};

struct TimedSafeCert {
    std::vector<SymbolicZone> zones;
};

struct TimedTraceStep {
    int64_t delay_num = 0; // exact rational delay = delay_num / delay_den >= 0
    int64_t delay_den = 1;
    int edge_idx = -1;     // -1 allowed only if final pure-delay step
};

struct TimedCounterexampleCert {
    std::vector<TimedTraceStep> steps;
};

struct TimedOracleStats {
    bool ok = false;
    uint64_t zones_checked = 0;
    uint64_t transitions_checked = 0;
    uint64_t trace_steps_checked = 0;
    double total_time_elapsed = 0.0;
    std::string reason;
};

namespace detail {

inline bool validate_timed_automaton(const TimedAutomaton& ta) {
    if (ta.num_locations <= 0 || ta.num_clocks <= 0) return false;
    if (ta.initial_location < 0 || ta.initial_location >= ta.num_locations) return false;
    if (static_cast<int>(ta.is_bad_location.size()) != ta.num_locations) return false;
    if (static_cast<int>(ta.invariants.size()) != ta.num_locations) return false;
    const int dim = ta.num_clocks + 1;
    auto valid_cc = [&](const ClockConstraint& cc) {
        return cc.ci >= 0 && cc.ci < dim && cc.cj >= 0 && cc.cj < dim;
    };
    for (const auto& inv : ta.invariants) {
        for (const auto& cc : inv) {
            if (!valid_cc(cc)) return false;
        }
    }
    for (const auto& e : ta.edges) {
        if (e.src < 0 || e.src >= ta.num_locations) return false;
        if (e.dst < 0 || e.dst >= ta.num_locations) return false;
        for (const auto& cc : e.guards) {
            if (!valid_cc(cc)) return false;
        }
        for (int r : e.resets) {
            if (r < 1 || r > ta.num_clocks) return false;
        }
    }
    return true;
}

inline bool oracle_dbm_canonicalize(SymbolicZone& z) {
    const int n = z.dim;
    for (int k = 0; k < n; ++k) {
        for (int i = 0; i < n; ++i) {
            if (z.at(i, k).is_inf) continue;
            for (int j = 0; j < n; ++j) {
                if (z.at(k, j).is_inf) continue;
                DbmEntry cand = dbm_entry_add(z.at(i, k), z.at(k, j));
                if (dbm_entry_less(cand, z.at(i, j))) {
                    z.at(i, j) = cand;
                }
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (dbm_entry_less(z.at(i, i), DbmEntry::le(0))) {
            return false; // empty zone (negative cycle)
        }
    }
    return true;
}

inline bool oracle_dbm_is_canonical_nonempty(const SymbolicZone& z, int expected_dim) {
    if (z.dim != expected_dim || static_cast<int>(z.mat.size()) != expected_dim * expected_dim) {
        return false;
    }
    for (int i = 0; i < z.dim; ++i) {
        const auto& d = z.at(i, i);
        if (d.is_inf || d.strict || d.val != 0) return false;
    }
    for (int k = 0; k < z.dim; ++k) {
        for (int i = 0; i < z.dim; ++i) {
            if (z.at(i, k).is_inf) continue;
            for (int j = 0; j < z.dim; ++j) {
                if (z.at(k, j).is_inf) continue;
                DbmEntry sum = dbm_entry_add(z.at(i, k), z.at(k, j));
                if (dbm_entry_less(sum, z.at(i, j))) return false; // not canonical
            }
        }
    }
    // Also verify all clocks >= 0 (c_0 - c_i <= 0).
    for (int i = 1; i < z.dim; ++i) {
        if (!dbm_entry_leq(z.at(0, i), DbmEntry::le(0))) return false;
    }
    return true;
}

inline bool oracle_dbm_subset(const SymbolicZone& a, const SymbolicZone& b) {
    if (a.location != b.location || a.dim != b.dim) return false;
    for (std::size_t idx = 0; idx < a.mat.size(); ++idx) {
        if (!dbm_entry_leq(a.mat[idx], b.mat[idx])) return false;
    }
    return true;
}

inline bool oracle_dbm_apply_constraints(SymbolicZone& z, const std::vector<ClockConstraint>& ccs) {
    for (const auto& cc : ccs) {
        DbmEntry b = cc.strict ? DbmEntry::lt(cc.bound) : DbmEntry::le(cc.bound);
        if (dbm_entry_less(b, z.at(cc.ci, cc.cj))) {
            z.at(cc.ci, cc.cj) = b;
        }
    }
    return oracle_dbm_canonicalize(z);
}

inline SymbolicZone oracle_dbm_up(const SymbolicZone& z) {
    SymbolicZone res = z;
    for (int i = 1; i < res.dim; ++i) {
        res.at(i, 0) = DbmEntry::inf();
    }
    return res;
}

inline void oracle_dbm_reset_clock(SymbolicZone& z, int r) {
    z.at(r, 0) = DbmEntry::le(0);
    z.at(0, r) = DbmEntry::le(0);
    for (int k = 1; k < z.dim; ++k) {
        if (k == r) continue;
        z.at(r, k) = z.at(0, k);
        z.at(k, r) = z.at(k, 0);
    }
}

inline bool oracle_covered_by_cert(const SymbolicZone& target, const TimedSafeCert& cert) {
    for (const auto& z : cert.zones) {
        if (z.location == target.location && oracle_dbm_subset(target, z)) {
            return true;
        }
    }
    return false;
}

struct ExactRat {
    __int128 num = 0;
    __int128 den = 1;
};

inline __int128 i128_gcd(__int128 a, __int128 b) {
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b != 0) {
        __int128 t = a % b;
        a = b;
        b = t;
    }
    return a == 0 ? 1 : a;
}

inline ExactRat rat_add(ExactRat a, ExactRat b) {
    __int128 num = a.num * b.den + b.num * a.den;
    __int128 den = a.den * b.den;
    __int128 g = i128_gcd(num, den);
    return {num / g, den / g};
}

inline bool check_cc_exact(const std::vector<ExactRat>& clocks, const ClockConstraint& cc) {
    // Check clocks[ci] - clocks[cj] <=(or <) bound
    const ExactRat& a = clocks[static_cast<std::size_t>(cc.ci)];
    const ExactRat& b = clocks[static_cast<std::size_t>(cc.cj)];
    const __int128 lhs = a.num * b.den - b.num * a.den;
    const __int128 rhs = static_cast<__int128>(cc.bound) * (a.den * b.den);
    return cc.strict ? (lhs < rhs) : (lhs <= rhs);
}

} // namespace detail

// Independent Frozen Oracle for v20 SAFE DBM Inductive-Invariant Certificates.
inline bool verify_timed_safe_certificate(const TimedAutomaton& ta,
                                          const TimedSafeCert& cert,
                                          TimedOracleStats* stats = nullptr) {
    if (stats) *stats = TimedOracleStats{};
    if (!detail::validate_timed_automaton(ta)) {
        if (stats) stats->reason = "invalid timed automaton";
        return false;
    }
    if (cert.zones.empty()) {
        if (stats) stats->reason = "empty DBM certificate";
        return false;
    }

    const int dim = ta.num_clocks + 1;

    // 1. Check every zone is canonical, non-empty, satisfies location invariant, and is NOT BAD.
    for (const auto& z : cert.zones) {
        if (z.location < 0 || z.location >= ta.num_locations) {
            if (stats) stats->reason = "zone has invalid location";
            return false;
        }
        if (ta.is_bad_location[static_cast<std::size_t>(z.location)]) {
            if (stats) stats->reason = "certificate contains a BAD location zone";
            return false;
        }
        if (!detail::oracle_dbm_is_canonical_nonempty(z, dim)) {
            if (stats) stats->reason = "zone is non-canonical or empty";
            return false;
        }
        // Check zone implies location invariant.
        for (const auto& cc : ta.invariants[static_cast<std::size_t>(z.location)]) {
            DbmEntry req = cc.strict ? DbmEntry::lt(cc.bound) : DbmEntry::le(cc.bound);
            if (!dbm_entry_leq(z.at(cc.ci, cc.cj), req)) {
                if (stats) stats->reason = "zone violates location invariant";
                return false;
            }
        }
        if (stats) stats->zones_checked++;
    }

    // 2. Initial state coverage: all clocks = 0 at initial_location, intersected with invariant.
    {
        SymbolicZone z0;
        z0.location = ta.initial_location;
        z0.dim = dim;
        z0.mat.assign(static_cast<std::size_t>(dim * dim), DbmEntry::le(0));
        if (detail::oracle_dbm_apply_constraints(z0, ta.invariants[static_cast<std::size_t>(ta.initial_location)])) {
            if (ta.is_bad_location[static_cast<std::size_t>(ta.initial_location)]) {
                if (stats) stats->reason = "initial location is BAD";
                return false;
            }
            if (!detail::oracle_covered_by_cert(z0, cert)) {
                if (stats) stats->reason = "initial zone not covered by certificate";
                return false;
            }
        }
    }

    // 3. Closure under time elapse (up + invariant) and all outgoing discrete edges.
    for (const auto& z : cert.zones) {
        // 3a. Time elapse closure
        SymbolicZone z_up = detail::oracle_dbm_up(z);
        if (detail::oracle_dbm_apply_constraints(z_up, ta.invariants[static_cast<std::size_t>(z.location)])) {
            if (!detail::oracle_covered_by_cert(z_up, cert)) {
                if (stats) stats->reason = "certificate not closed under time elapse (up)";
                return false;
            }
        }

        // 3b. Discrete edge closure
        for (const auto& e : ta.edges) {
            if (e.src != z.location) continue;
            SymbolicZone z_next = z;
            if (!detail::oracle_dbm_apply_constraints(z_next, e.guards)) {
                continue; // guard unsatisfiable on this zone
            }
            for (int r : e.resets) {
                detail::oracle_dbm_reset_clock(z_next, r);
            }
            z_next.location = e.dst;
            if (!detail::oracle_dbm_apply_constraints(z_next, ta.invariants[static_cast<std::size_t>(e.dst)])) {
                continue; // target invariant unsatisfiable
            }
            if (stats) stats->transitions_checked++;
            if (ta.is_bad_location[static_cast<std::size_t>(e.dst)]) {
                if (stats) stats->reason = "reachable transition enters BAD location";
                return false;
            }
            if (!detail::oracle_covered_by_cert(z_next, cert)) {
                if (stats) stats->reason = "certificate not closed under discrete edge transition";
                return false;
            }
        }
    }

    if (stats) {
        stats->ok = true;
        stats->reason = "DBM inductive invariant certified";
    }
    return true;
}

// Independent Frozen Oracle for v20 UNSAFE Timed Counterexample Trace.
inline bool verify_timed_counterexample(const TimedAutomaton& ta,
                                        const TimedCounterexampleCert& ce,
                                        TimedOracleStats* stats = nullptr) {
    if (stats) *stats = TimedOracleStats{};
    if (!detail::validate_timed_automaton(ta)) {
        if (stats) stats->reason = "invalid timed automaton";
        return false;
    }

    const int dim = ta.num_clocks + 1;
    std::vector<detail::ExactRat> clocks(static_cast<std::size_t>(dim), {0, 1});
    int loc = ta.initial_location;
    detail::ExactRat total_time{0, 1};

    // Initial invariant check at t = 0
    for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
        if (!detail::check_cc_exact(clocks, cc)) {
            if (stats) stats->reason = "initial location invariant violated at t=0";
            return false;
        }
    }

    for (std::size_t s = 0; s < ce.steps.size(); ++s) {
        const auto& st = ce.steps[s];
        if (st.delay_den <= 0 || st.delay_num < 0) {
            if (stats) stats->reason = "invalid negative delay or non-positive denominator";
            return false;
        }
        detail::ExactRat d{st.delay_num, st.delay_den};
        for (int i = 1; i < dim; ++i) {
            clocks[static_cast<std::size_t>(i)] = detail::rat_add(clocks[static_cast<std::size_t>(i)], d);
        }
        total_time = detail::rat_add(total_time, d);

        // Invariant must hold after delay (and by convexity throughout [t, t+d]).
        for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
            if (!detail::check_cc_exact(clocks, cc)) {
                if (stats) stats->reason = "location invariant violated during delay";
                return false;
            }
        }

        if (st.edge_idx < 0) {
            if (s + 1 != ce.steps.size()) {
                if (stats) stats->reason = "missing edge_idx on non-final trace step";
                return false;
            }
        } else {
            if (st.edge_idx >= static_cast<int>(ta.edges.size())) {
                if (stats) stats->reason = "edge_idx out of bounds";
                return false;
            }
            const auto& e = ta.edges[static_cast<std::size_t>(st.edge_idx)];
            if (e.src != loc) {
                if (stats) stats->reason = "edge src location mismatch";
                return false;
            }
            for (const auto& g : e.guards) {
                if (!detail::check_cc_exact(clocks, g)) {
                    if (stats) stats->reason = "edge guard violated";
                    return false;
                }
            }
            for (int r : e.resets) {
                clocks[static_cast<std::size_t>(r)] = {0, 1};
            }
            loc = e.dst;
            for (const auto& cc : ta.invariants[static_cast<std::size_t>(loc)]) {
                if (!detail::check_cc_exact(clocks, cc)) {
                    if (stats) stats->reason = "target location invariant violated after transition";
                    return false;
                }
            }
        }
        if (stats) stats->trace_steps_checked++;
    }

    if (!ta.is_bad_location[static_cast<std::size_t>(loc)]) {
        if (stats) stats->reason = "counterexample trace did not reach a BAD location";
        return false;
    }

    if (stats) {
        stats->ok = true;
        stats->total_time_elapsed =
            static_cast<double>(total_time.num) / static_cast<double>(total_time.den);
        stats->reason = "UNSAFE timed counterexample verified (zero clock drift)";
    }
    return true;
}

} // namespace northstar::oracle
