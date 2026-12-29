#include "../oracle/euf_lia_oracle.hpp"
#include "../solvers/v15_certified_euf.hpp"
#include "../solvers/v16_certified_lia_bnb.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::euf;
using namespace northstar::lia;

namespace {

int g_passed = 0;
int g_failed = 0;

void expect(bool cond, const std::string& label) {
    if (cond) {
        ++g_passed;
        std::cout << "  [PASS] " << label << "\n";
    } else {
        ++g_failed;
        std::cerr << "  [FAIL] " << label << "\n";
    }
}

EufInstance make_simple_euf_unsat() {
    // 0: a, 1: b, 2: f(a), 3: f(b), 4: g(b)
    // Equalities: a == b
    // Disequalities: f(a) != f(b)
    EufInstance inst;
    inst.terms = {
        {"a", {}},
        {"b", {}},
        {"f", {0}},
        {"f", {1}},
        {"g", {1}}
    };
    inst.equalities = {{0, 1}};
    inst.disequalities = {{2, 3}};
    return inst;
}

LraInstance make_diamond_lia_unsat() {
    LraInstance inst;
    inst.num_vars = 2;
    inst.A = {
        { 1.0,  1.0},
        {-1.0, -1.0},
        { 1.0, -1.0},
        {-1.0,  1.0}
    };
    inst.b = {1.5, -0.5, 0.5, 0.5};
    return inst;
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v6.0.0 Adversarial & E2E EUF + LIA Tests ===\n";

    // Test 1: Valid EUF UNSAT proof (AXIOM + CONG) accepted.
    {
        auto inst = make_simple_euf_unsat();
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::AXIOM, 0, 1, 0, {}},
            {EufProofRule::CONG,  2, 3, -1, {0}}
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(res.ok && res.steps_checked == 2, "T01: Valid EUF UNSAT proof (AXIOM + CONG) accepted");
    }

