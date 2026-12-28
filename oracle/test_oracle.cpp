#include "sat_oracle.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

using namespace northstar::oracle;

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
    // var(p, h) = p * 2 + h + 1, p in 0..2, h in 0..1
    // At least one hole per pigeon:
    cnf.clauses.push_back({1, 2});
    cnf.clauses.push_back({3, 4});
    cnf.clauses.push_back({5, 6});
    // At most one pigeon per hole:
    cnf.clauses.push_back({-1, -3});
    cnf.clauses.push_back({-1, -5});
    cnf.clauses.push_back({-3, -5});
    cnf.clauses.push_back({-2, -4});
    cnf.clauses.push_back({-2, -6});
    cnf.clauses.push_back({-4, -6});
    return cnf;
}

} // namespace

int main() {
    // 1. Valid SAT model verification
    {
        CNF cnf;
        cnf.num_vars = 3;
        cnf.clauses = {
            {1, 2},
            {-1, 3},
            {-2, -3},
            {1, -2, 3}
        };
        // x1=1, x2=0, x3=1 satisfies all 4 clauses.
        std::vector<int> good_model = {0, 1, 0, 1};
        expect(verify_sat_model(cnf, good_model), "Valid SAT model accepted");

        // Adversarial 1: flip x3 to 0 -> clause {-1, 3} is unsatisfied!
        std::vector<int> bad_model_1 = {0, 1, 0, 0};
        expect(!verify_sat_model(cnf, bad_model_1), "Adversarial SAT model (1 unsatisfied clause) REJECTED");

        // Adversarial 2: wrong size model
        std::vector<int> bad_model_2 = {0, 1, 0};
        expect(!verify_sat_model(cnf, bad_model_2), "Adversarial SAT model (truncated size) REJECTED");

        // Adversarial 3: non-binary value in model
        std::vector<int> bad_model_3 = {0, 1, 0, 2};
        expect(!verify_sat_model(cnf, bad_model_3), "Adversarial SAT model (invalid value 2) REJECTED");

        // Adversarial 4: forged UNSAT RUP proof on a SAT formula
        RupProof forged_on_sat;
        forged_on_sat.steps = {{-1}, {1}, {}};
        expect(!verify_rup_proof(cnf, forged_on_sat), "Adversarial forged RUP proof on SAT formula REJECTED");
    }

    // 2. Valid RUP UNSAT proof & adversarial forged/incomplete proofs on PHP-2
    {
        CNF php2 = make_php2();

        // Valid RUP proof for PHP-2:
        // Assume ~(-1) i.e. 1=T -> -3, -5 -> 4, 6 -> conflict on {-4, -6}! So {-1} is RUP!
        // With {-1} learned, 1=F -> unit prop gives 2=T -> -4, -6 -> 3, 5 -> conflict on {-3, -5}! So {} is RUP!
        RupProof valid_proof;
        valid_proof.steps = {
            {-1},
            {}
        };
        expect(verify_rup_proof(php2, valid_proof), "Valid RUP UNSAT proof for PHP-2 accepted");

        // Adversarial 5: Incomplete / truncated RUP proof (missing empty clause {})
        RupProof incomplete_proof;
        incomplete_proof.steps = {{-1}};
        expect(!verify_rup_proof(php2, incomplete_proof), "Adversarial incomplete RUP proof (no empty clause) REJECTED");

        // Adversarial 6: Empty proof (0 steps)
        RupProof empty_proof;
        expect(!verify_rup_proof(php2, empty_proof), "Adversarial empty RUP proof REJECTED");

        // Adversarial 7: Skipping straight to {} when PHP-2 is not UP-contradictory at root
        RupProof shortcut_proof;
        shortcut_proof.steps = {{}};
        expect(!verify_rup_proof(php2, shortcut_proof), "Adversarial shortcut RUP proof (just {}) REJECTED");

        // Adversarial 8: Forged non-RUP intermediate step on a larger UNSAT formula (PHP-2 + dummy SAT vars)
        CNF php2_ext = php2;
        php2_ext.num_vars = 8;
        php2_ext.clauses.push_back({7, 8});
        RupProof forged_step;
        forged_step.steps = {
            {7},   // NOT implied by unit propagation!
            {-1},
            {}
        };
        expect(!verify_rup_proof(php2_ext, forged_step), "Adversarial forged intermediate RUP step REJECTED");

        // Adversarial 9: Out-of-bounds literal in proof
        RupProof oob_proof;
        oob_proof.steps = {{99}, {}};
        expect(!verify_rup_proof(php2, oob_proof), "Adversarial out-of-bounds literal in RUP proof REJECTED");

        // Adversarial 10: Any SAT model claimed for UNSAT PHP-2 must be rejected
        std::vector<int> fake_sat_model = {0, 1, 0, 0, 1, 1, 0};
        expect(!verify_sat_model(php2, fake_sat_model), "Adversarial SAT model on UNSAT PHP-2 REJECTED");
    }

    if (g_failures > 0) {
        std::cerr << "\nOracle test FAILED with " << g_failures << " failure(s).\n";
        return EXIT_FAILURE;
    }
    std::cout << "\nAll oracle adversarial unit tests PASSED (0 false positives).\n";
    return EXIT_SUCCESS;
}
