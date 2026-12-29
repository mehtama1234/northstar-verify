#include "../benchmarks/cnf_suite.hpp"
#include "../oracle/drat_checker.hpp"
#include "../oracle/farkas_oracle.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v10_certified_lra_simplex.hpp"
#include "../solvers/v11_drone_cbf_safety.hpp"
#include "../solvers/v12_parallel_drat_portfolio.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::lra;
using namespace northstar::drone;
using namespace northstar::solvers;
using namespace northstar::benchmarks;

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

LraInstance make_simple_infeasible_lra() {
    // x >= 5 (-x <= -5) and x <= 3 -> infeasible!
    // Farkas certificate: y = [1, 1] -> y^T A = 0, y^T b = -2 < 0.
    LraInstance inst;
    inst.num_vars = 1;
    inst.A = {{-1.0}, {1.0}};
    inst.b = {-5.0, 3.0};
    return inst;
}

LraInstance make_simple_lp() {
    // min 2*x0 + 3*x1
    // s.t. x0 + x1 >= 4  (-x0 - x1 <= -4)
    //      x0 >= 0       (-x0 <= 0)
    //      x1 >= 0       (-x1 <= 0)
    // Optimal primal: x = (4, 0), obj = 8.
    // Optimal dual: y = (2, 0, 1) -> A^T y + c = (-2-0+2, -2-1+3) = (0, 0), -b^T y = 8.
    LraInstance inst;
    inst.num_vars = 2;
    inst.c = {2.0, 3.0};
    inst.A = {{-1.0, -1.0}, {-1.0, 0.0}, {0.0, -1.0}};
    inst.b = {-4.0, 0.0, 0.0};
    return inst;
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v4.0.0 Adversarial & Positive Oracle Tests ===\n";

    // Test 1: Valid SAT primal accepted
    {
        LraInstance inst;
        inst.num_vars = 2;
        inst.A = {{1.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0}};
        inst.b = {5.0, -1.0, -1.0};
        auto r = verify_lra_primal(inst, {2.0, 2.5});
        check(r.ok && r.max_violation < 1e-9, "T01: Valid SAT primal witness accepted");
    }

    // Test 2: Infeasible primal rejected
    {
        LraInstance inst;
        inst.num_vars = 2;
        inst.A = {{1.0, 1.0}, {-1.0, 0.0}};
        inst.b = {5.0, -1.0};
        auto r = verify_lra_primal(inst, {3.0, 2.001});
        check(!r.ok && r.max_violation > 1e-4, "T02: Infeasible primal witness rejected");
    }

    // Test 3: Non-finite primal (NaN) rejected
    {
        LraInstance inst;
        inst.num_vars = 1;
        inst.A = {{1.0}};
        inst.b = {1.0};
        auto r = verify_lra_primal(inst, {std::numeric_limits<double>::quiet_NaN()});
        check(!r.ok, "T03: NaN primal witness rejected");
    }

    // Test 4: Valid UNSAT Farkas certificate accepted
    {
        auto inst = make_simple_infeasible_lra();
        auto r = verify_farkas_certificate(inst, {1.0, 1.0});
        check(r.ok && r.yTA_inf_norm < 1e-9 && r.yTb < -1e-7,
              "T04: Valid UNSAT Farkas certificate accepted");
    }

    // Test 5: Negative Farkas multiplier y_i rejected
    {
        auto inst = make_simple_infeasible_lra();
        auto r = verify_farkas_certificate(inst, {-1.0, -1.0});
        check(!r.ok && r.min_y < -1e-12, "T05: Negative Farkas multiplier y_i rejected");
    }

    // Test 6: Non-zero y^T A rejected
    {
        auto inst = make_simple_infeasible_lra();
        auto r = verify_farkas_certificate(inst, {2.0, 1.0}); // y^T A = [-1] != 0
        check(!r.ok && r.yTA_inf_norm > 0.5, "T06: Non-zero y^T A rejected");
    }

    // Test 7: Non-negative y^T b rejected (y = 0 or feasible system)
    {
        LraInstance inst;
        inst.num_vars = 1;
        inst.A = {{-1.0}, {1.0}};
        inst.b = {-1.0, 5.0}; // 1 <= x <= 5 (feasible!)
        auto r1 = verify_farkas_certificate(inst, {1.0, 1.0}); // y^T b = +4 > 0
        auto r2 = verify_farkas_certificate(inst, {0.0, 0.0}); // y^T b = 0
        check(!r1.ok && !r2.ok, "T07: Non-negative y^T b rejected");
    }

    // Test 8: Farkas with NaN rejected
    {
        auto inst = make_simple_infeasible_lra();
        auto r = verify_farkas_certificate(inst, {std::numeric_limits<double>::quiet_NaN(), 1.0});
        check(!r.ok, "T08: NaN Farkas certificate rejected");
    }

    // Test 9: Valid LP Strong-Duality certificate accepted
    {
        auto inst = make_simple_lp();
        auto r = verify_lp_strong_duality(inst, {4.0, 0.0}, {2.0, 0.0, 1.0});
        check(r.ok && r.duality_gap < 1e-8 && std::fabs(r.primal_obj - 8.0) < 1e-9,
              "T09: Valid LP Strong-Duality certificate accepted");
    }

    // Test 10: Suboptimal primal (nonzero LP duality gap) rejected
    {
        auto inst = make_simple_lp();
        // x = (2, 2) is feasible with obj = 10, while dual y = (2, 0, 1) has dual_obj = 8 -> gap = 2!
        auto r = verify_lp_strong_duality(inst, {2.0, 2.0}, {2.0, 0.0, 1.0});
        check(!r.ok && r.duality_gap > 1.0, "T10: Nonzero LP duality gap rejected");
    }

    // Test 11: Violated LP dual stationarity (||A^T y + c||_inf >= 1e-9) rejected
    {
        auto inst = make_simple_lp();
        auto r = verify_lp_strong_duality(inst, {4.0, 0.0}, {2.0, 0.0, 0.5});
        check(!r.ok && r.dual_stationarity_inf > 0.1, "T11: Violated LP dual stationarity rejected");
    }

    // Test 12: Negative LP dual multiplier rejected
    {
        auto inst = make_simple_lp();
        auto r = verify_lp_strong_duality(inst, {4.0, 0.0}, {2.0, -0.1, 1.0});
        check(!r.ok && r.min_y < -1e-12, "T12: Negative LP dual multiplier rejected");
    }

    // Test 13: Primal-infeasible LP solution rejected even if dual is valid
    {
        auto inst = make_simple_lp();
        auto r = verify_lp_strong_duality(inst, {3.0, 0.0}, {2.0, 0.0, 1.0}); // 3+0 < 4
        check(!r.ok && r.max_primal_violation > 0.5, "T13: Primal-infeasible LP witness rejected");
    }

    // Test 14: Valid drone nominal safe stop accepted; fake crash counterexample rejected
    {
        DroneBrakingSpec spec;
        spec.v_max = 63;
        spec.a_brake_actual = 4;
        spec.a_brake_assumed = 4;
        spec.latency_ticks = 0;
        spec.latency_compensated = false;
        DroneBrakingEval ev = evaluate_drone_braking(spec, 20, 60);
        // v=20, a=4: 20+16+12+8+4 = 60 -> d_safe = 60, d_stop = 60, NO breach!
        bool fake_ce = verify_drone_crash_counterexample(spec, 20, 60);
        check(ev.in_safe_zone && !ev.breached_wall && ev.d_stop == 60 && !fake_ce,
              "T14: Nominal drone safe stop verified & fake crash counterexample rejected");
    }

    // Test 15: Valid drone 1-tick latency crash counterexample accepted; out-of-safe-zone rejected
    {
        DroneBrakingSpec spec;
        spec.v_max = 63;
        spec.a_brake_actual = 4;
        spec.a_brake_assumed = 4;
        spec.latency_ticks = 1;
        spec.latency_compensated = false;
        DroneBrakingEval ev;
        bool valid_ce = verify_drone_crash_counterexample(spec, 20, 60, &ev);
        // d_safe = 60, d_stop = 20 + 60 = 80 > 60 -> genuine breach!
        bool out_of_safe_zone = verify_drone_crash_counterexample(spec, 20, 50);
        check(valid_ce && ev.d_stop == 80 && ev.breached_wall && !out_of_safe_zone,
              "T15: Valid drone 1-tick latency crash counterexample accepted & out-of-safe-zone rejected");
    }

    // Test 16: End-to-end v10 Certified Two-Phase Simplex (8/8 suite), v11 Drone CBF, v12 Parallel DRAT
    {
        auto suite = build_lra_lp_suite();
        bool all_lra_ok = (suite.size() == 8);
        for (const auto& b : suite) {
            auto r = solve_and_certify_lra(b.name, b.inst, b.solve_lp);
            if (!r.certified || r.status != b.expected_status) {
                std::cerr << "    LRA failure on " << b.name << ": status=" << lra_status_str(r.status)
                          << " reason=" << r.verify_reason << "\n";
                all_lra_ok = false;
            }
        }
        check(all_lra_ok, "T16: v10 Certified Two-Phase Simplex passes all 8 QF_LRA/LP benchmarks");

        auto drone_bug = synthesize_drone_latency_bug_16bit();
        check(drone_bug.certified && drone_bug.smt.status == SolveStatus::SAT &&
              drone_bug.physics_verified && drone_bug.ce_eval.breached_wall,
              "T17: v11 Drone 1-tick latency bug counterexample synthesized & physics-verified");

        auto p_unsat = solve_and_certify_v12_parallel_drat(generate_php(6), 4, 15000.0);
        auto p_sat = solve_and_certify_v12_parallel_drat(generate_nqueens(12), 4, 15000.0);
        check(p_unsat.certified && p_unsat.status == SolveStatus::UNSAT && p_unsat.drat_steps > 0 &&
              p_sat.certified && p_sat.status == SolveStatus::SAT,
              "T18: v12 4-Core Parallel CDCL+DRAT Portfolio certifies PHP-6 (DRAT) & NQueens-12 (SAT)");
    }

    std::cout << "Summary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
