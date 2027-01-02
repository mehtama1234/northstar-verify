#pragma once

#include "../oracle/sos_pctl_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace northstar::sos_verify {

enum class SosStatus {
    CERTIFIED_STABLE = 0,
    CERTIFIED_BARRIER = 1,
    UNSTABLE = 2,
    UNKNOWN = 3
};

inline const char* sos_status_str(SosStatus s) {
    switch (s) {
        case SosStatus::CERTIFIED_STABLE: return "STABLE";
        case SosStatus::CERTIFIED_BARRIER: return "BARRIER_SAFE";
        case SosStatus::UNSTABLE: return "UNSTABLE";
        default: return "UNKNOWN";
    }
}

struct SosBenchmark {
    std::string name;
    std::string domain;
    oracle::SosProblem problem;
    SosStatus expected_status = SosStatus::CERTIFIED_STABLE;
    // Optional problem-specific energy/S-procedure hints (purely untrusted solver hints;
    // every certificate is independently verified by the frozen v9 oracle).
    oracle::Polynomial candidate_V;
    std::vector<std::vector<int>> basis_V;
    std::vector<std::vector<int>> basis_D;
    bool use_multiplier = false;
    std::vector<std::vector<int>> basis_S;
    std::vector<double> Q_S_hint;
};

struct SosVerifyResult {
    std::string name;
    std::string domain;
    SosStatus status = SosStatus::UNKNOWN;
    bool certified = false;
    double solve_ms = 0.0;
    int num_vars = 0;
    int gram_dim = 0;
    double min_cholesky_pivot = 0.0;
    double max_poly_identity_err = 0.0;
    double max_symmetry_err = 0.0;
    double unstable_lambda = 0.0;
    oracle::SosCertificate certificate;
    std::string oracle_reason;
};

