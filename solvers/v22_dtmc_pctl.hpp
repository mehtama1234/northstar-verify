#pragma once

#include "../oracle/sos_pctl_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace northstar::dtmc_verify {

struct DtmcBenchmark {
    std::string name;
    std::string domain;
    std::string time_unit;
    oracle::DtmcModel model;
    oracle::PctlVerdict expected_verdict = oracle::PctlVerdict::SATISFIED;
};

struct DtmcVerifyResult {
    std::string name;
    std::string domain;
    std::string time_unit;
    oracle::PctlVerdict verdict = oracle::PctlVerdict::SATISFIED;
    bool certified = false;
    double solve_ms = 0.0;
    int num_states = 0;
    uint64_t horizon = 0;
    double pctl_threshold = 0.0;
    double p_point = 0.0;
    double p_lo = 0.0;
    double p_hi = 0.0;
    double availability_pct = 0.0;
    double mttf_init = 0.0;
    double reach_residual_inf = 0.0;
    double mttf_residual_inf = 0.0;
    double max_row_sum_err = 0.0;
    oracle::DtmcCertificate certificate;
    std::string oracle_reason;
};

struct DtmcOmpSweepResult {
    int total_curves = 0;
    int certified_curves = 0;
    int satisfied_curves = 0;
    int violated_curves = 0;
    double time_1t_ms = 0.0;
    double time_4t_ms = 0.0;
    double speedup_4t = 1.0;
};

inline const char* pctl_verdict_str(oracle::PctlVerdict v) {
    return (v == oracle::PctlVerdict::SATISFIED) ? "SATISFIED" : "VIOLATED";
}

