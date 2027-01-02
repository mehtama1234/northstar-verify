#pragma once

#include <algorithm>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// Frozen v9.0.0 Oracle — Directed-Rounding FP64 Primitives
// ============================================================================

struct RoundingGuardV9 {
    int prev_mode = FE_TONEAREST;
    explicit RoundingGuardV9(int mode) {
        prev_mode = std::fegetround();
        std::fesetround(mode);
    }
    ~RoundingGuardV9() { std::fesetround(prev_mode); }
    RoundingGuardV9(const RoundingGuardV9&) = delete;
    RoundingGuardV9& operator=(const RoundingGuardV9&) = delete;
};

inline double v9_add_down(double a, double b) {
    RoundingGuardV9 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double v9_add_up(double a, double b) {
    RoundingGuardV9 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va + vb;
    return r;
}

inline double v9_sub_down(double a, double b) {
    RoundingGuardV9 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double v9_sub_up(double a, double b) {
    RoundingGuardV9 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va - vb;
    return r;
}

inline double v9_mul_down(double a, double b) {
    RoundingGuardV9 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double v9_mul_up(double a, double b) {
    RoundingGuardV9 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va * vb;
    return r;
}

inline double v9_div_down(double a, double b) {
    RoundingGuardV9 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double v9_div_up(double a, double b) {
    RoundingGuardV9 g(FE_UPWARD);
    volatile double va = a;
    volatile double vb = b;
    volatile double r = va / vb;
    return r;
}

inline double v9_sqrt_down(double a) {
    RoundingGuardV9 g(FE_DOWNWARD);
    volatile double va = a;
    volatile double r = std::sqrt(static_cast<double>(va));
    return r;
}

inline double v9_sqrt_up(double a) {
    RoundingGuardV9 g(FE_UPWARD);
    volatile double va = a;
    volatile double r = std::sqrt(static_cast<double>(va));
    return r;
}

struct IntervalV9 {
    double lo = 0.0;
    double hi = 0.0;
};

inline IntervalV9 iv9_add(IntervalV9 a, IntervalV9 b) {
    return {v9_add_down(a.lo, b.lo), v9_add_up(a.hi, b.hi)};
}

inline IntervalV9 iv9_sub(IntervalV9 a, IntervalV9 b) {
    return {v9_sub_down(a.lo, b.hi), v9_sub_up(a.hi, b.lo)};
}

inline IntervalV9 iv9_mul(IntervalV9 a, IntervalV9 b) {
    const double p1_lo = v9_mul_down(a.lo, b.lo);
    const double p2_lo = v9_mul_down(a.lo, b.hi);
    const double p3_lo = v9_mul_down(a.hi, b.lo);
    const double p4_lo = v9_mul_down(a.hi, b.hi);
    const double lo = std::min({p1_lo, p2_lo, p3_lo, p4_lo});

    const double p1_hi = v9_mul_up(a.lo, b.lo);
    const double p2_hi = v9_mul_up(a.lo, b.hi);
    const double p3_hi = v9_mul_up(a.hi, b.lo);
    const double p4_hi = v9_mul_up(a.hi, b.hi);
    const double hi = std::max({p1_hi, p2_hi, p3_hi, p4_hi});
    return {lo, hi};
}

inline IntervalV9 iv9_div_pos(IntervalV9 a, IntervalV9 b_pos) {
    // Assumes b_pos.lo > 0.0.
    const double q1_lo = v9_div_down(a.lo, b_pos.lo);
    const double q2_lo = v9_div_down(a.lo, b_pos.hi);
    const double q3_lo = v9_div_down(a.hi, b_pos.lo);
    const double q4_lo = v9_div_down(a.hi, b_pos.hi);
    const double lo = std::min({q1_lo, q2_lo, q3_lo, q4_lo});

    const double q1_hi = v9_div_up(a.lo, b_pos.lo);
    const double q2_hi = v9_div_up(a.lo, b_pos.hi);
    const double q3_hi = v9_div_up(a.hi, b_pos.lo);
    const double q4_hi = v9_div_up(a.hi, b_pos.hi);
    const double hi = std::max({q1_hi, q2_hi, q3_hi, q4_hi});
    return {lo, hi};
}

// ============================================================================
// Frozen v9.0.0 Oracle — Part 1:
// Certified Polynomial Sum-of-Squares (SOS) Lyapunov / Control-Barrier Oracle
// ============================================================================

struct PolyTerm {
    std::vector<int> exp;
    double coeff = 0.0;
};

struct Polynomial {
    int num_vars = 0;
    std::vector<PolyTerm> terms;
};

struct GramCertificate {
    std::vector<std::vector<int>> basis; // d monomials, each length num_vars
    std::vector<double> Q;               // d * d row-major symmetric PD matrix
};

enum class SosProofKind {
    LYAPUNOV_STABILITY = 0,
    BARRIER_INVARIANCE = 1,
    UNSTABLE_WITNESS = 2
};

struct SosProblem {
    int num_vars = 0;
    std::vector<Polynomial> vector_field; // dot{x}_i = f_i(x)
    bool is_barrier = false;
    Polynomial barrier_h;
    double barrier_alpha = 0.0;
    bool has_region = false;
    Polynomial region_g; // region g(x) >= 0
};

struct SosCertificate {
    SosProofKind kind = SosProofKind::LYAPUNOV_STABILITY;
    Polynomial lyapunov_V;
    GramCertificate gram_V;
    GramCertificate gram_D;
    bool has_multiplier = false;
    GramCertificate gram_S;
    double unstable_lambda = 0.0;
    std::vector<double> unstable_eigvec;
};

struct SosOracleReport {
    bool ok = false;
    double min_cholesky_pivot = 0.0;
    double max_poly_identity_err = 0.0;
    double max_symmetry_err = 0.0;
    double unstable_eigen_residual = 0.0;
    std::string reason;
};

namespace sos_detail {

using PolyMap = std::map<std::vector<int>, double>;

inline bool canonicalize_poly(const Polynomial& p, int expected_vars, PolyMap& out, std::string& reason) {
    out.clear();
    if (expected_vars <= 0 || p.num_vars != expected_vars) {
        reason = "polynomial num_vars mismatch";
        return false;
    }
    for (const auto& t : p.terms) {
        if (static_cast<int>(t.exp.size()) != expected_vars) {
            reason = "polynomial term exponent length mismatch";
            return false;
        }
        if (!std::isfinite(t.coeff)) {
            reason = "non-finite polynomial coefficient";
            return false;
        }
        for (int e : t.exp) {
            if (e < 0) {
                reason = "negative polynomial exponent";
                return false;
            }
        }
        out[t.exp] += t.coeff;
    }
    return true;
}

inline PolyMap poly_add(const PolyMap& a, const PolyMap& b, double scale_b = 1.0) {
    PolyMap r = a;
    for (const auto& [exp, c] : b) {
        r[exp] += scale_b * c;
    }
    return r;
}

inline PolyMap poly_mul(const PolyMap& a, const PolyMap& b, int num_vars) {
    PolyMap r;
    std::vector<int> exp(static_cast<std::size_t>(num_vars), 0);
    for (const auto& [ea, ca] : a) {
        if (ca == 0.0) continue;
        for (const auto& [eb, cb] : b) {
            if (cb == 0.0) continue;
            for (int k = 0; k < num_vars; ++k) {
                exp[static_cast<std::size_t>(k)] =
                    ea[static_cast<std::size_t>(k)] + eb[static_cast<std::size_t>(k)];
            }
            r[exp] += ca * cb;
        }
    }
    return r;
}

inline PolyMap poly_partial_deriv(const PolyMap& p, int var_idx) {
    PolyMap r;
    for (const auto& [exp, c] : p) {
        const int e = exp[static_cast<std::size_t>(var_idx)];
        if (e <= 0 || c == 0.0) continue;
        std::vector<int> ne = exp;
        ne[static_cast<std::size_t>(var_idx)] = e - 1;
        r[ne] += c * static_cast<double>(e);
    }
    return r;
}

inline PolyMap poly_lie_deriv(const PolyMap& V, const std::vector<PolyMap>& f, int num_vars) {
    PolyMap total;
    for (int i = 0; i < num_vars; ++i) {
        PolyMap dV = poly_partial_deriv(V, i);
        PolyMap prod = poly_mul(dV, f[static_cast<std::size_t>(i)], num_vars);
        total = poly_add(total, prod, 1.0);
    }
    return total;
}

inline double poly_inf_diff(const PolyMap& a, const PolyMap& b) {
    double max_err = 0.0;
    for (const auto& [exp, ca] : a) {
        auto it = b.find(exp);
        const double cb = (it != b.end()) ? it->second : 0.0;
        const double diff = std::fabs(ca - cb);
        if (!std::isfinite(diff)) return std::numeric_limits<double>::infinity();
        max_err = std::max(max_err, diff);
    }
    for (const auto& [exp, cb] : b) {
        if (a.find(exp) == a.end()) {
            const double diff = std::fabs(cb);
            if (!std::isfinite(diff)) return std::numeric_limits<double>::infinity();
            max_err = std::max(max_err, diff);
        }
    }
    return max_err;
}

inline bool verify_gram_pd_and_expand(const GramCertificate& gram,
                                      int num_vars,
                                      PolyMap& out_poly,
                                      double& out_min_pivot,
                                      double& out_sym_err,
                                      std::string& reason) {
    out_poly.clear();
    out_min_pivot = 0.0;
    out_sym_err = 0.0;

    const int d = static_cast<int>(gram.basis.size());
    if (d <= 0 || gram.Q.size() != static_cast<std::size_t>(d) * static_cast<std::size_t>(d)) {
        reason = "invalid Gram matrix dimensions";
        return false;
    }

    for (int i = 0; i < d; ++i) {
        if (static_cast<int>(gram.basis[static_cast<std::size_t>(i)].size()) != num_vars) {
            reason = "monomial basis exponent length mismatch";
            return false;
        }
        for (int e : gram.basis[static_cast<std::size_t>(i)]) {
            if (e < 0) {
                reason = "negative exponent in monomial basis";
                return false;
            }
        }
    }

    std::vector<double> Qsym(static_cast<std::size_t>(d) * static_cast<std::size_t>(d), 0.0);
    for (int i = 0; i < d; ++i) {
        for (int j = 0; j < d; ++j) {
            const double qij = gram.Q[static_cast<std::size_t>(i * d + j)];
            const double qji = gram.Q[static_cast<std::size_t>(j * d + i)];
            if (!std::isfinite(qij) || !std::isfinite(qji)) {
                reason = "non-finite entry in Gram matrix";
                return false;
            }
            const double serr = std::fabs(qij - qji);
            out_sym_err = std::max(out_sym_err, serr);
            if (serr > 1e-12) {
                reason = "Gram matrix is not symmetric within 1e-12";
                return false;
            }
            Qsym[static_cast<std::size_t>(i * d + j)] = 0.5 * (qij + qji);
        }
    }

    // Rigorous outward-rounded interval Cholesky: Qsym = L * L^T with all L_ii.lo > 0.
    std::vector<IntervalV9> L(static_cast<std::size_t>(d) * static_cast<std::size_t>(d), {0.0, 0.0});
    double min_piv = std::numeric_limits<double>::infinity();

    for (int j = 0; j < d; ++j) {
        double sum_sq_hi = 0.0;
        double sum_sq_lo = 0.0;
        for (int k = 0; k < j; ++k) {
            const IntervalV9 ljk = L[static_cast<std::size_t>(j * d + k)];
            const double max_abs = std::max(std::fabs(ljk.lo), std::fabs(ljk.hi));
            const double min_abs = (ljk.lo <= 0.0 && ljk.hi >= 0.0)
                                       ? 0.0
                                       : std::min(std::fabs(ljk.lo), std::fabs(ljk.hi));
            sum_sq_hi = v9_add_up(sum_sq_hi, v9_mul_up(max_abs, max_abs));
            sum_sq_lo = v9_add_down(sum_sq_lo, v9_mul_down(min_abs, min_abs));
        }
        const double qjj = Qsym[static_cast<std::size_t>(j * d + j)];
        const double diag_lo = v9_sub_down(qjj, sum_sq_hi);
        const double diag_hi = v9_sub_up(qjj, sum_sq_lo);
        if (!std::isfinite(diag_lo) || !std::isfinite(diag_hi) || diag_lo <= 1e-12) {
            reason = "Gram matrix failed outward-rounded Cholesky PD check (non-positive pivot)";
            return false;
        }
        const double ljj_lo = v9_sqrt_down(diag_lo);
        const double ljj_hi = v9_sqrt_up(diag_hi);
        if (!std::isfinite(ljj_lo) || !std::isfinite(ljj_hi) || ljj_lo <= 0.0) {
            reason = "Gram matrix Cholesky pivot underflow";
            return false;
        }
        L[static_cast<std::size_t>(j * d + j)] = {ljj_lo, ljj_hi};
        min_piv = std::min(min_piv, ljj_lo);

        for (int i = j + 1; i < d; ++i) {
            IntervalV9 dot{0.0, 0.0};
            for (int k = 0; k < j; ++k) {
                dot = iv9_add(dot, iv9_mul(L[static_cast<std::size_t>(i * d + k)],
                                           L[static_cast<std::size_t>(j * d + k)]));
            }
            const double qij = Qsym[static_cast<std::size_t>(i * d + j)];
            const IntervalV9 num = iv9_sub({qij, qij}, dot);
            const IntervalV9 lij = iv9_div_pos(num, {ljj_lo, ljj_hi});
            if (!std::isfinite(lij.lo) || !std::isfinite(lij.hi)) {
                reason = "non-finite interval entry during Cholesky factorization";
                return false;
            }
            L[static_cast<std::size_t>(i * d + j)] = lij;
        }
    }

    out_min_pivot = min_piv;

    // Independently expand m(x)^T Q m(x).
    std::vector<int> exp(static_cast<std::size_t>(num_vars), 0);
    for (int i = 0; i < d; ++i) {
        for (int j = 0; j < d; ++j) {
            const double qij = Qsym[static_cast<std::size_t>(i * d + j)];
            if (qij == 0.0) continue;
            for (int k = 0; k < num_vars; ++k) {
                exp[static_cast<std::size_t>(k)] =
                    gram.basis[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] +
                    gram.basis[static_cast<std::size_t>(j)][static_cast<std::size_t>(k)];
            }
            out_poly[exp] += qij;
        }
    }
    return true;
}

} // namespace sos_detail

inline SosOracleReport verify_sos_certificate(const SosProblem& prob, const SosCertificate& cert) {
    SosOracleReport rep;
    if (prob.num_vars <= 0 || static_cast<int>(prob.vector_field.size()) != prob.num_vars) {
        rep.reason = "invalid SosProblem vector field dimensions";
        return rep;
    }

    std::vector<sos_detail::PolyMap> f_maps(static_cast<std::size_t>(prob.num_vars));
    for (int i = 0; i < prob.num_vars; ++i) {
        if (!sos_detail::canonicalize_poly(prob.vector_field[static_cast<std::size_t>(i)],
                                           prob.num_vars,
                                           f_maps[static_cast<std::size_t>(i)],
                                           rep.reason)) {
            return rep;
        }
    }

    sos_detail::PolyMap g_map;
    if (prob.has_region) {
        if (!sos_detail::canonicalize_poly(prob.region_g, prob.num_vars, g_map, rep.reason)) {
            return rep;
        }
    }

    // Mode 3: Certified Linearization Instability Witness (Hartman-Grobman / Lyapunov Indirect Method)
    if (cert.kind == SosProofKind::UNSTABLE_WITNESS) {
        if (prob.is_barrier) {
            rep.reason = "UNSTABLE_WITNESS not applicable to barrier invariance problem";
            return rep;
        }
        const int n = prob.num_vars;
        if (!std::isfinite(cert.unstable_lambda) || cert.unstable_lambda <= 1e-9 ||
            static_cast<int>(cert.unstable_eigvec.size()) != n) {
            rep.reason = "invalid unstable eigenvalue/eigenvector witness";
            return rep;
        }

        // Verify f(0) == 0 and extract exact Jacobian J = Df(0) from linear terms.
        std::vector<int> zero_exp(static_cast<std::size_t>(n), 0);
        std::vector<double> J(static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0.0);
        for (int i = 0; i < n; ++i) {
            const auto& fi = f_maps[static_cast<std::size_t>(i)];
            auto it0 = fi.find(zero_exp);
            if (it0 != fi.end() && std::fabs(it0->second) > 1e-12) {
                rep.reason = "origin is not an equilibrium (f(0) != 0)";
                return rep;
            }
            for (int j = 0; j < n; ++j) {
                std::vector<int> unit_exp(static_cast<std::size_t>(n), 0);
                unit_exp[static_cast<std::size_t>(j)] = 1;
                auto it1 = fi.find(unit_exp);
                J[static_cast<std::size_t>(i * n + j)] = (it1 != fi.end()) ? it1->second : 0.0;
            }
        }

        double norm2_sq = 0.0;
        for (double v : cert.unstable_eigvec) {
            if (!std::isfinite(v)) {
                rep.reason = "non-finite entry in unstable eigenvector";
                return rep;
            }
            norm2_sq += v * v;
        }
        if (std::sqrt(norm2_sq) < 0.5) {
            rep.reason = "unstable eigenvector norm too small";
            return rep;
        }

        double max_res = 0.0;
        for (int i = 0; i < n; ++i) {
            double jv = 0.0;
            for (int j = 0; j < n; ++j) {
                jv += J[static_cast<std::size_t>(i * n + j)] * cert.unstable_eigvec[static_cast<std::size_t>(j)];
            }
            const double res = std::fabs(jv - cert.unstable_lambda * cert.unstable_eigvec[static_cast<std::size_t>(i)]);
            max_res = std::max(max_res, res);
        }
        rep.unstable_eigen_residual = max_res;
        if (max_res >= 1e-11) {
            rep.reason = "unstable eigenpair residual >= 1e-11";
            return rep;
        }
        rep.ok = true;
        rep.reason = "certified unstable equilibrium via Jacobian eigenpair (lambda > 0)";
        return rep;
    }

    // Optional S-procedure multiplier s(x) = m_S(x)^T Q_S m_S(x) >= 0.
    double min_piv = std::numeric_limits<double>::infinity();
    double max_sym = 0.0;
    sos_detail::PolyMap s_map;
    if (cert.has_multiplier) {
        if (!prob.has_region) {
            rep.reason = "S-procedure multiplier supplied for problem without region g(x)";
            return rep;
        }
        double piv_s = 0.0, sym_s = 0.0;
        if (!sos_detail::verify_gram_pd_and_expand(cert.gram_S, prob.num_vars, s_map, piv_s, sym_s, rep.reason)) {
            return rep;
        }
        min_piv = std::min(min_piv, piv_s);
        max_sym = std::max(max_sym, sym_s);
    }

    // Mode 1: Global / Regional SOS Lyapunov Stability
    if (cert.kind == SosProofKind::LYAPUNOV_STABILITY) {
        if (prob.is_barrier) {
            rep.reason = "LYAPUNOV_STABILITY certificate supplied for barrier problem";
            return rep;
        }
        sos_detail::PolyMap V_map;
        if (!sos_detail::canonicalize_poly(cert.lyapunov_V, prob.num_vars, V_map, rep.reason)) {
            return rep;
        }
        // Check V(0) == 0.
        std::vector<int> zero_exp(static_cast<std::size_t>(prob.num_vars), 0);
        auto it0 = V_map.find(zero_exp);
        if (it0 != V_map.end() && std::fabs(it0->second) > 1e-12) {
            rep.reason = "Lyapunov candidate does not vanish at origin (V(0) != 0)";
            return rep;
        }

        // Verify Q_V > 0 and V(x) == m_V^T Q_V m_V.
        sos_detail::PolyMap V_gram_map;
        double piv_v = 0.0, sym_v = 0.0;
        if (!sos_detail::verify_gram_pd_and_expand(cert.gram_V, prob.num_vars, V_gram_map, piv_v, sym_v, rep.reason)) {
            return rep;
        }
        min_piv = std::min(min_piv, piv_v);
        max_sym = std::max(max_sym, sym_v);

        const double err_V = sos_detail::poly_inf_diff(V_map, V_gram_map);
        if (err_V >= 1e-11) {
            rep.max_poly_identity_err = err_V;
            rep.reason = "V(x) polynomial identity mismatch (>= 1e-11)";
            return rep;
        }

        // Independently compute dot{V}(x) = grad(V) . f(x).
        sos_detail::PolyMap Vdot = sos_detail::poly_lie_deriv(V_map, f_maps, prob.num_vars);
        sos_detail::PolyMap target;
        for (const auto& [exp, c] : Vdot) {
            target[exp] = -c;
        }
        if (cert.has_multiplier) {
            sos_detail::PolyMap sg = sos_detail::poly_mul(s_map, g_map, prob.num_vars);
            target = sos_detail::poly_add(target, sg, -1.0);
        }

        // Verify Q_D > 0 and target == m_D^T Q_D m_D.
        sos_detail::PolyMap D_gram_map;
        double piv_d = 0.0, sym_d = 0.0;
        if (!sos_detail::verify_gram_pd_and_expand(cert.gram_D, prob.num_vars, D_gram_map, piv_d, sym_d, rep.reason)) {
            return rep;
        }
        min_piv = std::min(min_piv, piv_d);
        max_sym = std::max(max_sym, sym_d);

        const double err_D = sos_detail::poly_inf_diff(target, D_gram_map);
        rep.min_cholesky_pivot = min_piv;
        rep.max_symmetry_err = max_sym;
        rep.max_poly_identity_err = std::max(err_V, err_D);
        if (err_D >= 1e-11) {
            rep.reason = "-V_dot(x) - s(x)g(x) polynomial identity mismatch (>= 1e-11)";
            return rep;
        }

        rep.ok = true;
        rep.reason = "certified SOS Lyapunov stability (Q_V > 0, Q_D > 0, identity < 1e-11)";
        return rep;
    }

    // Mode 2: Control Barrier Function (CBF) Forward Invariance
    if (cert.kind == SosProofKind::BARRIER_INVARIANCE) {
        if (!prob.is_barrier || !std::isfinite(prob.barrier_alpha) || prob.barrier_alpha <= 0.0) {
            rep.reason = "invalid barrier problem specification";
            return rep;
        }
        sos_detail::PolyMap h_map;
        if (!sos_detail::canonicalize_poly(prob.barrier_h, prob.num_vars, h_map, rep.reason)) {
            return rep;
        }

        sos_detail::PolyMap hdot = sos_detail::poly_lie_deriv(h_map, f_maps, prob.num_vars);
        sos_detail::PolyMap target = sos_detail::poly_add(hdot, h_map, prob.barrier_alpha);
        if (cert.has_multiplier) {
            sos_detail::PolyMap sg = sos_detail::poly_mul(s_map, g_map, prob.num_vars);
            target = sos_detail::poly_add(target, sg, -1.0);
        }

        sos_detail::PolyMap D_gram_map;
        double piv_d = 0.0, sym_d = 0.0;
        if (!sos_detail::verify_gram_pd_and_expand(cert.gram_D, prob.num_vars, D_gram_map, piv_d, sym_d, rep.reason)) {
            return rep;
        }
        min_piv = std::min(min_piv, piv_d);
        max_sym = std::max(max_sym, sym_d);

        const double err_D = sos_detail::poly_inf_diff(target, D_gram_map);
        rep.min_cholesky_pivot = min_piv;
        rep.max_symmetry_err = max_sym;
        rep.max_poly_identity_err = err_D;
        if (err_D >= 1e-11) {
            rep.reason = "h_dot(x) + alpha*h(x) - s(x)g(x) polynomial identity mismatch (>= 1e-11)";
            return rep;
        }

        rep.ok = true;
        rep.reason = "certified SOS Control-Barrier forward invariance (Q_D > 0, identity < 1e-11)";
        return rep;
    }

    rep.reason = "unknown SosProofKind";
    return rep;
}

// ============================================================================
// Frozen v9.0.0 Oracle — Part 2:
// Certified DTMC Exact PCTL Reachability & MTTF Reliability Oracle
// ============================================================================

struct DtmcModel {
    int num_states = 0;
    int init_state = 0;
    std::vector<double> P;                 // num_states * num_states row-major
    std::vector<int> fail_states;          // absorbing fail states
    std::vector<int> safe_absorbing_states; // optional absorbing safe states
    uint64_t horizon = 0;                  // 0 = unbounded P(<> fail), >0 = bounded P(<>^{<=H} fail)
    double pctl_threshold = 0.0;           // SLA threshold theta: SATISFIED iff P <= theta
};

enum class PctlVerdict {
    SATISFIED = 0,
    VIOLATED = 1
};

struct DtmcCertificate {
    PctlVerdict verdict = PctlVerdict::SATISFIED;
    std::vector<int> transient_states;
    std::vector<double> reach_x; // solution to (I - P_T) x = b
    std::vector<double> mttf_m;  // solution to (I - P_T) m = 1
    double p_point = 0.0;
    double p_lo = 0.0;
    double p_hi = 0.0;
    double mttf_init = 0.0;
};

struct DtmcOracleReport {
    bool ok = false;
    double max_row_sum_err = 0.0;
    double reach_residual_inf = 0.0;
    double mttf_residual_inf = 0.0;
    double certified_error_radius = 0.0;
    double interval_width = 0.0;
    std::string reason;
};

namespace dtmc_detail {

inline void matmul_nonneg_interval(const std::vector<double>& A_lo,
                                   const std::vector<double>& A_hi,
                                   const std::vector<double>& B_lo,
                                   const std::vector<double>& B_hi,
                                   int n,
                                   std::vector<double>& C_lo,
                                   std::vector<double>& C_hi) {
    C_lo.assign(static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0.0);
    C_hi.assign(static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            double slo = 0.0;
            double shi = 0.0;
            for (int k = 0; k < n; ++k) {
                const std::size_t ik = static_cast<std::size_t>(i * n + k);
                const std::size_t kj = static_cast<std::size_t>(k * n + j);
                slo = v9_add_down(slo, v9_mul_down(A_lo[ik], B_lo[kj]));
                shi = v9_add_up(shi, v9_mul_up(A_hi[ik], B_hi[kj]));
            }
            const std::size_t ij = static_cast<std::size_t>(i * n + j);
            C_lo[ij] = std::clamp(slo, 0.0, 1.0);
            C_hi[ij] = std::clamp(shi, 0.0, 1.0);
        }
    }
}

inline void matpow_nonneg_interval(const std::vector<double>& P,
                                   int n,
                                   uint64_t exp,
                                   std::vector<double>& out_lo,
                                   std::vector<double>& out_hi) {
    const std::size_t nn = static_cast<std::size_t>(n) * static_cast<std::size_t>(n);
    out_lo.assign(nn, 0.0);
    out_hi.assign(nn, 0.0);
    for (int i = 0; i < n; ++i) {
        out_lo[static_cast<std::size_t>(i * n + i)] = 1.0;
        out_hi[static_cast<std::size_t>(i * n + i)] = 1.0;
    }
    std::vector<double> base_lo = P;
    std::vector<double> base_hi = P;
    std::vector<double> tmp_lo, tmp_hi;

    uint64_t e = exp;
    while (e > 0) {
        if (e & 1ULL) {
            matmul_nonneg_interval(out_lo, out_hi, base_lo, base_hi, n, tmp_lo, tmp_hi);
            out_lo.swap(tmp_lo);
            out_hi.swap(tmp_hi);
        }
        e >>= 1ULL;
        if (e > 0) {
            matmul_nonneg_interval(base_lo, base_hi, base_lo, base_hi, n, tmp_lo, tmp_hi);
            base_lo.swap(tmp_lo);
            base_hi.swap(tmp_hi);
        }
    }
}

} // namespace dtmc_detail

inline DtmcOracleReport verify_dtmc_pctl_certificate(const DtmcModel& model, const DtmcCertificate& cert) {
    DtmcOracleReport rep;
    const int n = model.num_states;
    if (n < 2 || model.init_state < 0 || model.init_state >= n ||
        model.P.size() != static_cast<std::size_t>(n) * static_cast<std::size_t>(n)) {
        rep.reason = "invalid DTMC dimensions or initial state";
        return rep;
    }
    if (!std::isfinite(model.pctl_threshold) || model.pctl_threshold < 0.0 || model.pctl_threshold > 1.0) {
        rep.reason = "invalid PCTL threshold";
        return rep;
    }
    if (model.fail_states.empty()) {
        rep.reason = "DTMC must specify at least one fail state";
        return rep;
    }

    // 1. Independently verify stochastic matrix rows: P_ij >= 0, |sum_j P_ij - 1| < 1e-13.
    double max_row_err = 0.0;
    for (int i = 0; i < n; ++i) {
        double row_sum = 0.0;
        for (int j = 0; j < n; ++j) {
            const double pij = model.P[static_cast<std::size_t>(i * n + j)];
            if (!std::isfinite(pij) || pij < 0.0 || pij > 1.0) {
                rep.reason = "DTMC transition probability out of [0, 1] or non-finite";
                return rep;
            }
            row_sum += pij;
        }
        const double rerr = std::fabs(row_sum - 1.0);
        max_row_err = std::max(max_row_err, rerr);
        if (rerr >= 1e-13) {
            rep.max_row_sum_err = max_row_err;
            rep.reason = "DTMC row sum violates stochasticity (>= 1e-13)";
            return rep;
        }
    }
    rep.max_row_sum_err = max_row_err;

    // 2. Classify fail, safe-absorbing, and transient states.
    std::vector<uint8_t> is_fail(static_cast<std::size_t>(n), 0);
    std::vector<uint8_t> is_safe_abs(static_cast<std::size_t>(n), 0);
    for (int f : model.fail_states) {
        if (f < 0 || f >= n || is_fail[static_cast<std::size_t>(f)]) {
            rep.reason = "invalid or duplicate fail state";
            return rep;
        }
        if (std::fabs(model.P[static_cast<std::size_t>(f * n + f)] - 1.0) > 1e-13) {
            rep.reason = "fail state is not absorbing (P_ff != 1)";
            return rep;
        }
        is_fail[static_cast<std::size_t>(f)] = 1;
    }
    for (int s : model.safe_absorbing_states) {
        if (s < 0 || s >= n || is_fail[static_cast<std::size_t>(s)] || is_safe_abs[static_cast<std::size_t>(s)]) {
            rep.reason = "invalid, duplicate, or overlapping safe absorbing state";
            return rep;
        }
        if (std::fabs(model.P[static_cast<std::size_t>(s * n + s)] - 1.0) > 1e-13) {
            rep.reason = "safe absorbing state is not absorbing (P_ss != 1)";
            return rep;
        }
        is_safe_abs[static_cast<std::size_t>(s)] = 1;
    }

    std::vector<int> expected_T;
    int init_t_idx = -1;
    for (int i = 0; i < n; ++i) {
        if (!is_fail[static_cast<std::size_t>(i)] && !is_safe_abs[static_cast<std::size_t>(i)]) {
            if (i == model.init_state) init_t_idx = static_cast<int>(expected_T.size());
            expected_T.push_back(i);
        }
    }
    if (expected_T.empty() || init_t_idx < 0) {
        rep.reason = "initial state must be transient";
        return rep;
    }
    if (cert.transient_states != expected_T) {
        rep.reason = "certificate transient state set mismatch";
        return rep;
    }

    const int nt = static_cast<int>(expected_T.size());
    if (static_cast<int>(cert.reach_x.size()) != nt || static_cast<int>(cert.mttf_m.size()) != nt) {
        rep.reason = "reach_x or mttf_m vector length mismatch";
        return rep;
    }

    // 3. Independently verify (I - P_T) x = b and (I - P_T) m = 1 to < 1e-12,
    //    using outward-rounded interval residuals for rigorous error bounds.
    double reach_res_hi = 0.0;
    double mttf_res_hi = 0.0;
    double m_max_hi = 0.0;

    for (int i = 0; i < nt; ++i) {
        const int si = expected_T[static_cast<std::size_t>(i)];
        const double xi = cert.reach_x[static_cast<std::size_t>(i)];
        const double mi = cert.mttf_m[static_cast<std::size_t>(i)];
        if (!std::isfinite(xi) || !std::isfinite(mi) || xi < -1e-12 || xi > 1.0 + 1e-12 || mi <= 0.0) {
            rep.reason = "invalid reach_x or mttf_m value";
            return rep;
        }
        m_max_hi = std::max(m_max_hi, mi);

        // Compute b_i = sum_{f in F} P[si, f] as interval.
        IntervalV9 bi{0.0, 0.0};
        for (int f : model.fail_states) {
            const double pif = model.P[static_cast<std::size_t>(si * n + f)];
            bi = iv9_add(bi, {pif, pif});
        }

        // Compute (I - P_T) x and (I - P_T) m as outward-rounded intervals.
        IntervalV9 ax{xi, xi};
        IntervalV9 am{mi, mi};
        for (int j = 0; j < nt; ++j) {
            const int sj = expected_T[static_cast<std::size_t>(j)];
            const double pij = model.P[static_cast<std::size_t>(si * n + sj)];
            if (pij == 0.0) continue;
            const double xj = cert.reach_x[static_cast<std::size_t>(j)];
            const double mj = cert.mttf_m[static_cast<std::size_t>(j)];
            ax = iv9_sub(ax, iv9_mul({pij, pij}, {xj, xj}));
            am = iv9_sub(am, iv9_mul({pij, pij}, {mj, mj}));
        }

        const IntervalV9 rx = iv9_sub(ax, bi);
        const IntervalV9 rm = iv9_sub(am, {1.0, 1.0});
        const double rx_abs = std::max(std::fabs(rx.lo), std::fabs(rx.hi));
        const double rm_abs = std::max(std::fabs(rm.lo), std::fabs(rm.hi));
        reach_res_hi = std::max(reach_res_hi, rx_abs);
        mttf_res_hi = std::max(mttf_res_hi, rm_abs);
    }

    rep.reach_residual_inf = reach_res_hi;
    rep.mttf_residual_inf = mttf_res_hi;

    if (!std::isfinite(reach_res_hi) || reach_res_hi >= 1e-12) {
        rep.reason = "reachability linear system residual ||(I - P_T)x - b||_inf >= 1e-12";
        return rep;
    }
    if (!std::isfinite(mttf_res_hi) || mttf_res_hi >= 1e-12) {
        rep.reason = "MTTF linear system residual ||(I - P_T)m - 1||_inf >= 1e-12";
        return rep;
    }

    const double m_init = cert.mttf_m[static_cast<std::size_t>(init_t_idx)];
    if (!std::isfinite(cert.mttf_init) ||
        std::fabs(cert.mttf_init - m_init) > 1e-9 * std::max(1.0, std::fabs(m_init))) {
        rep.reason = "certificate mttf_init does not match m[init_state]";
        return rep;
    }

    // 4. Verify outward-rounded interval bounds [p_lo, p_hi] enclose the exact probability.
    if (!std::isfinite(cert.p_lo) || !std::isfinite(cert.p_hi) || !std::isfinite(cert.p_point) ||
        cert.p_lo < 0.0 || cert.p_hi > 1.0 || cert.p_lo > cert.p_hi ||
        cert.p_lo > cert.p_point || cert.p_point > cert.p_hi) {
        rep.reason = "invalid or inconsistent [p_lo, p_point, p_hi] bounds";
        return rep;
    }

    if (model.horizon == 0) {
        // Unbounded PCTL P(<> fail): use exact M-matrix norm bound ||(I - P_T)^{-1}||_inf = ||m*||_inf.
        const double x_init = cert.reach_x[static_cast<std::size_t>(init_t_idx)];
        if (std::fabs(cert.p_point - x_init) > 1e-12) {
            rep.reason = "unbounded p_point does not match reach_x[init_state]";
            return rep;
        }
        const double denom_lo = v9_sub_down(1.0, v9_mul_up(m_max_hi, mttf_res_hi));
        if (denom_lo <= 0.5) {
            rep.reason = "MTTF perturbation bound too large to certify inverse norm";
            return rep;
        }
        const double inv_norm_hi = v9_div_up(m_max_hi, denom_lo);
        const double err_rad = v9_mul_up(inv_norm_hi, reach_res_hi);
        rep.certified_error_radius = err_rad;

        const double req_lo = std::max(0.0, v9_sub_down(x_init, err_rad));
        const double req_hi = std::min(1.0, v9_add_up(x_init, err_rad));
        if (cert.p_lo > req_lo || cert.p_hi < req_hi) {
            rep.reason = "unsoundly tight [p_lo, p_hi] interval fails M-matrix error enclosure";
            return rep;
        }
    } else {
        // Bounded PCTL P(<>^{<=H} fail): independently certify via outward-rounded P^H.
        std::vector<double> pow_lo, pow_hi;
        dtmc_detail::matpow_nonneg_interval(model.P, n, model.horizon, pow_lo, pow_hi);

        double oracle_p_lo = 0.0;
        double oracle_p_hi = 0.0;
        for (int f : model.fail_states) {
            const std::size_t idx = static_cast<std::size_t>(model.init_state * n + f);
            oracle_p_lo = v9_add_down(oracle_p_lo, pow_lo[idx]);
            oracle_p_hi = v9_add_up(oracle_p_hi, pow_hi[idx]);
        }
        oracle_p_lo = std::clamp(oracle_p_lo, 0.0, 1.0);
        oracle_p_hi = std::clamp(oracle_p_hi, 0.0, 1.0);
        rep.certified_error_radius = std::max(0.0, oracle_p_hi - oracle_p_lo);

        if (cert.p_lo > oracle_p_lo || cert.p_hi < oracle_p_hi) {
            rep.reason = "unsoundly tight [p_lo, p_hi] fails bounded outward-rounded P^H enclosure";
            return rep;
        }
        if (cert.p_point < oracle_p_lo - 1e-12 || cert.p_point > oracle_p_hi + 1e-12) {
            rep.reason = "bounded p_point outside certified P^H enclosure";
            return rep;
        }
    }

    rep.interval_width = cert.p_hi - cert.p_lo;

    // 5. Verify PCTL threshold query: P(<> fail) <= theta.
    if (cert.verdict == PctlVerdict::SATISFIED) {
        if (cert.p_hi > model.pctl_threshold) {
            rep.reason = "claimed SATISFIED but certified upper bound p_hi > pctl_threshold";
            return rep;
        }
    } else if (cert.verdict == PctlVerdict::VIOLATED) {
        if (cert.p_lo <= model.pctl_threshold) {
            rep.reason = "claimed VIOLATED but certified lower bound p_lo <= pctl_threshold";
            return rep;
        }
    } else {
        rep.reason = "unknown PctlVerdict";
        return rep;
    }

    rep.ok = true;
    rep.reason = "certified DTMC exact PCTL reachability & MTTF";
    return rep;
}

} // namespace northstar::oracle
