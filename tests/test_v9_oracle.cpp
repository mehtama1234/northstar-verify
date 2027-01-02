#include "../oracle/sos_pctl_oracle.hpp"
#include "../solvers/v21_sos_lyapunov.hpp"
#include "../solvers/v22_dtmc_pctl.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>

using namespace northstar::oracle;
using namespace northstar::sos_verify;
using namespace northstar::dtmc_verify;

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool cond, const std::string& name) {
    if (cond) {
        ++g_passed;
        std::cout << "  [PASS] " << name << "\n";
    } else {
        ++g_failed;
        std::cerr << "  [FAIL] " << name << "\n";
    }
}

} // namespace

int main() {
    std::cout << "Running NorthStar-Verify v9.0.0 Frozen Oracle & Solver Adversarial Tests...\n";

    auto sos_suite = build_sos_benchmark_suite();
    check(sos_suite.size() == 7, "T01: SOS benchmark suite has 7 systems");

    // T02..T08: Positive end-to-end tests for all 7 SOS systems.
    std::vector<SosVerifyResult> sos_res;
    for (std::size_t i = 0; i < sos_suite.size(); ++i) {
        auto r = verify_sos_benchmark(sos_suite[i]);
        bool ok = r.certified && (r.status == sos_suite[i].expected_status);
        if (r.status != SosStatus::UNSTABLE) {
            ok = ok && (r.min_cholesky_pivot > 0.0) && (r.max_poly_identity_err < 1e-12);
        } else {
            ok = ok && (r.unstable_lambda > 0.5) && (r.max_poly_identity_err < 1e-12);
        }
        check(ok, "T0" + std::to_string(i + 2) + ": v21 " + r.name + " certified (" + sos_status_str(r.status) + ")");
        sos_res.push_back(std::move(r));
    }

    // T09: Adversarial — Indefinite Gram matrix Q_V rejected.
    {
        auto cert = sos_res[0].certificate;
        cert.gram_V.Q[0] = -0.1; // breaks PD
        auto rep = verify_sos_certificate(sos_suite[0].problem, cert);
        check(!rep.ok, "T09: Adversarial indefinite Gram matrix Q_V rejected (" + rep.reason + ")");
    }

    // T10: Adversarial — Non-symmetric Gram matrix Q_D rejected.
    {
        auto cert = sos_res[5].certificate;
        cert.gram_D.Q[0 * 5 + 1] += 1e-6; // asymmetry > 1e-12
        auto rep = verify_sos_certificate(sos_suite[5].problem, cert);
        check(!rep.ok, "T10: Adversarial asymmetric Gram matrix Q_D rejected (" + rep.reason + ")");
    }

    // T11: Adversarial — Polynomial coefficient mismatch rejected.
    {
        auto cert = sos_res[0].certificate;
        cert.gram_D.Q[0] += 1e-5; // still PD, but breaks m^T Q_D m == -V_dot
        auto rep = verify_sos_certificate(sos_suite[0].problem, cert);
        check(!rep.ok, "T11: Adversarial polynomial identity mismatch rejected (" + rep.reason + ")");
    }

    // T12: Adversarial — NaN entry in Gram matrix rejected.
    {
        auto cert = sos_res[3].certificate;
        cert.gram_D.Q[0] = std::numeric_limits<double>::quiet_NaN();
        auto rep = verify_sos_certificate(sos_suite[3].problem, cert);
        check(!rep.ok, "T12: Adversarial NaN in Gram matrix rejected (" + rep.reason + ")");
    }

    // T13: Adversarial — Forged UNSTABLE_WITNESS (wrong eigenvector / non-positive eigenvalue) rejected.
    {
        auto cert = sos_res[6].certificate;
        cert.unstable_eigvec[0] += 0.05;
        auto rep1 = verify_sos_certificate(sos_suite[6].problem, cert);

        auto cert2 = sos_res[6].certificate;
        cert2.unstable_lambda = -2.0; // stable eigenvalue cannot prove instability
        auto rep2 = verify_sos_certificate(sos_suite[6].problem, cert2);
        check(!rep1.ok && !rep2.ok, "T13: Adversarial forged UNSTABLE_WITNESS rejected");
    }

    // T14: Positive — All 6 DTMC reliability models certified.
    auto dtmc_suite = build_dtmc_benchmark_suite();
    std::vector<DtmcVerifyResult> dtmc_res;
    bool all_dtmc_ok = (dtmc_suite.size() == 6);
    for (const auto& b : dtmc_suite) {
        auto r = verify_dtmc_pctl(b.name, b.domain, b.time_unit, b.model);
        bool ok = r.certified &&
                  (r.verdict == b.expected_verdict) &&
                  (r.max_row_sum_err < 1e-13) &&
                  (r.reach_residual_inf < 1e-12) &&
                  (r.mttf_residual_inf < 1e-12);
        if (!ok) {
            std::cerr << "    DTMC failure on " << b.name << ": " << r.oracle_reason << "\n";
            all_dtmc_ok = false;
        }
        dtmc_res.push_back(std::move(r));
    }
    // Specifically check 100 MW AI Campus N-1-1 proves >= 99.999% availability and N+0 fails it.
    bool campus_ok = (dtmc_res[1].verdict == PctlVerdict::SATISFIED && dtmc_res[1].availability_pct >= 99.999) &&
                     (dtmc_res[5].verdict == PctlVerdict::VIOLATED && dtmc_res[5].availability_pct < 99.0);
    check(all_dtmc_ok && campus_ok, "T14: v22 all 6 DTMC reliability models certified (AI Campus N-1-1 >= 99.999%, N+0 VIOLATED)");

    // T15: Positive — 4-Core OpenMP 64-curve reliability parameter sweep certified.
    {
        auto sw = run_dtmc_omp_sweep(64, 4);
        check(sw.total_curves == 64 && sw.certified_curves == 64 && sw.satisfied_curves > 0 && sw.violated_curves > 0,
              "T15: v22 4-Core OpenMP 64-curve sweep 64/64 certified");
    }

    // T16: Adversarial — Non-stochastic DTMC row sum rejected.
    {
        auto bad_model = dtmc_suite[1].model;
        bad_model.P[0] += 1e-6; // row 0 sum != 1
        auto rep = verify_dtmc_pctl_certificate(bad_model, dtmc_res[1].certificate);
        check(!rep.ok, "T16: Adversarial non-stochastic DTMC row sum rejected (" + rep.reason + ")");
    }

    // T17: Adversarial — Negative probability in DTMC rejected.
    {
        auto bad_model = dtmc_suite[0].model;
        bad_model.P[1] = -0.01;
        bad_model.P[0] += 0.01;
        auto rep = verify_dtmc_pctl_certificate(bad_model, dtmc_res[0].certificate);
        check(!rep.ok, "T17: Adversarial negative DTMC probability rejected (" + rep.reason + ")");
    }

    // T18: Adversarial — Perturbed reachability vector x rejected.
    {
        auto bad_cert = dtmc_res[1].certificate;
        bad_cert.reach_x[0] += 1e-8;
        auto rep = verify_dtmc_pctl_certificate(dtmc_suite[1].model, bad_cert);
        check(!rep.ok, "T18: Adversarial wrong reachability vector x rejected (" + rep.reason + ")");
    }

    // T19: Adversarial — Perturbed MTTF vector m rejected.
    {
        auto bad_cert = dtmc_res[1].certificate;
        bad_cert.mttf_m[0] += 1e-6;
        auto rep = verify_dtmc_pctl_certificate(dtmc_suite[1].model, bad_cert);
        check(!rep.ok, "T19: Adversarial wrong MTTF vector m rejected (" + rep.reason + ")");
    }

    // T20: Adversarial — Unsoundly tight interval [p_lo, p_hi] & forged PCTL verdict rejected.
    {
        // Unsoundly tight bounded interval on QEC survival (bench 2).
        auto bad_bound = dtmc_res[2].certificate;
        bad_bound.p_hi = bad_bound.p_point - 1e-9;
        auto rep1 = verify_dtmc_pctl_certificate(dtmc_suite[2].model, bad_bound);

        // Forged SATISFIED verdict on N+0 SPOF campus (bench 5).
        auto bad_verdict = dtmc_res[5].certificate;
        bad_verdict.verdict = PctlVerdict::SATISFIED;
        auto rep2 = verify_dtmc_pctl_certificate(dtmc_suite[5].model, bad_verdict);

        // Forged VIOLATED verdict on Five-Nines AI Campus (bench 1).
        auto bad_verdict2 = dtmc_res[1].certificate;
        bad_verdict2.verdict = PctlVerdict::VIOLATED;
        auto rep3 = verify_dtmc_pctl_certificate(dtmc_suite[1].model, bad_verdict2);

        check(!rep1.ok && !rep2.ok && !rep3.ok, "T20: Adversarial unsoundly tight bounds & forged PCTL verdicts rejected");
    }

    std::cout << "\nSummary: " << g_passed << "/" << (g_passed + g_failed) << " v9 oracle tests passed.\n";
    return (g_failed == 0) ? 0 : 1;
}
