#include "../oracle/ltl_hybrid_oracle.hpp"
#include "../solvers/v23_ltl_buchi.hpp"
#include "../solvers/v24_hybrid_flowpipe.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::ltl_verify;
using namespace northstar::hybrid_verify;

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
    std::cout << "Running NorthStar-Verify v10.0.0 Frozen Oracle & Solver Adversarial Tests...\n";

    // =========================================================================
    // Part A: v23 Certified LTL Nested-DFS Buchi Model Checker Tests
    // =========================================================================
    auto ltl_suite = build_ltl_benchmark_suite();
    check(ltl_suite.size() == 6, "T01: LTL benchmark suite has 6 reactive protocols");

    std::vector<LtlVerifyResult> ltl_res;
    for (std::size_t i = 0; i < ltl_suite.size(); ++i) {
        auto r = verify_ltl_benchmark(ltl_suite[i]);
        bool ok = r.certified && (r.verdict == ltl_suite[i].expected_verdict);
        if (r.verdict == LtlVerdict::SATISFIED) {
            ok = ok && (r.product_states_explored > 0) && (r.scc_count > 0);
        } else {
            ok = ok && (r.lasso_cycle_len > 0);
        }
        if (!ok) {
            std::cerr << "    LTL failure on " << r.name << ": " << r.oracle_reason << "\n";
        }
        check(ok, "T0" + std::to_string(i + 2) + ": v23 " + r.name + " certified (" + ltl_verdict_str(r.verdict) + ")");
        ltl_res.push_back(std::move(r));
    }

    // T08: Adversarial LTL — Incomplete reachable product set rejected.
    {
        auto cert = ltl_res[0].certificate;
        cert.reachable_states.pop_back();
        auto rep = verify_ltl_certificate(ltl_suite[0].kripke, ltl_suite[0].neg_buchi, cert);
        check(!rep.ok, "T08: Adversarial incomplete reachable product set rejected (" + rep.reason + ")");
    }

    // T09: Adversarial LTL — Forged SATISFIED on buggy Priority Arbiter rejected by Tarjan SCC.
    {
        LtlCertificate forged;
        forged.verdict = LtlVerdict::SATISFIED;
        // Include ALL product states so closure holds, forcing independent Tarjan SCC to catch the accepting cycle!
        for (int ks = 0; ks < ltl_suite[4].kripke.num_states; ++ks) {
            for (int bs = 0; bs < ltl_suite[4].neg_buchi.num_states; ++bs) {
                forged.reachable_states.push_back({ks, bs});
            }
        }
        auto rep = verify_ltl_certificate(ltl_suite[4].kripke, ltl_suite[4].neg_buchi, forged);
        check(!rep.ok, "T09: Adversarial forged SATISFIED on Priority-Arbiter bug caught by Tarjan SCC (" + rep.reason + ")");
    }

    // T10: Adversarial LTL — Forged lasso with illegal transition rejected.
    {
        auto cert = ltl_res[5].certificate;
        // Corrupt a state inside the cycle to an unreachable/illegal target
        cert.cycle[0].k_state = 0; // NORMAL does not illegally transition mid-livelock
        auto rep = verify_ltl_certificate(ltl_suite[5].kripke, ltl_suite[5].neg_buchi, cert);
        check(!rep.ok, "T10: Adversarial forged lasso with illegal transition rejected (" + rep.reason + ")");
    }

    // T11: Adversarial LTL — Forged lasso with broken cycle closure rejected.
    {
        auto cert = ltl_res[5].certificate;
        if (cert.cycle.size() > 1) {
            cert.cycle.pop_back(); // breaks cycle.back() -> cycle.front()
        } else {
            cert.cycle.push_back({5, 0}); // illegal close
        }
        auto rep = verify_ltl_certificate(ltl_suite[5].kripke, ltl_suite[5].neg_buchi, cert);
        check(!rep.ok, "T11: Adversarial forged lasso with broken cycle closure rejected (" + rep.reason + ")");
    }

    // T12: Adversarial LTL — Forged lasso with zero accepting Buchi states in cycle rejected.
    {
        LtlCertificate forged;
        forged.verdict = LtlVerdict::VIOLATED;
        // Valid cycle in Failover-Livelock staying in b_state=0 (non-accepting): NORMAL -> NORMAL
        forged.cycle = {{0, 0}};
        auto rep = verify_ltl_certificate(ltl_suite[5].kripke, ltl_suite[5].neg_buchi, forged);
        check(!rep.ok, "T12: Adversarial non-accepting lasso cycle rejected (" + rep.reason + ")");
    }

    // =========================================================================
    // Part B: v24 Certified Hybrid-Automaton Outward-Rounded Flowpipe Tests
    // =========================================================================
    auto hyb_suite = build_hybrid_benchmark_suite();
    check(hyb_suite.size() == 6, "T13: Hybrid benchmark suite has 6 cyber-physical systems");

    std::vector<HybridVerifyResult> hyb_res;
    for (std::size_t i = 0; i < hyb_suite.size(); ++i) {
        auto r = verify_hybrid_benchmark(hyb_suite[i]);
        bool ok = r.certified && (r.status == hyb_suite[i].expected_status);
        if (r.status == HybridStatus::SAFE) {
            ok = ok && (r.segments_checked > 0) && (r.rk4_trajectories_checked >= 1024) && (r.rk4_unsound_count == 0);
        } else {
            ok = ok && (r.bad_time > 0.0) && (r.mode_switches_checked >= 1);
        }
        if (!ok) {
            std::cerr << "    Hybrid failure on " << r.name << ": " << r.oracle_reason << "\n";
        }
        check(ok, "T" + std::to_string(i + 14) + ": v24 " + r.name + " certified (" + hybrid_status_str(r.status) + ")");
        hyb_res.push_back(std::move(r));
    }

    // T20: Positive — OpenMP multi-initial-box refinement + combined init_grid certified.
    {
        auto omp_res = run_hybrid_omp_refinement(4, 4);
        check(omp_res.total_boxes == 16 && omp_res.certified_boxes == 16 && omp_res.combined_grid_certified,
              "T20: v24 OpenMP multi-initial-box refinement (16/16 + combined grid) certified");
    }

    // T21: Adversarial Hybrid — Unsoundly tight Picard-Lindelof enclosure & Taylor endpoint rejected.
    {
        auto bad_picard = hyb_res[0].certificate;
        bad_picard.segments[0].enclosure.hi[0] = bad_picard.segments[0].x_start.hi[0];
        auto rep1 = verify_hybrid_certificate(hyb_suite[0].ha, bad_picard);

        auto bad_taylor = hyb_res[0].certificate;
        bad_taylor.segments[0].x_end.hi[0] -= 0.05;
        auto rep2 = verify_hybrid_certificate(hyb_suite[0].ha, bad_taylor);

        check(!rep1.ok && !rep2.ok,
              "T21: Adversarial unsoundly tight Picard enclosure & Taylor endpoint rejected");
    }

    // T22: Adversarial Hybrid — Missing mode-switch target & forged UNSAFE counterexamples rejected.
    {
        // Drop all mode-1 segments from Thermostat SAFE -> mode-switch closure fails!
        auto missing_sw = hyb_res[0].certificate;
        std::vector<FlowpipeSegment> only_m0;
        for (const auto& s : missing_sw.segments) {
            if (s.mode == 0) only_m0.push_back(s);
        }
        missing_sw.segments = std::move(only_m0);
        auto rep1 = verify_hybrid_certificate(hyb_suite[0].ha, missing_sw);

        // Forged UNSAFE counterexample that jumps prematurely before guard holds!
        auto bad_jump = hyb_res[4].certificate;
        bad_jump.steps.insert(bad_jump.steps.begin(), {ConcreteStepKind::JUMP, 0.0, 0});
        auto rep2 = verify_hybrid_certificate(hyb_suite[4].ha, bad_jump);

        // Forged UNSAFE counterexample that stops early before entering BAD!
        auto short_ce = hyb_res[5].certificate;
        short_ce.steps.resize(1);
        short_ce.steps[0].dt = 0.2;
        auto rep3 = verify_hybrid_certificate(hyb_suite[5].ha, short_ce);

        check(!rep1.ok && !rep2.ok && !rep3.ok,
              "T22: Adversarial missing mode-switch & forged UNSAFE trajectories rejected");
    }

    std::cout << "\nSummary: " << g_passed << "/" << (g_passed + g_failed) << " v10 oracle tests passed.\n";
    return (g_failed == 0) ? 0 : 1;
}
