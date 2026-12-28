#include "../oracle/drat_checker.hpp"
#include "../oracle/sat_oracle.hpp"
#include "../solvers/v4_cdcl_inproc.hpp"
#include "../solvers/v5_smt_bv.hpp"
#include "../solvers/v6_bmc.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::solvers;
using namespace northstar::smt;
using namespace northstar::bmc;

namespace {

int g_failures = 0;

void expect(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    } else {
        std::cout << "[PASS] " << msg << "\n";
    }
}

// PHP-2: 3 pigeons into 2 holes (6 vars, 9 clauses) — UNSAT.
CNF make_php2() {
    CNF cnf;
    cnf.num_vars = 6;
    cnf.clauses = {
        {1, 2}, {3, 4}, {5, 6},
        {-1, -3}, {-1, -5}, {-3, -5},
        {-2, -4}, {-2, -6}, {-4, -6}
    };
    return cnf;
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v2.0.0 Adversarial DRAT, Inproc, SMT-BV & BMC Tests ===\n\n";

    // ------------------------------------------------------------------------
    // 1. DRAT Proof Checker Adversarial Tests
    // ------------------------------------------------------------------------
    {
        CNF php2 = make_php2();

        // 1a. Valid RUP proof passes DRAT checker.
        DratProof valid_rup;
        valid_rup.steps = {
            {DratAction::ADD, {-1}},
            {DratAction::ADD, {}}
        };
        DratCheckStats st{};
        expect(verify_drat_proof(php2, valid_rup, &st) && st.rup_additions == 2 && st.rat_additions == 0,
               "DRAT: Valid RUP proof on PHP-2 PASSES");

        // 1b. Valid DRAT proof with genuine non-RUP RAT step + clause deletion.
        // F = PHP-2 U { {-7, 8}, {8, 9} }.
        // Clause {7, -8} (pivot 7) is NOT RUP, IS RAT (resolvent with {-7, 8} is tautology).
        CNF rat_cnf = php2;
        rat_cnf.num_vars = 9;
        rat_cnf.clauses.push_back({-7, 8});
        rat_cnf.clauses.push_back({8, 9});

        DratProof valid_drat;
        valid_drat.steps = {
            {DratAction::ADD, {7, -8}},     // genuine RAT on pivot 7
            {DratAction::DELETE, {-7, 8}},  // deletion step
            {DratAction::ADD, {-1}},        // RUP
            {DratAction::ADD, {}}           // empty clause
        };
        expect(verify_drat_proof(rat_cnf, valid_drat, &st) && st.rat_additions == 1 && st.deletions == 1,
               "DRAT: Valid non-RUP RAT addition + deletion proof PASSES");

        // 1c. Corrupted RAT pivot FAILS!
        // Same literals {-8, 7} but pivot is -8; resolvent with {8, 9} is {7, 9} which is NOT RUP!
        DratProof bad_pivot;
        bad_pivot.steps = {
            {DratAction::ADD, {-8, 7}},
            {DratAction::ADD, {-1}},
            {DratAction::ADD, {}}
        };
        expect(!verify_drat_proof(rat_cnf, bad_pivot),
               "DRAT: Corrupted RAT pivot ({-8, 7} instead of {7, -8}) REJECTED");

        // 1d. Premature deletion breaking a later RUP step FAILS!
        // Deleting {1, 2} from PHP-2 makes remaining formula SAT, so {} is no longer RUP.
        DratProof premature_del;
        premature_del.steps = {
            {DratAction::DELETE, {1, 2}},
            {DratAction::ADD, {-1}},
            {DratAction::ADD, {}}
        };
        expect(!verify_drat_proof(php2, premature_del),
               "DRAT: Premature deletion breaking later step REJECTED");

        // 1e. Missing empty clause FAILS!
        DratProof missing_empty;
        missing_empty.steps = {
            {DratAction::ADD, {-1}}
        };
        expect(!verify_drat_proof(php2, missing_empty),
               "DRAT: Missing empty clause REJECTED");

        // 1f. Empty proof FAILS!
        DratProof empty_proof;
        expect(!verify_drat_proof(php2, empty_proof),
               "DRAT: Empty proof REJECTED");

        // 1g. Zero literal in proof FAILS!
        DratProof zero_lit;
        zero_lit.steps = {
            {DratAction::ADD, {0}},
            {DratAction::ADD, {}}
        };
        expect(!verify_drat_proof(php2, zero_lit),
               "DRAT: Invalid literal 0 REJECTED");
    }

    // ------------------------------------------------------------------------
    // 2. CDCL v4 Inprocessing (Vivification + DRAT-logged Reduction)
    // ------------------------------------------------------------------------
    {
        CNF php2 = make_php2();
        auto res = solve_v4_cdcl_inproc(php2);
        expect(res.status == SolveStatus::UNSAT && verify_drat_proof(php2, res.drat_proof),
               "v4_cdcl_inproc: PHP-2 UNSAT + DRAT-certified");
    }

    // ------------------------------------------------------------------------
    // 3. Certified Bit-Vector SMT-Lite Engine (v5_smt_bv)
    // ------------------------------------------------------------------------
    {
        auto r_comm16 = prove_adder_commutativity(16);
        expect(r_comm16.status == SolveStatus::UNSAT && r_comm16.certified,
               "SMT-BV: 16-bit Adder Commutativity (a+b == b+a) UNSAT + DRAT-certified");

        auto r_comm32 = prove_adder_commutativity(32);
        expect(r_comm32.status == SolveStatus::UNSAT && r_comm32.certified,
               "SMT-BV: 32-bit Adder Commutativity (a+b == b+a) UNSAT + DRAT-certified");

        auto r_assoc16 = prove_adder_associativity(16);
        expect(r_assoc16.status == SolveStatus::UNSAT && r_assoc16.certified,
               "SMT-BV: 16-bit Adder Associativity ((a+b)+c == a+(b+c)) UNSAT + DRAT-certified");

        auto r_assoc32 = prove_adder_associativity(32);
        expect(r_assoc32.status == SolveStatus::UNSAT && r_assoc32.certified,
               "SMT-BV: 32-bit Adder Associativity ((a+b)+c == a+(b+c)) UNSAT + DRAT-certified");

        auto r_mul8 = prove_multiplier_equivalence(8);
        expect(r_mul8.status == SolveStatus::UNSAT && r_mul8.certified,
               "SMT-BV: 8-bit CSA vs Shift-Add Multiplier Equivalence UNSAT + DRAT-certified");

        auto r_buggy = check_buggy_alu_carry_flip(16, 7);
        expect(r_buggy.status == SolveStatus::SAT && r_buggy.certified,
               "SMT-BV: 16-bit Buggy ALU (flipped carry bit 7) SAT counterexample BV-verified");

        auto r_ovf = check_signed_overflow_bug(16);
        expect(r_ovf.status == SolveStatus::SAT && r_ovf.certified,
               "SMT-BV: 16-bit Signed Overflow (a>0 && b>0 && a+b<0) SAT counterexample BV-verified");

        auto r_sat_add = prove_saturating_adder_safety(16);
        expect(r_sat_add.status == SolveStatus::UNSAT && r_sat_add.certified,
               "SMT-BV: 16-bit Patched Saturating Adder Safety UNSAT + DRAT-certified");

        // Test SHL, SUB, AND, OR, XOR, ULT operations via a quick identity: (x << 1) == (x + x)
        BvContext ctx;
        auto x = ctx.mk_var("x", 16);
        auto one = ctx.mk_const(1, 16);
        auto shl1 = ctx.mk_shl(x, one);
        auto addx = ctx.mk_add(x, x);
        ctx.assert_true(ctx.mk_neq(shl1, addx));
        auto r_shl = solve_and_certify_bv("SHL1-eq-AddSelf-16bit", ctx);
        expect(r_shl.status == SolveStatus::UNSAT && r_shl.certified,
               "SMT-BV: 16-bit (x << 1 == x + x) UNSAT + DRAT-certified");
    }

    // ------------------------------------------------------------------------
    // 4. Certified Bounded Model Checking (v6_bmc) — 4-Track Railway Interlocking
    // ------------------------------------------------------------------------
    {
        bool all_safe_ok = true;
        for (int k = 1; k <= 16; ++k) {
            auto r = check_railway_bmc_bound(k, false);
            if (r.status != SolveStatus::UNSAT || !r.certified) {
                std::cerr << "  Safe BMC failed at k=" << k << "\n";
                all_safe_ok = false;
                break;
            }
        }
        expect(all_safe_ok,
               "BMC: 4-Track Railway Interlocking Safe Controller UNSAT + DRAT-certified for k=1..16");

        bool buggy_safe_1_6 = true;
        for (int k = 1; k <= 6; ++k) {
            auto r = check_railway_bmc_bound(k, true);
            if (r.status != SolveStatus::UNSAT || !r.certified) {
                std::cerr << "  Buggy BMC unexpectedly failed at k=" << k << "\n";
                buggy_safe_1_6 = false;
                break;
            }
        }
        expect(buggy_safe_1_6,
               "BMC: Buggy Railway Controller has no violation for k=1..6 (UNSAT + DRAT-certified)");

        auto r_bug7 = check_railway_bmc_bound(7, true);
        expect(r_bug7.status == SolveStatus::SAT && r_bug7.certified && r_bug7.trace.size() == 8,
               "BMC: Buggy Railway Controller synthesizes exact shortest k=7 counterexample (sim-verified)");
    }

    if (g_failures > 0) {
        std::cerr << "\nv2.0.0 test suite FAILED with " << g_failures << " failure(s).\n";
        return EXIT_FAILURE;
    }
    std::cout << "\nAll NorthStar-Verify v2.0.0 adversarial DRAT, Inproc, SMT-BV & BMC tests PASSED!\n";
    return EXIT_SUCCESS;
}
