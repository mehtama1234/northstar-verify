#include "../oracle/nn_timed_oracle.hpp"
#include "../solvers/v19_nn_crown_verify.hpp"
#include "../solvers/v20_timed_automata_dbm.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::nn_verify;
using namespace northstar::timed_verify;

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool cond, const std::string& label) {
    if (cond) {
        ++g_passed;
        std::cout << "  [PASS] " << label << "\n";
    } else {
        ++g_failed;
        std::cerr << "  [FAIL] " << label << "\n";
    }
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v8.0.0 Adversarial & E2E Oracle Tests ===\n";

    // ------------------------------------------------------------------
    // Part A: v19 Neural-Network CROWN + B&B Positive & Adversarial Tests
    // ------------------------------------------------------------------
    auto nn_suite = build_nn_benchmark_suite();
    check(nn_suite.size() == 7, "v19 benchmark suite contains 7 safety-critical MLP controllers");

    std::vector<NnVerifyResult> nn_results;
    bool all_nn_ok = true;
    int safe_count = 0;
    int unsafe_count = 0;
    for (const auto& b : nn_suite) {
        auto r = verify_nn_robustness(b.name, b.domain, b.net, b.spec, 128, 4);
        const bool ok = r.certified && (r.status == b.expected_status);
        if (!ok) {
            std::cerr << "    [DEBUG] " << b.name << " status=" << nn_status_str(r.status)
                      << " expected=" << nn_status_str(b.expected_status)
                      << " cert=" << r.certified << " ibp_w=" << r.ibp_width
                      << " crown_w=" << r.crown_width << " crown_lo=" << r.crown_lo
                      << " bnb_lo=" << r.bnb_lo << " leaves=" << r.bnb_leaves
                      << " reason=" << r.oracle_reason << "\n";
            all_nn_ok = false;
        }
        if (r.status == NnStatus::SAFE) ++safe_count;
        if (r.status == NnStatus::UNSAFE) ++unsafe_count;
        nn_results.push_back(std::move(r));
    }
    check(all_nn_ok && safe_count == 6 && unsafe_count == 1,
          "v19 all 7 MLP controllers (6 SAFE + 1 UNSAFE) certified by frozen v8 oracle");

    // Check tightening ratios and 2048+ adversarial samples on SAFE controllers
    double max_tight = 0.0;
    bool all_samples_ok = true;
    for (const auto& r : nn_results) {
        if (r.status == NnStatus::SAFE) {
            max_tight = std::max(max_tight, r.crown_tightening_ratio);
            if (r.samples_checked < 2048) all_samples_ok = false;
        }
    }
    check(max_tight >= 3.0, "v19 CROWN achieves >= 3x bound tightening vs naive IBP");
    check(all_samples_ok, "v19 SAFE proofs cross-checked against >= 2048 adversarial corner/Halton/PGD samples");

    // Check LaneKeep B&B actually split leaves to certify SAFE
    const auto& lanekeep_res = nn_results[5];
    check(lanekeep_res.status == NnStatus::SAFE && lanekeep_res.certified && lanekeep_res.bnb_leaves > 1,
          "v19 LaneKeep controller proves SAFE via multi-leaf 4-core OpenMP B&B");

    // Adversarial v19 tests using ACAS-Xu SAFE certificate (index 0) and UNSAFE counterexample (index 6)
    const auto& acas_bench = nn_suite[0];
    const auto& acas_res = nn_results[0];

    // Adv 1: Forged global_min_lb inflated above oracle bound
    {
        NnSafeCert forged = acas_res.safe_cert;
        forged.global_min_lb += 0.05;
        NnOracleStats st;
        check(!verify_nn_safe_certificate(acas_bench.net, acas_bench.spec, forged, true, &st),
              "v19 ADV: rejects forged overly-tight global_min_lb");
    }

    // Adv 2: Forged leaf claimed_lb inflated above outward CROWN
    {
        NnSafeCert forged = acas_res.safe_cert;
        forged.nodes[0].leaf.claimed_lb += 0.05;
        NnOracleStats st;
        check(!verify_nn_safe_certificate(acas_bench.net, acas_bench.spec, forged, true, &st),
              "v19 ADV: rejects forged leaf claimed_lb");
    }

    // Adv 3: Forged overly-tight pre-activation bounds
    {
        NnSafeCert forged = acas_res.safe_cert;
        forged.nodes[0].leaf.layer_relax[0].pre_lo[0] += 0.5;
        NnOracleStats st;
        check(!verify_nn_safe_certificate(acas_bench.net, acas_bench.spec, forged, true, &st),
              "v19 ADV: rejects forged overly-tight pre-activation bounds");
    }

    // Adv 4: Forged unsound ReLU upper relaxation (lowered upper_intercept on an unstable neuron)
    {
        NnSafeCert forged = acas_res.safe_cert;
        auto& rel = forged.nodes[0].leaf.layer_relax[0];
        bool tampered = false;
        for (std::size_t i = 0; i < rel.pre_lo.size(); ++i) {
            if (rel.pre_lo[i] < 0.0 && rel.pre_hi[i] > 0.0) {
                rel.upper_intercept[i] -= 0.05;
                tampered = true;
                break;
            }
        }
        if (!tampered) {
            rel.lower_intercept[0] += 0.1; // also unsound
        }
        NnOracleStats st;
        check(!verify_nn_safe_certificate(acas_bench.net, acas_bench.spec, forged, true, &st),
              "v19 ADV: rejects unsound ReLU triangle relaxation");
    }

    // Adv 5: Forged incomplete box cover (gap in input domain)
    {
        NnSafeCert forged = acas_res.safe_cert;
        forged.nodes[0].leaf.box_hi[0] -= 0.01;
        NnOracleStats st;
        check(!verify_nn_safe_certificate(acas_bench.net, acas_bench.spec, forged, true, &st),
              "v19 ADV: rejects leaf box with coverage gap");
    }

    // Adv 6: Forged UNSAFE counterexample outside L-inf ball
    {
        const auto& unsafe_bench = nn_suite[6];
        NnCounterexampleCert forged = nn_results[6].counterexample;
        forged.x_star[0] = unsafe_bench.spec.x0[0] + unsafe_bench.spec.eps[0] + 0.05;
        NnOracleStats st;
        check(!verify_nn_counterexample(unsafe_bench.net, unsafe_bench.spec, forged, &st),
              "v19 ADV: rejects counterexample outside L-inf ball");
    }

    // Adv 7: Forged UNSAFE counterexample that does not violate safety (margin >= 0)
    {
        NnCounterexampleCert forged;
        forged.x_star = acas_bench.spec.x0; // SAFE center point
        NnOracleStats st;
        check(!verify_nn_counterexample(acas_bench.net, acas_bench.spec, forged, &st),
              "v19 ADV: rejects non-violating counterexample (margin >= 0)");
    }

    // ------------------------------------------------------------------
    // Part B: v20 Timed-Automata DBM Positive & Adversarial Tests
    // ------------------------------------------------------------------
    auto ta_suite = build_timed_benchmark_suite();
    check(ta_suite.size() == 6, "v20 benchmark suite contains 6 real-time safety protocols");

    std::vector<TimedVerifyResult> ta_results;
    bool all_ta_ok = true;
    int ta_safe = 0;
    int ta_unsafe = 0;
    for (const auto& b : ta_suite) {
        auto r = verify_timed_automaton(b.name, b.domain, b.time_unit, b.ta);
        const bool ok = r.certified && (r.status == b.expected_status);
        if (!ok) {
            std::cerr << "    [DEBUG] " << b.name << " status=" << timed_status_str(r.status)
                      << " expected=" << timed_status_str(b.expected_status)
                      << " cert=" << r.certified << " reason=" << r.oracle_reason << "\n";
            all_ta_ok = false;
        }
        if (r.status == TimedStatus::SAFE) ++ta_safe;
        if (r.status == TimedStatus::UNSAFE) ++ta_unsafe;
        ta_results.push_back(std::move(r));
    }
    check(all_ta_ok && ta_safe == 4 && ta_unsafe == 2,
          "v20 all 6 timed-automata protocols (4 SAFE + 2 UNSAFE) certified by frozen v8 oracle");

    const auto& fischer_safe_b = ta_suite[3];
    const auto& fischer_safe_r = ta_results[3];
    check(fischer_safe_r.invariant_zones >= 4 && fischer_safe_r.transitions_checked >= 4,
          "v20 Fischer SAFE (A=2 < B=4) produces non-trivial closed DBM inductive invariant");

    const auto& fischer_bug_b = ta_suite[5];
    const auto& fischer_bug_r = ta_results[5];
    check(fischer_bug_r.trace_length >= 4 && fischer_bug_r.certified,
          "v20 Fischer UNSAFE (A=4 > B=2) synthesizes exact rational mutual-exclusion violation trace");

    // Adv 8: Forged SAFE DBM certificate missing a reachable zone
    {
        TimedSafeCert forged = fischer_safe_r.safe_cert;
        forged.zones.pop_back();
        TimedOracleStats st;
        check(!verify_timed_safe_certificate(fischer_safe_b.ta, forged, &st),
              "v20 ADV: rejects incomplete DBM certificate missing reachable zone");
    }

    // Adv 9: Forged SAFE DBM certificate with non-canonical matrix entry
    {
        TimedSafeCert forged = ta_results[0].safe_cert;
        for (auto& z : forged.zones) {
            if (z.location == 1) {
                z.at(0, 1) = DbmEntry::le(5); // violates c_0 - c_1 <= 0
                break;
            }
        }
        TimedOracleStats st;
        check(!verify_timed_safe_certificate(ta_suite[0].ta, forged, &st),
              "v20 ADV: rejects non-canonical / invalid DBM entry");
    }

    // Adv 10: Forged SAFE DBM certificate containing a BAD location zone
    {
        TimedSafeCert forged = ta_results[0].safe_cert;
        SymbolicZone bad_z = forged.zones[0];
        bad_z.location = 5; // BAD_DEADLINE_MISS
        forged.zones.push_back(bad_z);
        TimedOracleStats st;
        check(!verify_timed_safe_certificate(ta_suite[0].ta, forged, &st),
              "v20 ADV: rejects DBM certificate containing a BAD location");
    }

    // Adv 11: Forged UNSAFE timed trace with negative delay
    {
        TimedCounterexampleCert forged = fischer_bug_r.counterexample;
        forged.steps[0].delay_num = -1;
        TimedOracleStats st;
        check(!verify_timed_counterexample(fischer_bug_b.ta, forged, &st),
              "v20 ADV: rejects timed counterexample with negative delay");
    }

    // Adv 12: Forged UNSAFE timed trace with missing transition (skipped step)
    {
        TimedCounterexampleCert forged = fischer_bug_r.counterexample;
        forged.steps.erase(forged.steps.begin() + 1);
        TimedOracleStats st;
        check(!verify_timed_counterexample(fischer_bug_b.ta, forged, &st),
              "v20 ADV: rejects timed counterexample with missing transition");
    }

    // Adv 13: Forged UNSAFE timed trace ending in a non-BAD location
    {
        TimedCounterexampleCert forged = fischer_bug_r.counterexample;
        forged.steps.pop_back();
        TimedOracleStats st;
        check(!verify_timed_counterexample(fischer_bug_b.ta, forged, &st),
              "v20 ADV: rejects timed counterexample not reaching a BAD location");
    }

    std::cout << "=== Summary: " << g_passed << " passed, " << g_failed << " failed ===\n";
    return (g_failed == 0) ? 0 : 1;
}