    // Test 2: Adversarial — Invalid CONG step with mismatched function symbols (f vs g) rejected.
    {
        auto inst = make_simple_euf_unsat();
        inst.disequalities = {{2, 4}}; // f(a) != g(b)
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::AXIOM, 0, 1, 0, {}},
            {EufProofRule::CONG,  2, 4, -1, {0}} // f(a) == g(b) is INVALID!
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T02: Adversarial CONG with mismatched function symbols (f vs g) rejected");
    }

    // Test 3: Adversarial — Invalid CONG step with wrong argument premise rejected.
    {
        auto inst = make_simple_euf_unsat();
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::REFL, 0, 0, -1, {}}, // proves a == a, NOT a == b
            {EufProofRule::CONG, 2, 3, -1, {0}} // claims f(a) == f(b) from a == a
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T03: Adversarial CONG with mismatched argument premise rejected");
    }

    // Test 4: Adversarial — Invalid TRANS step with broken chain rejected.
    {
        EufInstance inst;
        inst.terms = {{"a", {}}, {"b", {}}, {"c", {}}, {"d", {}}};
        inst.equalities = {{0, 1}, {2, 3}}; // a == b, c == d
        inst.disequalities = {{0, 3}};      // a != d
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::AXIOM, 0, 1, 0, {}},
            {EufProofRule::AXIOM, 2, 3, 1, {}},
            {EufProofRule::TRANS, 0, 3, -1, {0, 1}} // b != c, broken chain!
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T04: Adversarial TRANS with broken chain (b != c) rejected");
    }

    // Test 5: Adversarial — Invalid SYMM step rejected.
    {
        auto inst = make_simple_euf_unsat();
        inst.disequalities = {{1, 0}}; // b != a
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::AXIOM, 0, 1, 0, {}},
            {EufProofRule::SYMM,  0, 1, -1, {0}} // did not swap lhs/rhs!
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T05: Adversarial SYMM without swapped endpoints rejected");
    }

    // Test 6: Adversarial — Forward/self-referential premise index rejected.
    {
        auto inst = make_simple_euf_unsat();
        EufUnsatProof proof;
        proof.disequality_index = 0;
        proof.steps = {
            {EufProofRule::CONG,  2, 3, -1, {1}}, // forward reference to step 1!
            {EufProofRule::AXIOM, 0, 1, 0, {}}
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T06: Adversarial forward-referenced premise index rejected");
    }

    // Test 7: Adversarial — Final proof step does not match target disequality rejected.
    {
        auto inst = make_simple_euf_unsat();
        EufUnsatProof proof;
        proof.disequality_index = 0; // target is f(a) == f(b) (2 == 3)
        proof.steps = {
            {EufProofRule::AXIOM, 0, 1, 0, {}} // only proves a == b (0 == 1)
        };
        auto res = verify_euf_unsat_proof(inst, proof);
        expect(!res.ok, "T07: Adversarial proof ending on wrong equality rejected");
    }

    // Test 8: Valid EUF SAT partition accepted.
    {
        EufInstance inst;
        inst.terms = {{"a", {}}, {"b", {}}, {"f", {0}}, {"f", {1}}};
        inst.equalities = {{0, 1}};    // a == b
        inst.disequalities = {{0, 2}}; // a != f(a)
        std::vector<int> part = {10, 10, 20, 20};
        auto res = verify_euf_sat_model(inst, part);
        expect(res.ok && res.num_classes == 2, "T08: Valid EUF SAT partition accepted");
    }

    // Test 9: Adversarial — EUF SAT partition violating disequality rejected.
    {
        EufInstance inst;
        inst.terms = {{"a", {}}, {"b", {}}, {"f", {0}}, {"f", {1}}};
        inst.equalities = {{0, 1}};
        inst.disequalities = {{0, 2}}; // a != f(a)
        std::vector<int> part = {10, 10, 10, 10}; // violates a != f(a)!
        auto res = verify_euf_sat_model(inst, part);
        expect(!res.ok, "T09: Adversarial EUF SAT partition violating disequality rejected");
    }

    // Test 10: Adversarial — EUF SAT partition violating asserted equality rejected.
    {
        EufInstance inst;
        inst.terms = {{"a", {}}, {"b", {}}};
        inst.equalities = {{0, 1}};
        std::vector<int> part = {1, 2}; // violates a == b!
        auto res = verify_euf_sat_model(inst, part);
        expect(!res.ok, "T10: Adversarial EUF SAT partition violating equality rejected");
    }

    // Test 11: Adversarial — EUF SAT partition violating function congruence rejected.
    {
        EufInstance inst;
        inst.terms = {{"a", {}}, {"b", {}}, {"f", {0}}, {"f", {1}}};
        inst.equalities = {{0, 1}};
        inst.disequalities = {{2, 3}};
        std::vector<int> part = {10, 10, 20, 30}; // a==b but f(a)!=f(b)!
        auto res = verify_euf_sat_model(inst, part);
        expect(!res.ok, "T11: Adversarial EUF SAT partition violating function congruence rejected");
    }

    // Test 12: Valid LIA SAT integer witness accepted.
    {
        LraInstance inst;
        inst.num_vars = 2;
        inst.A = {{1.0, 1.0}, {-1.0, 0.0}, {0.0, -1.0}};
        inst.b = {4.0, -1.0, -1.0};
        auto res = verify_lia_sat_model(inst, {2.0, 2.0});
        expect(res.ok && res.max_integrality_err < 1e-12 && res.max_primal_violation < 1e-9,
               "T12: Valid LIA SAT integer witness accepted");
    }

    // Test 13: Adversarial — Non-integer LIA witness rejected.
    {
        auto inst = make_diamond_lia_unsat();
        auto res = verify_lia_sat_model(inst, {0.5, 0.5}); // LP-feasible, NOT integer!
        expect(!res.ok, "T13: Adversarial non-integer LIA witness (0.5, 0.5) rejected");
    }

    // Test 14: Adversarial — Integer witness violating A x <= b rejected.
    {
        auto inst = make_diamond_lia_unsat();
        auto res = verify_lia_sat_model(inst, {1.0, 0.0}); // integer, violates x - y <= 0.5!
        expect(!res.ok, "T14: Adversarial infeasible integer LIA witness rejected");
    }

    // Test 15: Adversarial — Gapped B&B split (x <= 2 vs x >= 4) rejected!
    {
        LraInstance inst;
        inst.num_vars = 1;
        // 2.5 <= x <= 3.5 -> integer x = 3 IS feasible!
        // A dishonest prover tries to skip x = 3 by branching x <= 2 vs x >= 4.
        inst.A = {{1.0}, {-1.0}};
        inst.b = {3.5, -2.5};

        LiaBnbProofTree forged;
        forged.root = 2;
        // Node 0 (left leaf: x <= 2): combine -x <= -2.5 (row 1) + x <= 2 (row 2) -> y = [0, 1, 1], y^T b = -0.5 < 0
        LiaBnbNode left_leaf;
        left_leaf.is_leaf = true;
        left_leaf.farkas_y = {0.0, 1.0, 1.0};
        // Node 1 (right leaf: -x <= -4): combine x <= 3.5 (row 0) + -x <= -4 (row 2) -> y = [1, 0, 1], y^T b = -0.5 < 0
        LiaBnbNode right_leaf;
        right_leaf.is_leaf = true;
        right_leaf.farkas_y = {1.0, 0.0, 1.0};
        // Node 2 (root): GAPPED split x <= 2 vs x >= 4!
        LiaBnbNode root;
        root.is_leaf = false;
        root.branch_var = 0;
        root.left_upper = 2;
        root.right_lower = 4; // GAP at x = 3!
        root.left_child = 0;
        root.right_child = 1;
        forged.nodes = {left_leaf, right_leaf, root};

        auto res = verify_lia_unsat_proof(inst, forged);
        expect(!res.ok, "T15: Adversarial gapped B&B split (x <= 2 vs x >= 4) rejected");
    }

    // Test 16: Adversarial — Forged leaf Farkas certificate rejected.
    {
        auto inst = make_diamond_lia_unsat();
        auto solved = solve_and_certify_lia("honest", "Test", inst);
        expect(solved.status == LiaStatus::UNSAT && solved.certified,
               "T16a: Honest LIA diamond proof generated & certified");
        LiaBnbProofTree tampered = solved.proof_tree;
        for (auto& nd : tampered.nodes) {
            if (nd.is_leaf) {
                // Zero out the Farkas vector on the first leaf!
                std::fill(nd.farkas_y.begin(), nd.farkas_y.end(), 0.0);
                break;
            }
        }
        auto res = verify_lia_unsat_proof(inst, tampered);
        expect(!res.ok, "T16b: Adversarial forged (zeroed) leaf Farkas certificate rejected");
    }

    // Test 17: Adversarial — Negative multiplier in leaf Farkas certificate rejected.
    {
        auto inst = make_diamond_lia_unsat();
        auto solved = solve_and_certify_lia("honest2", "Test", inst);
        LiaBnbProofTree tampered = solved.proof_tree;
        for (auto& nd : tampered.nodes) {
            if (nd.is_leaf && !nd.farkas_y.empty()) {
                nd.farkas_y[0] = -1.0;
                break;
            }
        }
        auto res = verify_lia_unsat_proof(inst, tampered);
        expect(!res.ok, "T17: Adversarial negative Farkas multiplier at leaf rejected");
    }

    // Test 18: Adversarial — Cycle in LIA B&B proof tree rejected.
    {
        auto inst = make_diamond_lia_unsat();
        LiaBnbProofTree cyclic;
        cyclic.root = 0;
        LiaBnbNode n0;
        n0.is_leaf = false;
        n0.branch_var = 0;
        n0.left_upper = 0;
        n0.right_lower = 1;
        n0.left_child = 0;  // self-cycle!
        n0.right_child = 0;
        cyclic.nodes = {n0};
        auto res = verify_lia_unsat_proof(inst, cyclic);
        expect(!res.ok, "T18: Adversarial cyclic LIA B&B proof tree rejected");
    }

    // Test 19: End-to-end v15_certified_euf.hpp suite (6/6 certified by frozen v6 oracle).
    {
        auto suite = build_euf_benchmark_suite();
        int ok_cnt = 0;
        for (const auto& b : suite) {
            auto r = solve_and_certify_euf(b.name, b.domain, b.inst);
            bool ok = r.certified && (r.status == b.expected_status);
            if (r.status == EufStatus::UNSAT) {
                ok = ok && (r.proof_steps > 0);
            } else if (r.status == EufStatus::SAT) {
                ok = ok && (r.num_classes > 0);
            }
            if (ok) ++ok_cnt;
        }
        expect(ok_cnt == 6 && suite.size() == 6,
               "T19: v15_certified_euf.hpp 6/6 benchmarks certified by frozen v6 oracle");
    }

    // Test 20: End-to-end v16_certified_lia_bnb.hpp suite (6/6 certified by frozen v6 oracle).
    {
        auto suite = build_lia_benchmark_suite();
        int ok_cnt = 0;
        for (const auto& b : suite) {
            auto r = solve_and_certify_lia(b.name, b.domain, b.inst);
            bool ok = r.certified && (r.status == b.expected_status) &&
                      (r.root_lp_feasible == b.expect_root_lp_feasible);
            if (r.status == LiaStatus::UNSAT) {
                ok = ok && (r.leaf_count >= 2) && (r.internal_count >= 1);
            } else if (r.status == LiaStatus::SAT) {
                ok = ok && (static_cast<int>(r.integer_x.size()) == b.inst.num_vars);
            }
            if (ok) ++ok_cnt;
        }
        expect(ok_cnt == 6 && suite.size() == 6,
               "T20: v16_certified_lia_bnb.hpp 6/6 benchmarks certified by frozen v6 oracle");
    }

    std::cout << "Summary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