namespace detail {

// Exact Jacobi eigendecomposition for small symmetric d x d matrices.
inline void jacobi_eigen(const std::vector<double>& A,
                         int d,
                         std::vector<double>& evals,
                         std::vector<double>& evecs) {
    std::vector<double> M = A;
    evecs.assign(static_cast<std::size_t>(d) * static_cast<std::size_t>(d), 0.0);
    for (int i = 0; i < d; ++i) {
        evecs[static_cast<std::size_t>(i * d + i)] = 1.0;
    }

    for (int iter = 0; iter < 60 * d * d; ++iter) {
        int p = 0, q = 1;
        double max_off = 0.0;
        for (int i = 0; i < d; ++i) {
            for (int j = i + 1; j < d; ++j) {
                const double v = std::fabs(M[static_cast<std::size_t>(i * d + j)]);
                if (v > max_off) {
                    max_off = v;
                    p = i;
                    q = j;
                }
            }
        }
        if (max_off < 1e-14) break;

        const double app = M[static_cast<std::size_t>(p * d + p)];
        const double aqq = M[static_cast<std::size_t>(q * d + q)];
        const double apq = M[static_cast<std::size_t>(p * d + q)];
        const double tau = (aqq - app) / (2.0 * apq);
        const double t = (tau >= 0.0)
                             ? (1.0 / (tau + std::sqrt(1.0 + tau * tau)))
                             : (-1.0 / (-tau + std::sqrt(1.0 + tau * tau)));
        const double c = 1.0 / std::sqrt(1.0 + t * t);
        const double s = t * c;

        for (int k = 0; k < d; ++k) {
            if (k == p || k == q) continue;
            const double mkp = M[static_cast<std::size_t>(k * d + p)];
            const double mkq = M[static_cast<std::size_t>(k * d + q)];
            const double nkp = c * mkp - s * mkq;
            const double nkq = s * mkp + c * mkq;
            M[static_cast<std::size_t>(k * d + p)] = M[static_cast<std::size_t>(p * d + k)] = nkp;
            M[static_cast<std::size_t>(k * d + q)] = M[static_cast<std::size_t>(q * d + k)] = nkq;
        }
        M[static_cast<std::size_t>(p * d + p)] = c * c * app - 2.0 * s * c * apq + s * s * aqq;
        M[static_cast<std::size_t>(q * d + q)] = s * s * app + 2.0 * s * c * apq + c * c * aqq;
        M[static_cast<std::size_t>(p * d + q)] = M[static_cast<std::size_t>(q * d + p)] = 0.0;

        for (int k = 0; k < d; ++k) {
            const double vkp = evecs[static_cast<std::size_t>(k * d + p)];
            const double vkq = evecs[static_cast<std::size_t>(k * d + q)];
            evecs[static_cast<std::size_t>(k * d + p)] = c * vkp - s * vkq;
            evecs[static_cast<std::size_t>(k * d + q)] = s * vkp + c * vkq;
        }
    }

    evals.resize(static_cast<std::size_t>(d));
    for (int i = 0; i < d; ++i) {
        evals[static_cast<std::size_t>(i)] = M[static_cast<std::size_t>(i * d + i)];
    }
}

// Synthesize a symmetric strictly positive-definite Gram matrix Q for target_poly
// in the given monomial basis, maximizing lambda_min(Q) over the exact Gram nullspace.
inline bool synthesize_gram_pd(const oracle::sos_detail::PolyMap& target_poly,
                               int num_vars,
                               const std::vector<std::vector<int>>& basis,
                               oracle::GramCertificate& out_gram) {
    const int d = static_cast<int>(basis.size());
    if (d <= 0) return false;

    // Group index pairs (i <= j) by resulting monomial m_i + m_j.
    std::map<std::vector<int>, std::vector<std::pair<int, int>>> groups;
    std::vector<int> sum_exp(static_cast<std::size_t>(num_vars), 0);
    for (int i = 0; i < d; ++i) {
        for (int j = i; j < d; ++j) {
            for (int k = 0; k < num_vars; ++k) {
                sum_exp[static_cast<std::size_t>(k)] =
                    basis[static_cast<std::size_t>(i)][static_cast<std::size_t>(k)] +
                    basis[static_cast<std::size_t>(j)][static_cast<std::size_t>(k)];
            }
            groups[sum_exp].push_back({i, j});
        }
    }

    // Verify all non-zero target monomials are representable by basis.
    for (const auto& [exp, c] : target_poly) {
        if (std::fabs(c) > 1e-14 && groups.find(exp) == groups.end()) {
            return false;
        }
    }

    // Particular solution Q0 satisfying m(x)^T Q0 m(x) == target_poly identically.
    std::vector<double> Q(static_cast<std::size_t>(d) * static_cast<std::size_t>(d), 0.0);
    std::vector<std::vector<double>> null_basis;

    for (const auto& [exp, pairs] : groups) {
        auto it = target_poly.find(exp);
        const double coeff = (it != target_poly.end()) ? it->second : 0.0;

        double total_w = 0.0;
        for (const auto& [i, j] : pairs) {
            total_w += (i == j) ? 1.0 : 2.0;
        }
        const double val = coeff / total_w;
        for (const auto& [i, j] : pairs) {
            Q[static_cast<std::size_t>(i * d + j)] = val;
            Q[static_cast<std::size_t>(j * d + i)] = val;
        }

        // Nullspace basis vectors for |pairs| >= 2.
        if (pairs.size() >= 2) {
            const auto [i0, j0] = pairs[0];
            const double w0 = (i0 == j0) ? 1.0 : 2.0;
            for (std::size_t k = 1; k < pairs.size(); ++k) {
                const auto [ik, jk] = pairs[k];
                const double wk = (ik == jk) ? 1.0 : 2.0;
                std::vector<double> N(static_cast<std::size_t>(d) * static_cast<std::size_t>(d), 0.0);
                N[static_cast<std::size_t>(ik * d + jk)] = 1.0 / wk;
                N[static_cast<std::size_t>(jk * d + ik)] = 1.0 / wk;
                N[static_cast<std::size_t>(i0 * d + j0)] = -1.0 / w0;
                N[static_cast<std::size_t>(j0 * d + i0)] = -1.0 / w0;
                null_basis.push_back(std::move(N));
            }
        }
    }

    // Optimize free Gram nullspace parameters to maximize lambda_min(Q) via smooth log-sum-exp ascent.
    if (!null_basis.empty()) {
        std::vector<double> evals, evecs;
        const int K = static_cast<int>(null_basis.size());
        double step = 0.5;
        for (int iter = 0; iter < 120; ++iter) {
            jacobi_eigen(Q, d, evals, evecs);
            double min_ev = *std::min_element(evals.begin(), evals.end());

            // Soft-min weights (concentrated on smallest eigenvalues).
            const double beta = 20.0;
            std::vector<double> w(static_cast<std::size_t>(d), 0.0);
            double wsum = 0.0;
            for (int r = 0; r < d; ++r) {
                w[static_cast<std::size_t>(r)] = std::exp(-beta * (evals[static_cast<std::size_t>(r)] - min_ev));
                wsum += w[static_cast<std::size_t>(r)];
            }
            for (double& wi : w) wi /= wsum;

            std::vector<double> grad(static_cast<std::size_t>(K), 0.0);
            double gnorm = 0.0;
            for (int k = 0; k < K; ++k) {
                const auto& Nk = null_basis[static_cast<std::size_t>(k)];
                double g = 0.0;
                for (int r = 0; r < d; ++r) {
                    double vNv = 0.0;
                    for (int a = 0; a < d; ++a) {
                        const double var = evecs[static_cast<std::size_t>(a * d + r)];
                        for (int b = 0; b < d; ++b) {
                            vNv += var * Nk[static_cast<std::size_t>(a * d + b)] *
                                   evecs[static_cast<std::size_t>(b * d + r)];
                        }
                    }
                    g += w[static_cast<std::size_t>(r)] * vNv;
                }
                grad[static_cast<std::size_t>(k)] = g;
                gnorm += g * g;
            }
            gnorm = std::sqrt(gnorm);
            if (gnorm < 1e-12) break;

            bool improved = false;
            for (int ls = 0; ls < 12; ++ls) {
                std::vector<double> Q_try = Q;
                for (int k = 0; k < K; ++k) {
                    const double coeff = step * grad[static_cast<std::size_t>(k)] / gnorm;
                    const auto& Nk = null_basis[static_cast<std::size_t>(k)];
                    for (std::size_t idx = 0; idx < Q_try.size(); ++idx) {
                        Q_try[idx] += coeff * Nk[idx];
                    }
                }
                std::vector<double> ev_try, vec_try;
                jacobi_eigen(Q_try, d, ev_try, vec_try);
                const double min_try = *std::min_element(ev_try.begin(), ev_try.end());
                if (min_try > min_ev + 1e-12) {
                    Q.swap(Q_try);
                    improved = true;
                    break;
                }
                step *= 0.5;
            }
            if (!improved) {
                step *= 0.5;
                if (step < 1e-9) break;
            }
        }
    }

    // Check positive definiteness.
    std::vector<double> evals, evecs;
    jacobi_eigen(Q, d, evals, evecs);
    const double min_ev = *std::min_element(evals.begin(), evals.end());
    if (min_ev <= 1e-10) return false;

    out_gram.basis = basis;
    out_gram.Q = std::move(Q);
    return true;
}

// Detect real unstable eigenvalue lambda > 0 of linearization Df(0) for 2D/3D systems.
inline bool detect_unstable_eigenpair(const oracle::SosProblem& prob,
                                      double& out_lambda,
                                      std::vector<double>& out_vec) {
    const int n = prob.num_vars;
    if (n != 2 && n != 3) return false;

    std::vector<double> J(static_cast<std::size_t>(n) * static_cast<std::size_t>(n), 0.0);
    for (int i = 0; i < n; ++i) {
        oracle::sos_detail::PolyMap fm;
        std::string reason;
        if (!oracle::sos_detail::canonicalize_poly(prob.vector_field[static_cast<std::size_t>(i)], n, fm, reason)) {
            return false;
        }
        for (int j = 0; j < n; ++j) {
            std::vector<int> unit(static_cast<std::size_t>(n), 0);
            unit[static_cast<std::size_t>(j)] = 1;
            auto it = fm.find(unit);
            J[static_cast<std::size_t>(i * n + j)] = (it != fm.end()) ? it->second : 0.0;
        }
    }

    if (n == 2) {
        const double a = J[0], b = J[1], c = J[2], d = J[3];
        const double tr = a + d;
        const double det = a * d - b * c;
        const double disc = tr * tr - 4.0 * det;
        if (disc >= 0.0) {
            const double lam = 0.5 * (tr + std::sqrt(disc));
            if (lam > 1e-9) {
                double vx = b;
                double vy = lam - a;
                if (std::hypot(vx, vy) < 1e-12) {
                    vx = lam - d;
                    vy = c;
                }
                const double norm = std::hypot(vx, vy);
                if (norm > 1e-12) {
                    out_lambda = lam;
                    out_vec = {vx / norm, vy / norm};
                    return true;
                }
            }
        }
    }
    return false;
}

inline oracle::Polynomial make_poly(int num_vars, std::initializer_list<std::pair<std::vector<int>, double>> terms) {
    oracle::Polynomial p;
    p.num_vars = num_vars;
    for (const auto& [exp, c] : terms) {
        p.terms.push_back({exp, c});
    }
    return p;
}

} // namespace detail

