#include "../oracle/nra_kinduction_oracle.hpp"
#include "../solvers/v13_certified_nra_interval.hpp"
#include "../solvers/v14_kinduction_infinite.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::nra;
using namespace northstar::kinduction;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label) {
    if (cond) {
        ++g_pass;
        std::cout << "  [PASS] " << label << "\n";
    } else {
        ++g_fail;
        std::cerr << "  [FAIL] " << label << "\n";
    }
}

CNF make_unsat_cnf_tiny() {
    CNF c;
    c.num_vars = 2;
    c.clauses = {{1, 2}, {-1, 2}, {1, -2}, {-1, -2}};
    return c;
}

DratProof make_valid_drat_tiny() {
    DratProof p;
    p.steps.push_back({DratAction::ADD, {2}});
    p.steps.push_back({DratAction::ADD, {-2}});
    p.steps.push_back({DratAction::ADD, {}});
    return p;
}

DratProof make_corrupt_drat_tiny() {
    DratProof p;
    // Bogus empty clause without derivation on a SAT/unpropagated CNF
    p.steps.push_back({DratAction::ADD, {}});
    return p;
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v5.0.0 NRA & k-Induction Adversarial Oracle Tests ===\n";

    // Test 1: Outward rounding strictly encloses non-dyadic exact arithmetic
    {
        NraPoly p;
        p.num_vars = 1;
        // f(x) = 3*x - 1 at x = 1/3 -> exact 0; outward interval must contain 0 (lo < 0 < hi)
        p.terms = {{3.0, {{0, 1}}}, {-1.0, {}}};
        double third = 1.0 / 3.0;
        Interval iv = eval_poly_outward(p, {{third, third}});
        check(iv.lo < 0.0 && iv.hi > 0.0, "1. Outward rounding strictly encloses exact real value 3*(1/3)-1 = 0");
    }

    // Test 2: Valid single-leaf UNSAT subpaving accepted
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {{4.0, {}}, {-1.0, {{0, 2}}}, {-1.0, {{1, 2}}}};
        NraBox box = {{1.5, 3.0}, {1.5, 3.0}};
        SubpavingCertificate cert;
        cert.nodes = {{true, -1, 0.0, 0.0, -1, -1}};
        auto r = verify_nra_unsat_subpaving(p, box, cert);
        check(r.ok && r.leaf_count == 1 && r.max_leaf_sup < 0.0,
              "2. Valid 1-leaf UNSAT subpaving accepted");
    }

    // Test 3: Valid multi-leaf UNSAT subpaving accepted
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {{-0.5, {{0, 2}}}, {1.0 / 12.0, {{0, 4}}}, {-1.0, {{1, 2}}}, {-0.75, {{0, 1}, {1, 1}}}};
        NraBox box = {{0.4, 1.2}, {-0.5, 0.5}};
        auto solved = solve_and_certify_nra("Pendulum-Check", "Test", p, box);
        auto r = verify_nra_unsat_subpaving(p, box, solved.cert);
        check(solved.status == NraStatus::UNSAT && r.ok && r.leaf_count >= 1 && r.max_leaf_sup < 0.0,
              "3. Valid multi-leaf UNSAT subpaving accepted (pendulum Lyapunov)");
    }

    // Test 4: Adversarial — Gapped subpaving cover rejected (left_hi < right_lo)
    {
        NraPoly p;
        p.num_vars = 1;
        // f(x) = 1 - x^2 is positive on (-1, 1), negative outside [-1, 1].
        // Malicious prover splits [-2, 2] into [-2, -1.2] and [1.2, 2], skipping [-1.2, 1.2]!
        p.terms = {{1.0, {}}, {-1.0, {{0, 2}}}};
        NraBox box = {{-2.0, 2.0}};
        SubpavingCertificate gapped;
        gapped.nodes = {
            {false, 0, -1.2, 1.2, 1, 2}, // GAP (-1.2, 1.2)!
            {true, -1, 0.0, 0.0, -1, -1},
            {true, -1, 0.0, 0.0, -1, -1}
        };
        auto r = verify_nra_unsat_subpaving(p, box, gapped);
        check(!r.ok, "4. Adversarial: Gapped subpaving cover (left_hi < right_lo) rejected");
    }

    // Test 5: Adversarial — Leaf with sup(f(B_i)) >= 0 rejected
    {
        NraPoly p;
        p.num_vars = 1;
        p.terms = {{1.0, {}}, {-1.0, {{0, 2}}}}; // f(x) = 1 - x^2 > 0 at x=0
        NraBox box = {{-2.0, 2.0}};
        SubpavingCertificate bad_leaf;
        bad_leaf.nodes = {
            {false, 0, 0.0, 0.0, 1, 2},
            {true, -1, 0.0, 0.0, -1, -1},
            {true, -1, 0.0, 0.0, -1, -1}
        };
        auto r = verify_nra_unsat_subpaving(p, box, bad_leaf);
        check(!r.ok, "5. Adversarial: Leaf with sup(f(B_i)) >= 0 rejected");
    }

    // Test 6: Adversarial — Split boundary outside parent interval rejected
    {
        NraPoly p;
        p.num_vars = 1;
        p.terms = {{-1.0, {}}};
        NraBox box = {{0.0, 1.0}};
        SubpavingCertificate bad_split;
        bad_split.nodes = {
            {false, 0, 1.5, 1.5, 1, 2},
            {true, -1, 0.0, 0.0, -1, -1},
            {true, -1, 0.0, 0.0, -1, -1}
        };
        auto r = verify_nra_unsat_subpaving(p, box, bad_split);
        check(!r.ok, "6. Adversarial: Split boundary outside parent box rejected");
    }

    // Test 7: Adversarial — Cyclic / aliased split-tree node rejected
    {
        NraPoly p;
        p.num_vars = 1;
        p.terms = {{-1.0, {}}};
        NraBox box = {{0.0, 1.0}};
        SubpavingCertificate cyclic;
        cyclic.nodes = {
            {false, 0, 0.5, 0.5, 1, 0}, // right_child points back to root 0!
            {true, -1, 0.0, 0.0, -1, -1}
        };
        auto r = verify_nra_unsat_subpaving(p, box, cyclic);
        check(!r.ok, "7. Adversarial: Cyclic split-tree node rejected");
    }

    // Test 8: Adversarial — Empty subpaving & NaN box rejected
    {
        NraPoly p;
        p.num_vars = 1;
        p.terms = {{-1.0, {}}};
        SubpavingCertificate empty_cert;
        auto r1 = verify_nra_unsat_subpaving(p, {{0.0, 1.0}}, empty_cert);
        SubpavingCertificate one_leaf;
        one_leaf.nodes = {{true, -1, 0.0, 0.0, -1, -1}};
        auto r2 = verify_nra_unsat_subpaving(p, {{std::numeric_limits<double>::quiet_NaN(), 1.0}}, one_leaf);
        check(!r1.ok && !r2.ok, "8. Adversarial: Empty subpaving and NaN box rejected");
    }

    // Test 9: Positive — Valid SAT counterexample witness accepted
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {{4.0, {}}, {-1.0, {{0, 2}}}, {-1.0, {{1, 2}}}};
        NraBox box = {{0.5, 3.0}, {0.5, 3.0}};
        auto r = verify_nra_sat_witness(p, box, {1.0, 1.0});
        check(r.ok && r.eval_inf > 0.0, "9. Valid SAT counterexample witness inside box accepted");
    }

    // Test 10: Adversarial — Out-of-box SAT witness rejected
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {{4.0, {}}, {-1.0, {{0, 2}}}, {-1.0, {{1, 2}}}};
        NraBox box = {{1.5, 3.0}, {1.5, 3.0}};
        auto r = verify_nra_sat_witness(p, box, {0.0, 0.0}); // f(0,0) = 4 > 0, but outside box!
        check(!r.ok, "10. Adversarial: Out-of-box SAT witness rejected");
    }

    // Test 11: Adversarial — False SAT witness where f(x*) < 0 rejected
    {
        NraPoly p;
        p.num_vars = 2;
        p.terms = {{4.0, {}}, {-1.0, {{0, 2}}}, {-1.0, {{1, 2}}}};
        NraBox box = {{0.5, 3.0}, {0.5, 3.0}};
        auto r = verify_nra_sat_witness(p, box, {2.5, 2.5}); // f(2.5, 2.5) = -8.5 < 0
        check(!r.ok, "11. Adversarial: False SAT witness (f(x*) < 0) rejected");
    }

    // Test 12: Adversarial — Boundary SAT witness where f(x*) == 0 rejected
    {
        NraPoly p;
        p.num_vars = 1;
        p.terms = {{4.0, {}}, {-1.0, {{0, 2}}}};
        NraBox box = {{0.0, 3.0}};
        auto r = verify_nra_sat_witness(p, box, {2.0}); // f(2) = 0 -> outward inf < 0
        check(!r.ok, "12. Adversarial: Boundary SAT witness (f(x*) == 0) rejected");
    }

    // Test 13: Positive — Valid k-induction certificate (Base + Step DRAT) accepted
    {
        KInductionCertificate cert;
        cert.k = 1;
        cert.base_cnf = make_unsat_cnf_tiny();
        cert.base_drat = make_valid_drat_tiny();
        cert.step_cnf = make_unsat_cnf_tiny();
        cert.step_drat = make_valid_drat_tiny();
        auto r = verify_kinduction_proof(cert);
        check(r.ok && r.base_ok && r.step_ok, "13. Valid k-induction Base+Step DRAT certificate accepted");
    }

    // Test 14: Adversarial — Missing inductive-step DRAT proof rejected
    {
        KInductionCertificate cert;
        cert.k = 1;
        cert.base_cnf = make_unsat_cnf_tiny();
        cert.base_drat = make_valid_drat_tiny();
        cert.step_cnf = make_unsat_cnf_tiny();
        // step_drat left empty!
        auto r = verify_kinduction_proof(cert);
        check(!r.ok && !r.step_ok, "14. Adversarial: Missing inductive-step DRAT proof rejected");
    }

    // Test 15: Adversarial — Corrupted base-case DRAT proof rejected
    {
        KInductionCertificate cert;
        cert.k = 1;
        cert.base_cnf = make_unsat_cnf_tiny();
        cert.base_drat = make_corrupt_drat_tiny();
        cert.step_cnf = make_unsat_cnf_tiny();
        cert.step_drat = make_valid_drat_tiny();
        auto r = verify_kinduction_proof(cert);
        check(!r.ok && !r.base_ok, "15. Adversarial: Corrupted base-case DRAT proof rejected");
    }

    // Test 16: Adversarial — Corrupted inductive-step DRAT proof rejected
    {
        KInductionCertificate cert;
        cert.k = 1;
        cert.base_cnf = make_unsat_cnf_tiny();
        cert.base_drat = make_valid_drat_tiny();
        cert.step_cnf = make_unsat_cnf_tiny();
        cert.step_drat = make_corrupt_drat_tiny();
        auto r = verify_kinduction_proof(cert);
        check(!r.ok && r.base_ok && !r.step_ok, "16. Adversarial: Corrupted inductive-step DRAT proof rejected");
    }

    // Test 17: Positive E2E — All 6 v13 NRA control obligations 100% certified
    {
        auto suite = build_nra_control_suite();
        bool all_ok = (suite.size() == 6);
        for (const auto& b : suite) {
            auto r = solve_and_certify_nra(b.name, b.domain, b.poly, b.box);
            if (!(r.certified && r.status == b.expected_status)) {
                std::cerr << "    NRA mismatch on " << b.name << ": status=" << nra_status_str(r.status)
                          << " cert=" << r.certified << " reason=" << r.reason << "\n";
                all_ok = false;
            }
        }
        check(all_ok, "17. E2E: All 6 v13 NRA control/physics obligations 100% certified");
    }

    // Test 18: Positive E2E — All 3 v14 k-induction infinite-horizon safety proofs 100% certified
    {
        auto r1 = prove_railway_kinduction_infinite(2);
        auto r2 = prove_traffic_arbiter_kinduction_infinite(2);
        auto r3 = prove_drone_geofence_kinduction_infinite();
        check(r1.certified && r1.base_unsat && r1.step_unsat,
              "18a. E2E: 4-Track Railway Interlocking k-induction (k=2) 100% DRAT-certified");
        check(r2.certified && r2.base_unsat && r2.step_unsat,
              "18b. E2E: 2-Phase Traffic Mutual-Exclusion Arbiter k-induction (k=2) 100% DRAT-certified");
        check(r3.certified && r3.base_unsat && r3.step_unsat,
              "18c. E2E: 16-Bit Autonomous Drone Geofence k-induction (k=1) 100% DRAT-certified");
    }

    std::cout << "Summary: " << g_pass << " passed, " << g_fail << " failed.\n";
    return (g_fail == 0) ? 0 : 1;
}