namespace detail {

// Partial-pivoting LU factorization + extended-precision (long double) iterative refinement.
// Solves A * x = rhs where A is n x n row-major.
inline bool solve_linear_lu_refined(const std::vector<double>& A,
                                    const std::vector<double>& rhs,
                                    int n,
                                    std::vector<double>& x) {
    if (n <= 0 || static_cast<int>(rhs.size()) != n ||
        A.size() != static_cast<std::size_t>(n) * static_cast<std::size_t>(n)) {
        return false;
    }

    std::vector<long double> LU(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    for (std::size_t i = 0; i < LU.size(); ++i) LU[i] = static_cast<long double>(A[i]);

    std::vector<int> piv(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) piv[static_cast<std::size_t>(i)] = i;

    for (int k = 0; k < n; ++k) {
        int best = k;
        long double best_val = std::fabs(LU[static_cast<std::size_t>(k * n + k)]);
        for (int i = k + 1; i < n; ++i) {
            const long double v = std::fabs(LU[static_cast<std::size_t>(i * n + k)]);
            if (v > best_val) {
                best_val = v;
                best = i;
            }
        }
        if (best_val < 1e-18L) return false;
        if (best != k) {
            std::swap(piv[static_cast<std::size_t>(k)], piv[static_cast<std::size_t>(best)]);
            for (int j = 0; j < n; ++j) {
                std::swap(LU[static_cast<std::size_t>(k * n + j)],
                          LU[static_cast<std::size_t>(best * n + j)]);
            }
        }
        const long double diag = LU[static_cast<std::size_t>(k * n + k)];
        for (int i = k + 1; i < n; ++i) {
            LU[static_cast<std::size_t>(i * n + k)] /= diag;
            const long double lik = LU[static_cast<std::size_t>(i * n + k)];
            for (int j = k + 1; j < n; ++j) {
                LU[static_cast<std::size_t>(i * n + j)] -= lik * LU[static_cast<std::size_t>(k * n + j)];
            }
        }
    }

    auto lu_backsolve = [&](const std::vector<long double>& b_in, std::vector<long double>& sol) {
        sol.assign(static_cast<std::size_t>(n), 0.0L);
        for (int i = 0; i < n; ++i) {
            long double sum = b_in[static_cast<std::size_t>(piv[static_cast<std::size_t>(i)])];
            for (int j = 0; j < i; ++j) {
                sum -= LU[static_cast<std::size_t>(i * n + j)] * sol[static_cast<std::size_t>(j)];
            }
            sol[static_cast<std::size_t>(i)] = sum;
        }
        for (int i = n - 1; i >= 0; --i) {
            long double sum = sol[static_cast<std::size_t>(i)];
            for (int j = i + 1; j < n; ++j) {
                sum -= LU[static_cast<std::size_t>(i * n + j)] * sol[static_cast<std::size_t>(j)];
            }
            sol[static_cast<std::size_t>(i)] = sum / LU[static_cast<std::size_t>(i * n + i)];
        }
    };

    std::vector<long double> b_ld(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) b_ld[static_cast<std::size_t>(i)] = static_cast<long double>(rhs[static_cast<std::size_t>(i)]);

    std::vector<long double> x_ld;
    lu_backsolve(b_ld, x_ld);

    // 4 steps of extended-precision iterative refinement.
    std::vector<long double> r_ld(static_cast<std::size_t>(n));
    std::vector<long double> dx_ld;
    for (int iter = 0; iter < 4; ++iter) {
        for (int i = 0; i < n; ++i) {
            long double ax = 0.0L;
            for (int j = 0; j < n; ++j) {
                ax += static_cast<long double>(A[static_cast<std::size_t>(i * n + j)]) *
                      x_ld[static_cast<std::size_t>(j)];
            }
            r_ld[static_cast<std::size_t>(i)] = b_ld[static_cast<std::size_t>(i)] - ax;
        }
        lu_backsolve(r_ld, dx_ld);
        for (int i = 0; i < n; ++i) x_ld[static_cast<std::size_t>(i)] += dx_ld[static_cast<std::size_t>(i)];
    }

    x.resize(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) x[static_cast<std::size_t>(i)] = static_cast<double>(x_ld[static_cast<std::size_t>(i)]);
    return true;
}

inline oracle::DtmcModel make_ai_campus_n11_model(double lambda_fault,
                                                  double mu_repair,
                                                  double p_year_done,
                                                  double threshold) {
    // 5 states:
    //   0: N_Healthy (2x Utility + 2x BESS/Gen)
    //   1: N-1_Single_Fault
    //   2: N-1-1_Dual_Backup
    //   3: OUTAGE_FAIL (absorbing)
    //   4: SAFE_YEAR_DONE (absorbing)
    oracle::DtmcModel m;
    m.num_states = 5;
    m.init_state = 0;
    m.fail_states = {3};
    m.safe_absorbing_states = {4};
    m.horizon = 0;
    m.pctl_threshold = threshold;
    m.P.assign(25, 0.0);

    const double p01 = 2.0 * lambda_fault;
    const double p04 = p_year_done;
    m.P[0 * 5 + 0] = 1.0 - p01 - p04;
    m.P[0 * 5 + 1] = p01;
    m.P[0 * 5 + 4] = p04;

    const double p10 = mu_repair;
    const double p12 = lambda_fault;
    m.P[1 * 5 + 0] = p10;
    m.P[1 * 5 + 1] = 1.0 - p10 - p12;
    m.P[1 * 5 + 2] = p12;

    const double p21 = mu_repair;
    const double p23 = lambda_fault;
    m.P[2 * 5 + 1] = p21;
    m.P[2 * 5 + 2] = 1.0 - p21 - p23;
    m.P[2 * 5 + 3] = p23;

    m.P[3 * 5 + 3] = 1.0;
    m.P[4 * 5 + 4] = 1.0;
    return m;
}

} // namespace detail

inline DtmcVerifyResult verify_dtmc_pctl(const std::string& name,
                                         const std::string& domain,
                                         const std::string& time_unit,
                                         const oracle::DtmcModel& model) {
    const auto t0 = std::chrono::steady_clock::now();
    DtmcVerifyResult res;
    res.name = name;
    res.domain = domain;
    res.time_unit = time_unit;
    res.num_states = model.num_states;
    res.horizon = model.horizon;
    res.pctl_threshold = model.pctl_threshold;

    const int n = model.num_states;
    std::vector<uint8_t> is_fail(static_cast<std::size_t>(n), 0);
    std::vector<uint8_t> is_safe(static_cast<std::size_t>(n), 0);
    for (int f : model.fail_states) {
        if (f >= 0 && f < n) is_fail[static_cast<std::size_t>(f)] = 1;
    }
    for (int s : model.safe_absorbing_states) {
        if (s >= 0 && s < n) is_safe[static_cast<std::size_t>(s)] = 1;
    }

    std::vector<int> T;
    int init_t_idx = -1;
    for (int i = 0; i < n; ++i) {
        if (!is_fail[static_cast<std::size_t>(i)] && !is_safe[static_cast<std::size_t>(i)]) {
            if (i == model.init_state) init_t_idx = static_cast<int>(T.size());
            T.push_back(i);
        }
    }
    const int nt = static_cast<int>(T.size());
    if (nt == 0 || init_t_idx < 0) {
        res.oracle_reason = "no transient states or initial state not transient";
        return res;
    }

    // Build A = (I - P_T), b_i = sum_{f in F} P[T[i], f], ones = [1, ..., 1].
    std::vector<double> A(static_cast<std::size_t>(nt) * static_cast<std::size_t>(nt), 0.0);
    std::vector<double> b(static_cast<std::size_t>(nt), 0.0);
    std::vector<double> ones(static_cast<std::size_t>(nt), 1.0);
    for (int i = 0; i < nt; ++i) {
        const int si = T[static_cast<std::size_t>(i)];
        for (int j = 0; j < nt; ++j) {
            const int sj = T[static_cast<std::size_t>(j)];
            A[static_cast<std::size_t>(i * nt + j)] =
                (i == j ? 1.0 : 0.0) - model.P[static_cast<std::size_t>(si * n + sj)];
        }
        double bi = 0.0;
        for (int f : model.fail_states) {
            bi += model.P[static_cast<std::size_t>(si * n + f)];
        }
        b[static_cast<std::size_t>(i)] = bi;
    }

    oracle::DtmcCertificate cert;
    cert.transient_states = T;

    bool ok_x = detail::solve_linear_lu_refined(A, b, nt, cert.reach_x);
    bool ok_m = detail::solve_linear_lu_refined(A, ones, nt, cert.mttf_m);
    if (!ok_x || !ok_m) {
        res.oracle_reason = "LU solver failed on (I - P_T)";
        return res;
    }
    cert.mttf_init = cert.mttf_m[static_cast<std::size_t>(init_t_idx)];

    if (model.horizon == 0) {
        // Compute rigorous M-matrix interval enclosure [p_lo, p_hi] around reach_x[init_t_idx].
        double reach_res_hi = 0.0;
        double mttf_res_hi = 0.0;
        double m_max = 0.0;
        for (int i = 0; i < nt; ++i) {
            const int si = T[static_cast<std::size_t>(i)];
            m_max = std::max(m_max, cert.mttf_m[static_cast<std::size_t>(i)]);
            oracle::IntervalV9 bi{0.0, 0.0};
            for (int f : model.fail_states) {
                const double pif = model.P[static_cast<std::size_t>(si * n + f)];
                bi = oracle::iv9_add(bi, {pif, pif});
            }
            oracle::IntervalV9 ax{cert.reach_x[static_cast<std::size_t>(i)],
                                  cert.reach_x[static_cast<std::size_t>(i)]};
            oracle::IntervalV9 am{cert.mttf_m[static_cast<std::size_t>(i)],
                                  cert.mttf_m[static_cast<std::size_t>(i)]};
            for (int j = 0; j < nt; ++j) {
                const int sj = T[static_cast<std::size_t>(j)];
                const double pij = model.P[static_cast<std::size_t>(si * n + sj)];
                if (pij == 0.0) continue;
                ax = oracle::iv9_sub(ax, oracle::iv9_mul({pij, pij}, {cert.reach_x[static_cast<std::size_t>(j)],
                                                                      cert.reach_x[static_cast<std::size_t>(j)]}));
                am = oracle::iv9_sub(am, oracle::iv9_mul({pij, pij}, {cert.mttf_m[static_cast<std::size_t>(j)],
                                                                      cert.mttf_m[static_cast<std::size_t>(j)]}));
            }
            const auto rx = oracle::iv9_sub(ax, bi);
            const auto rm = oracle::iv9_sub(am, {1.0, 1.0});
            reach_res_hi = std::max(reach_res_hi, std::max(std::fabs(rx.lo), std::fabs(rx.hi)));
            mttf_res_hi = std::max(mttf_res_hi, std::max(std::fabs(rm.lo), std::fabs(rm.hi)));
        }
        const double denom_lo = oracle::v9_sub_down(1.0, oracle::v9_mul_up(m_max, mttf_res_hi));
        const double inv_norm_hi = oracle::v9_div_up(m_max, std::max(0.5, denom_lo));
        const double err_rad = oracle::v9_mul_up(inv_norm_hi, reach_res_hi);

        const double x0 = std::clamp(cert.reach_x[static_cast<std::size_t>(init_t_idx)], 0.0, 1.0);
        cert.p_point = x0;
        cert.p_lo = std::max(0.0, oracle::v9_sub_down(x0, err_rad));
        cert.p_hi = std::min(1.0, oracle::v9_add_up(x0, err_rad));
    } else {
        std::vector<double> pow_lo, pow_hi;
        oracle::dtmc_detail::matpow_nonneg_interval(model.P, n, model.horizon, pow_lo, pow_hi);
        double plo = 0.0, phi = 0.0;
        for (int f : model.fail_states) {
            const std::size_t idx = static_cast<std::size_t>(model.init_state * n + f);
            plo = oracle::v9_add_down(plo, pow_lo[idx]);
            phi = oracle::v9_add_up(phi, pow_hi[idx]);
        }
        cert.p_lo = std::clamp(plo, 0.0, 1.0);
        cert.p_hi = std::clamp(phi, 0.0, 1.0);
        cert.p_point = 0.5 * (cert.p_lo + cert.p_hi);
    }

    cert.verdict = (cert.p_hi <= model.pctl_threshold)
                       ? oracle::PctlVerdict::SATISFIED
                       : oracle::PctlVerdict::VIOLATED;

    // Independent verification by the frozen v9 oracle.
    const auto rep = oracle::verify_dtmc_pctl_certificate(model, cert);
    const auto t1 = std::chrono::steady_clock::now();

    res.solve_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    res.verdict = cert.verdict;
    res.certified = rep.ok;
    res.p_point = cert.p_point;
    res.p_lo = cert.p_lo;
    res.p_hi = cert.p_hi;
    res.availability_pct = 100.0 * (1.0 - cert.p_hi);
    res.mttf_init = cert.mttf_init;
    res.reach_residual_inf = rep.reach_residual_inf;
    res.mttf_residual_inf = rep.mttf_residual_inf;
    res.max_row_sum_err = rep.max_row_sum_err;
    res.certificate = std::move(cert);
    res.oracle_reason = rep.reason;
    return res;
}

inline std::vector<DtmcBenchmark> build_dtmc_benchmark_suite() {
    std::vector<DtmcBenchmark> suite;

    // 1. Triple Modular Redundancy (TMR + Hot Spare, 5 states, 1-year mission)
    {
        DtmcBenchmark b;
        b.name = "DTMC-TMR-Triple-Modular-Redundancy";
        b.domain = "FaultTolerant/TMR";
        b.time_unit = "weeks";
        b.expected_verdict = oracle::PctlVerdict::SATISFIED;
        auto& m = b.model;
        m.num_states = 5;
        m.init_state = 0;
        m.fail_states = {3};
        m.safe_absorbing_states = {4};
        m.horizon = 0;
        m.pctl_threshold = 1e-4; // >= 99.99% reliability
        m.P.assign(25, 0.0);
        const double lam = 0.004;
        const double mu = 0.80;
        const double p_done = 1.0 / 52.0;
        m.P[0 * 5 + 0] = 1.0 - 3.0 * lam - p_done;
        m.P[0 * 5 + 1] = 3.0 * lam;
        m.P[0 * 5 + 4] = p_done;
        m.P[1 * 5 + 0] = mu;
        m.P[1 * 5 + 1] = 1.0 - mu - 2.0 * lam;
        m.P[1 * 5 + 2] = 2.0 * lam;
        m.P[2 * 5 + 1] = mu;
        m.P[2 * 5 + 2] = 1.0 - mu - 2.0 * lam;
        m.P[2 * 5 + 3] = 2.0 * lam;
        m.P[3 * 5 + 3] = 1.0;
        m.P[4 * 5 + 4] = 1.0;
        suite.push_back(std::move(b));
    }

    // 2. 100 MW AI Campus N-1-1 Power/Cooling Backup (proving >= 99.999% five-nines!)
    {
        DtmcBenchmark b;
        b.name = "DTMC-AI-Campus-100MW-N11-FiveNines";
        b.domain = "AICampus/PowerCooling";
        b.time_unit = "weeks";
        b.expected_verdict = oracle::PctlVerdict::SATISFIED;
        b.model = detail::make_ai_campus_n11_model(0.003, 0.85, 1.0 / 52.0, 1e-5);
        suite.push_back(std::move(b));
    }

    // 3. QEC Logical Qubit Multi-Cycle Survival (Bounded H = 10 syndrome cycles)
    {
        DtmcBenchmark b;
        b.name = "DTMC-QEC-Logical-Qubit-Survival";
        b.domain = "Quantum/SurfaceCode";
        b.time_unit = "cycles";
        b.expected_verdict = oracle::PctlVerdict::SATISFIED;
        auto& m = b.model;
        m.num_states = 3; // 0: Clean, 1: 1-err_syndrome, 2: LogicalFail
        m.init_state = 0;
        m.fail_states = {2};
        m.horizon = 10;
        m.pctl_threshold = 0.02; // >= 98% 10-cycle logical survival
        m.P.assign(9, 0.0);
        const double pe = 0.035;    // physical syndrome error rate
        const double pdec = 0.94;   // decoder single-error correction rate
        m.P[0 * 3 + 0] = 1.0 - pe;
        m.P[0 * 3 + 1] = pe;
        m.P[1 * 3 + 0] = pdec;
        m.P[1 * 3 + 1] = 1.0 - pdec - pe;
        m.P[1 * 3 + 2] = pe;
        m.P[2 * 3 + 2] = 1.0;
        suite.push_back(std::move(b));
    }

    // 4. RAID-6 Storage Scrubbing Durability (5-year mission, 5 states)
    {
        DtmcBenchmark b;
        b.name = "DTMC-RAID6-Storage-Scrubbing";
        b.domain = "Storage/RAID6";
        b.time_unit = "months";
        b.expected_verdict = oracle::PctlVerdict::SATISFIED;
        auto& m = b.model;
        m.num_states = 5; // 0: Healthy, 1: 1-disk rebuild, 2: 2-disk critical, 3: DataLoss, 4: Safe5Yr
        m.init_state = 0;
        m.fail_states = {3};
        m.safe_absorbing_states = {4};
        m.horizon = 0;
        m.pctl_threshold = 1e-5; // >= 99.999% 5-year durability
        m.P.assign(25, 0.0);
        const double lam = 0.0025;
        const double mu = 0.90;
        const double p_done = 1.0 / 60.0;
        m.P[0 * 5 + 0] = 1.0 - 2.0 * lam - p_done;
        m.P[0 * 5 + 1] = 2.0 * lam;
        m.P[0 * 5 + 4] = p_done;
        m.P[1 * 5 + 0] = mu;
        m.P[1 * 5 + 1] = 1.0 - mu - lam;
        m.P[1 * 5 + 2] = lam;
        m.P[2 * 5 + 1] = mu;
        m.P[2 * 5 + 2] = 1.0 - mu - lam;
        m.P[2 * 5 + 3] = lam;
        m.P[3 * 5 + 3] = 1.0;
        m.P[4 * 5 + 4] = 1.0;
        suite.push_back(std::move(b));
    }

    // 5. Dual-Redundant Avionics Flight Computer (Bounded H = 100 flight intervals)
    {
        DtmcBenchmark b;
        b.name = "DTMC-Avionics-Dual-Flight-Computer";
        b.domain = "Aerospace/DO178C";
        b.time_unit = "flights";
        b.expected_verdict = oracle::PctlVerdict::SATISFIED;
        auto& m = b.model;
        m.num_states = 5; // 0: DualActive, 1: SingleActive, 2: BackupMonitor, 3: LossOfControl, 4: SafeMissionDone
        m.init_state = 0;
        m.fail_states = {3};
        m.safe_absorbing_states = {4};
        m.horizon = 100;
        m.pctl_threshold = 1e-4; // >= 99.99% 100-flight reliability
        m.P.assign(25, 0.0);
        const double lam = 0.005;
        const double mu = 0.95; // turnaround pre-flight swap
        const double p_done = 0.01;
        m.P[0 * 5 + 0] = 1.0 - 2.0 * lam - p_done;
        m.P[0 * 5 + 1] = 2.0 * lam;
        m.P[0 * 5 + 4] = p_done;
        m.P[1 * 5 + 0] = mu;
        m.P[1 * 5 + 1] = 1.0 - mu - lam;
        m.P[1 * 5 + 2] = lam;
        m.P[2 * 5 + 1] = mu;
        m.P[2 * 5 + 2] = 1.0 - mu - lam;
        m.P[2 * 5 + 3] = lam;
        m.P[3 * 5 + 3] = 1.0;
        m.P[4 * 5 + 4] = 1.0;
        suite.push_back(std::move(b));
    }

    // 6. Under-Provisioned N+0 Single-Point-of-Failure AI Campus (FAILS 99.999% SLA!)
    {
        DtmcBenchmark b;
        b.name = "DTMC-AI-Campus-N0-SPOF-SLA-FAIL";
        b.domain = "AICampus/UnderProvisioned";
        b.time_unit = "weeks";
        b.expected_verdict = oracle::PctlVerdict::VIOLATED;
        auto& m = b.model;
        m.num_states = 3; // 0: SingleFeed, 1: OUTAGE_FAIL, 2: SAFE_YEAR_DONE
        m.init_state = 0;
        m.fail_states = {1};
        m.safe_absorbing_states = {2};
        m.horizon = 0;
        m.pctl_threshold = 1e-5; // 99.999% five-nines SLA
        m.P.assign(9, 0.0);
        const double lam = 0.003;
        const double p_done = 1.0 / 52.0;
        m.P[0 * 3 + 0] = 1.0 - lam - p_done;
        m.P[0 * 3 + 1] = lam;
        m.P[0 * 3 + 2] = p_done;
        m.P[1 * 3 + 1] = 1.0;
        m.P[2 * 3 + 2] = 1.0;
        suite.push_back(std::move(b));
    }

    return suite;
}

// 4-Core OpenMP parameter sweep over 64 (failure_rate, repair_rate) reliability curves,
// each independently certified by the frozen v9 oracle.
inline DtmcOmpSweepResult run_dtmc_omp_sweep(int num_curves = 64, int num_threads = 4) {
    DtmcOmpSweepResult sr;
    sr.total_curves = num_curves;

    // Build 64 parameter grid points: 8 failure rates x 8 repair rates.
    std::vector<oracle::DtmcModel> models;
    models.reserve(static_cast<std::size_t>(num_curves));
    for (int idx = 0; idx < num_curves; ++idx) {
        const int i = idx / 8;
        const int j = idx % 8;
        const double lam = 0.001 + 0.0015 * static_cast<double>(i); // 0.001 .. 0.0115
        const double mu = 0.55 + 0.05 * static_cast<double>(j);     // 0.55 .. 0.90
        auto m = detail::make_ai_campus_n11_model(lam, mu, 1.0 / 52.0, 1e-5);
        // Also use bounded horizon = 52 weeks on half of curves to exercise both paths.
        if (idx % 2 == 1) {
            m.horizon = 52;
        }
        models.push_back(std::move(m));
    }

    auto run_pass = [&](int threads, int& out_cert, int& out_sat, int& out_viol) -> double {
        int cert_cnt = 0;
        int sat_cnt = 0;
        int viol_cnt = 0;
        const auto t0 = std::chrono::steady_clock::now();
#ifdef _OPENMP
#pragma omp parallel for num_threads(threads) schedule(dynamic) reduction(+ : cert_cnt, sat_cnt, viol_cnt)
#endif
        for (int idx = 0; idx < num_curves; ++idx) {
            auto r = verify_dtmc_pctl("sweep", "AICampus/Sweep", "weeks", models[static_cast<std::size_t>(idx)]);
            if (r.certified) ++cert_cnt;
            if (r.verdict == oracle::PctlVerdict::SATISFIED) {
                ++sat_cnt;
            } else {
                ++viol_cnt;
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        out_cert = cert_cnt;
        out_sat = sat_cnt;
        out_viol = viol_cnt;
        return std::chrono::duration<double, std::milli>(t1 - t0).count();
    };

    int c1 = 0, s1 = 0, v1 = 0;
    sr.time_1t_ms = run_pass(1, c1, s1, v1);

    int c4 = 0, s4 = 0, v4 = 0;
    sr.time_4t_ms = run_pass(num_threads, c4, s4, v4);

    sr.certified_curves = (c1 == c4) ? c4 : std::min(c1, c4);
    sr.satisfied_curves = s4;
    sr.violated_curves = v4;
    sr.speedup_4t = (sr.time_4t_ms > 1e-9) ? (sr.time_1t_ms / sr.time_4t_ms) : 1.0;
    return sr;
}

} // namespace northstar::dtmc_verify