inline SosVerifyResult verify_sos_benchmark(const SosBenchmark& bench) {
    const auto t0 = std::chrono::steady_clock::now();
    SosVerifyResult res;
    res.name = bench.name;
    res.domain = bench.domain;
    res.num_vars = bench.problem.num_vars;

    // 1. If Lyapunov stability problem, check linearization for instability first.
    if (!bench.problem.is_barrier) {
        double lam = 0.0;
        std::vector<double> eigvec;
        if (detail::detect_unstable_eigenpair(bench.problem, lam, eigvec)) {
            oracle::SosCertificate cert;
            cert.kind = oracle::SosProofKind::UNSTABLE_WITNESS;
            cert.unstable_lambda = lam;
            cert.unstable_eigvec = std::move(eigvec);
            auto rep = oracle::verify_sos_certificate(bench.problem, cert);
            const auto t1 = std::chrono::steady_clock::now();
            res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
            res.status = SosStatus::UNSTABLE;
            res.certified = rep.ok;
            res.unstable_lambda = lam;
            res.max_poly_identity_err = rep.unstable_eigen_residual;
            res.certificate = std::move(cert);
            res.oracle_reason = rep.reason;
            return res;
        }
    }

    // Canonicalize vector field and optional region.
    const int n = bench.problem.num_vars;
    std::vector<oracle::sos_detail::PolyMap> f_maps(static_cast<std::size_t>(n));
    std::string dummy_reason;
    for (int i = 0; i < n; ++i) {
        oracle::sos_detail::canonicalize_poly(bench.problem.vector_field[static_cast<std::size_t>(i)],
                                              n,
                                              f_maps[static_cast<std::size_t>(i)],
                                              dummy_reason);
    }

    oracle::sos_detail::PolyMap g_map;
    if (bench.problem.has_region) {
        oracle::sos_detail::canonicalize_poly(bench.problem.region_g, n, g_map, dummy_reason);
    }

    oracle::SosCertificate cert;
    oracle::sos_detail::PolyMap s_map;
    if (bench.use_multiplier && bench.problem.has_region) {
        cert.has_multiplier = true;
        cert.gram_S.basis = bench.basis_S;
        cert.gram_S.Q = bench.Q_S_hint;
        double piv_s = 0.0, sym_s = 0.0;
        oracle::sos_detail::verify_gram_pd_and_expand(cert.gram_S, n, s_map, piv_s, sym_s, dummy_reason);
    }

    if (!bench.problem.is_barrier) {
        // Synthesize Lyapunov SOS certificate.
        cert.kind = oracle::SosProofKind::LYAPUNOV_STABILITY;
        cert.lyapunov_V = bench.candidate_V;
        oracle::sos_detail::PolyMap V_map;
        oracle::sos_detail::canonicalize_poly(cert.lyapunov_V, n, V_map, dummy_reason);

        bool ok_v = detail::synthesize_gram_pd(V_map, n, bench.basis_V, cert.gram_V);

        oracle::sos_detail::PolyMap Vdot = oracle::sos_detail::poly_lie_deriv(V_map, f_maps, n);
        oracle::sos_detail::PolyMap target;
        for (const auto& [exp, c] : Vdot) target[exp] = -c;
        if (cert.has_multiplier) {
            auto sg = oracle::sos_detail::poly_mul(s_map, g_map, n);
            target = oracle::sos_detail::poly_add(target, sg, -1.0);
        }

        bool ok_d = detail::synthesize_gram_pd(target, n, bench.basis_D, cert.gram_D);
        if (ok_v && ok_d) {
            auto rep = oracle::verify_sos_certificate(bench.problem, cert);
            res.status = rep.ok ? SosStatus::CERTIFIED_STABLE : SosStatus::UNKNOWN;
            res.certified = rep.ok;
            res.gram_dim = static_cast<int>(cert.gram_D.basis.size());
            res.min_cholesky_pivot = rep.min_cholesky_pivot;
            res.max_poly_identity_err = rep.max_poly_identity_err;
            res.max_symmetry_err = rep.max_symmetry_err;
            res.certificate = std::move(cert);
            res.oracle_reason = rep.reason;
        } else {
            res.oracle_reason = "SOS Gram synthesis failed to find PD matrix";
        }
    } else {
        // Synthesize Control-Barrier Function SOS certificate.
        cert.kind = oracle::SosProofKind::BARRIER_INVARIANCE;
        oracle::sos_detail::PolyMap h_map;
        oracle::sos_detail::canonicalize_poly(bench.problem.barrier_h, n, h_map, dummy_reason);

        oracle::sos_detail::PolyMap hdot = oracle::sos_detail::poly_lie_deriv(h_map, f_maps, n);
        oracle::sos_detail::PolyMap target = oracle::sos_detail::poly_add(hdot, h_map, bench.problem.barrier_alpha);
        if (cert.has_multiplier) {
            auto sg = oracle::sos_detail::poly_mul(s_map, g_map, n);
            target = oracle::sos_detail::poly_add(target, sg, -1.0);
        }

        bool ok_d = detail::synthesize_gram_pd(target, n, bench.basis_D, cert.gram_D);
        if (ok_d) {
            auto rep = oracle::verify_sos_certificate(bench.problem, cert);
            res.status = rep.ok ? SosStatus::CERTIFIED_BARRIER : SosStatus::UNKNOWN;
            res.certified = rep.ok;
            res.gram_dim = static_cast<int>(cert.gram_D.basis.size());
            res.min_cholesky_pivot = rep.min_cholesky_pivot;
            res.max_poly_identity_err = rep.max_poly_identity_err;
            res.max_symmetry_err = rep.max_symmetry_err;
            res.certificate = std::move(cert);
            res.oracle_reason = rep.reason;
        } else {
            res.oracle_reason = "Barrier SOS Gram synthesis failed to find PD matrix";
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

inline std::vector<SosBenchmark> build_sos_benchmark_suite() {
    using detail::make_poly;
    std::vector<SosBenchmark> suite;

    // 1. Cubic Damped Oscillator (Global Quartic Lyapunov, 2D)
    {
        SosBenchmark b;
        b.name = "SOS-Cubic-Damped-Oscillator";
        b.domain = "NonlinearControl/Global";
        b.expected_status = SosStatus::CERTIFIED_STABLE;
        b.problem.num_vars = 2;
        b.problem.vector_field = {
            make_poly(2, {{{0, 1}, 1.0}}),
            make_poly(2, {{{1, 0}, -1.0}, {{3, 0}, -1.0}, {{0, 1}, -2.0}})
        };
        b.candidate_V = make_poly(2, {{{2, 0}, 2.0}, {{1, 1}, 1.0}, {{0, 2}, 1.0}, {{4, 0}, 0.5}});
        b.basis_V = {{1, 0}, {0, 1}, {2, 0}};
        b.basis_D = {{1, 0}, {0, 1}, {2, 0}};
        suite.push_back(std::move(b));
    }

    // 2. Nonlinear Pendulum Approximation (Regional ROA via S-procedure, 2D)
    {
        SosBenchmark b;
        b.name = "SOS-Nonlinear-Pendulum-ROA";
        b.domain = "Robotics/ROA";
        b.expected_status = SosStatus::CERTIFIED_STABLE;
        b.problem.num_vars = 2;
        b.problem.vector_field = {
            make_poly(2, {{{0, 1}, 1.0}}),
            make_poly(2, {{{1, 0}, -1.0}, {{3, 0}, 1.0 / 6.0}, {{0, 1}, -2.0}})
        };
        b.problem.has_region = true;
        b.problem.region_g = make_poly(2, {{{0, 0}, 2.0}, {{2, 0}, -1.0}, {{0, 2}, -1.0}});
        b.candidate_V = make_poly(2, {{{2, 0}, 2.0}, {{1, 1}, 1.0}, {{0, 2}, 1.0}});
        b.basis_V = {{1, 0}, {0, 1}};
        b.basis_D = {{1, 0}, {0, 1}, {2, 0}, {1, 1}, {0, 2}};
        b.use_multiplier = true;
        b.basis_S = {{1, 0}, {0, 1}};
        b.Q_S_hint = {0.35, 0.0, 0.0, 0.35};
        suite.push_back(std::move(b));
    }

    // 3. Van der Pol Reversed-Time ROA (Classic Parrilo SOS Benchmark, 2D)
    {
        SosBenchmark b;
        b.name = "SOS-VanDerPol-Reversed-ROA";
        b.domain = "DynamicalSystems/ROA";
        b.expected_status = SosStatus::CERTIFIED_STABLE;
        b.problem.num_vars = 2;
        b.problem.vector_field = {
            make_poly(2, {{{0, 1}, -1.0}}),
            make_poly(2, {{{1, 0}, 1.0}, {{0, 1}, -1.0}, {{2, 1}, 1.0}})
        };
        b.problem.has_region = true;
        b.problem.region_g = make_poly(2, {{{0, 0}, 0.25}, {{2, 0}, -1.0}, {{0, 2}, -1.0}});
        b.candidate_V = make_poly(2, {{{2, 0}, 1.5}, {{1, 1}, -1.0}, {{0, 2}, 1.0}});
        b.basis_V = {{1, 0}, {0, 1}};
        b.basis_D = {{1, 0}, {0, 1}, {2, 0}, {1, 1}, {0, 2}};
        b.use_multiplier = true;
        b.basis_S = {{1, 0}, {0, 1}};
        b.Q_S_hint = {2.5, 0.0, 0.0, 2.5};
        suite.push_back(std::move(b));
    }

    // 4. Microgrid Nonlinear Droop Stabilizer (Global 3D Lyapunov)
    {
        SosBenchmark b;
        b.name = "SOS-Microgrid-Droop-Stabilizer";
        b.domain = "PowerGrid/3D-Global";
        b.expected_status = SosStatus::CERTIFIED_STABLE;
        b.problem.num_vars = 3;
        b.problem.vector_field = {
            make_poly(3, {{{1, 0, 0}, -2.0}, {{3, 0, 0}, -1.0}, {{0, 1, 0}, 1.0}, {{0, 0, 1}, -1.0}}),
            make_poly(3, {{{1, 0, 0}, -1.0}, {{0, 1, 0}, -3.0}, {{0, 3, 0}, -1.0}}),
            make_poly(3, {{{1, 0, 0}, 1.0}, {{0, 0, 1}, -2.0}, {{0, 0, 3}, -1.0}})
        };
        b.candidate_V = make_poly(3, {{{2, 0, 0}, 0.5}, {{0, 2, 0}, 0.5}, {{0, 0, 2}, 0.5}});
        b.basis_V = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        b.basis_D = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {2, 0, 0}, {0, 2, 0}, {0, 0, 2}};
        suite.push_back(std::move(b));
    }

    // 5. Aerospace Pitch-Rate Control Barrier Function (CBF Forward Invariance, 2D)
    {
        SosBenchmark b;
        b.name = "SOS-Aerospace-PitchRate-Barrier";
        b.domain = "Aerospace/CBF";
        b.expected_status = SosStatus::CERTIFIED_BARRIER;
        b.problem.num_vars = 2;
        b.problem.is_barrier = true;
        b.problem.barrier_alpha = 0.5;
        b.problem.barrier_h = make_poly(2, {{{0, 0}, 1.0}, {{2, 0}, -1.0}, {{0, 2}, -1.0}});
        b.problem.vector_field = {
            make_poly(2, {{{1, 0}, -0.5}, {{0, 1}, 1.0}}),
            make_poly(2, {{{1, 0}, -1.0}, {{0, 1}, -2.0}, {{0, 3}, -1.0}})
        };
        b.basis_D = {{0, 0}, {1, 0}, {0, 1}, {0, 2}};
        suite.push_back(std::move(b));
    }

    // 6. Coupled Quartic Robotic-Arm Stabilizer (Non-Diagonal Coupled Gram Nullspace, 2D)
    {
        SosBenchmark b;
        b.name = "SOS-Coupled-Quartic-Robotic-Arm";
        b.domain = "Robotics/Coupled-SOS";
        b.expected_status = SosStatus::CERTIFIED_STABLE;
        b.problem.num_vars = 2;
        b.problem.vector_field = {
            make_poly(2, {{{1, 0}, -1.0}, {{0, 1}, 0.5}, {{3, 0}, -1.0}}),
            make_poly(2, {{{1, 0}, -0.5}, {{0, 1}, -2.0}, {{2, 1}, -1.0}, {{0, 3}, -1.0}})
        };
        b.candidate_V = make_poly(2, {{{2, 0}, 1.0}, {{1, 1}, 0.5}, {{0, 2}, 1.0}});
        b.basis_V = {{1, 0}, {0, 1}};
        b.basis_D = {{1, 0}, {0, 1}, {2, 0}, {1, 1}, {0, 2}};
        suite.push_back(std::move(b));
    }

    // 7. Intentionally Unstable Nonlinear System (Cleanly Rejected via Certified Eigenpair)
    {
        SosBenchmark b;
        b.name = "SOS-Unstable-Nonlinear-REJECTED";
        b.domain = "Adversarial/Unstable";
        b.expected_status = SosStatus::UNSTABLE;
        b.problem.num_vars = 2;
        b.problem.vector_field = {
            make_poly(2, {{{0, 1}, 1.0}}),
            make_poly(2, {{{1, 0}, 2.0}, {{0, 1}, -1.0}, {{3, 0}, 1.0}})
        };
        suite.push_back(std::move(b));
    }

    return suite;
}

} // namespace northstar::sos_verify
