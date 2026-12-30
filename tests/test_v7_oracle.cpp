#include "../oracle/auflia_fp_oracle.hpp"
#include "../solvers/v17_qf_auflia.hpp"
#include "../solvers/v18_fp_interval_affine.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::auflia;
using namespace northstar::fp_range;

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

AufliaInstance make_simple_sat_auflia() {
    // 0: A0, 1: i, 2: j, 3: 42, 4: A1=store(A0, i, 42), 5: select(A1, i), 6: select(A1, j), 7: h(i), 8: h(j)
    AufliaInstance inst;
    inst.num_int_vars = 2;
    inst.terms = {
        {AufliaTermKind::ARRAY_VAR, "A0", -1, 0, {}},
        {AufliaTermKind::INT_VAR, "i", 0, 0, {}},
        {AufliaTermKind::INT_VAR, "j", 1, 0, {}},
        {AufliaTermKind::INT_CONST, "42", -1, 42, {}},
        {AufliaTermKind::STORE, "", -1, 0, {0, 1, 3}},
        {AufliaTermKind::SELECT, "", -1, 0, {4, 1}},
        {AufliaTermKind::SELECT, "", -1, 0, {4, 2}},
        {AufliaTermKind::UF_APP, "h", -1, 0, {1}},
        {AufliaTermKind::UF_APP, "h", -1, 0, {2}}
    };
    inst.lia_constraints = {
        {{1}, {-1}, 0}, // i >= 0
        {{2}, {-1}, 0}, // j >= 0
        {{1}, {1}, 5}   // i <= 5
    };
    return inst;
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v7.0.0 Adversarial & E2E QF_AUFLIA + FP64 Tests ===\n";

    // T01: Valid QF_AUFLIA SAT model accepted.
    {
        auto inst = make_simple_sat_auflia();
        AufliaSatModel m;
        m.term_int_val = {0, 2, 3, 42, 0, 42, 7, 100, 200};
        m.base_array_default[0] = 0;
        m.base_array_map[0][3] = 7;
        auto res = verify_auflia_sat_model(inst, m);
        expect(res.ok && res.selects_checked == 2 && res.uf_apps_checked == 2 && res.lia_rows_checked == 3,
               "T01: Valid QF_AUFLIA SAT model accepted");
    }

    // T02: Adversarial SAT model violating McCarthy ROW1 (select(store(A,i,42),i) == 99) rejected.
    {
        auto inst = make_simple_sat_auflia();
        AufliaSatModel m;
        m.term_int_val = {0, 2, 3, 42, 0, 99, 7, 100, 200}; // term 5 should be 42, forged as 99!
        m.base_array_default[0] = 0;
        m.base_array_map[0][3] = 7;
        auto res = verify_auflia_sat_model(inst, m);
        expect(!res.ok, "T02: Adversarial SAT model violating McCarthy ROW1 rejected");
    }

    // T03: Adversarial SAT model violating McCarthy ROW2 (select(store(A,2,42),3) != A[3]) rejected.
    {
        auto inst = make_simple_sat_auflia();
        AufliaSatModel m;
        m.term_int_val = {0, 2, 3, 42, 0, 42, 88, 100, 200}; // term 6 forged as 88, A0[3]=7!
        m.base_array_default[0] = 0;
        m.base_array_map[0][3] = 7;
        auto res = verify_auflia_sat_model(inst, m);
        expect(!res.ok, "T03: Adversarial SAT model violating McCarthy ROW2 rejected");
    }

    // T04: Adversarial SAT model violating UF congruence (i == j == 2, h(i)=100 != h(j)=200) rejected.
    {
        auto inst = make_simple_sat_auflia();
        AufliaSatModel m;
        m.term_int_val = {0, 2, 2, 42, 0, 42, 42, 100, 200}; // i==j==2, h(i)!=h(j)!
        m.base_array_default[0] = 0;
        auto res = verify_auflia_sat_model(inst, m);
        expect(!res.ok, "T04: Adversarial SAT model violating UF congruence rejected");
    }

    // T05: Adversarial SAT model violating LIA bound (i = 9 > 5) rejected.
    {
        auto inst = make_simple_sat_auflia();
        AufliaSatModel m;
        m.term_int_val = {0, 9, 3, 42, 0, 42, 7, 100, 200}; // i=9 violates i <= 5!
        m.base_array_default[0] = 0;
        m.base_array_map[0][3] = 7;
        auto res = verify_auflia_sat_model(inst, m);
        expect(!res.ok, "T05: Adversarial SAT model violating LIA inequality rejected");
    }

    // T06: Adversarial UNSAT proof — MCCARTHY_ROW2 without active disequality i != j rejected.
    {
        // 0: A0, 1: i, 2: j, 3: 5, 4: A1=store(A0, i, 5), 5: select(A0, j), 6: select(A1, j)
        AufliaInstance inst;
        inst.num_int_vars = 2;
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "A0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "i", 0, 0, {}},
            {AufliaTermKind::INT_VAR, "j", 1, 0, {}},
            {AufliaTermKind::INT_CONST, "5", -1, 5, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 1, 3}},
            {AufliaTermKind::SELECT, "", -1, 0, {0, 2}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 2}}
        };
        inst.disequalities = {{6, 5}};
        AufliaUnsatProof forged;
        forged.root = 0;
        AufliaProofNode leaf;
        leaf.kind = AufliaNodeKind::EUF_LEAF;
        leaf.eq_steps = {
            {AufliaEqRule::REFL, 4, 4, -1, -1, {}},
            {AufliaEqRule::REFL, 2, 2, -1, -1, {}},
            {AufliaEqRule::MCCARTHY_ROW2, 6, 5, -1, 4, {0, 1}} // INVALID: i != j is NOT active!
        };
        forged.nodes.push_back(std::move(leaf));
        auto res = verify_auflia_unsat_proof(inst, forged);
        expect(!res.ok, "T06: Adversarial MCCARTHY_ROW2 without active i != j rejected");
    }

    // T07: Adversarial UNSAT proof — MCCARTHY_ROW1 with forged value term rejected.
    {
        AufliaInstance inst;
        inst.num_int_vars = 1;
        inst.terms = {
            {AufliaTermKind::ARRAY_VAR, "A0", -1, 0, {}},
            {AufliaTermKind::INT_VAR, "i", 0, 0, {}},
            {AufliaTermKind::INT_CONST, "5", -1, 5, {}},
            {AufliaTermKind::INT_CONST, "9", -1, 9, {}},
            {AufliaTermKind::STORE, "", -1, 0, {0, 1, 2}},
            {AufliaTermKind::SELECT, "", -1, 0, {4, 1}}
        };
        inst.disequalities = {{5, 3}};
        AufliaUnsatProof forged;
        forged.root = 0;
        AufliaProofNode leaf;
        leaf.kind = AufliaNodeKind::EUF_LEAF;
        leaf.eq_steps = {
            {AufliaEqRule::REFL, 4, 4, -1, -1, {}},
            {AufliaEqRule::REFL, 1, 1, -1, -1, {}},
            {AufliaEqRule::MCCARTHY_ROW1, 5, 3, -1, 4, {0, 1}} // INVALID: stored val is term 2, not 3!
        };
        forged.nodes.push_back(std::move(leaf));
        auto res = verify_auflia_unsat_proof(inst, forged);
        expect(!res.ok, "T07: Adversarial MCCARTHY_ROW1 with forged value term rejected");
    }

    // T08: Adversarial UNSAT proof — cycle in trichotomy tree rejected.
    {
        auto inst = make_simple_sat_auflia();
        AufliaUnsatProof cyclic;
        cyclic.root = 0;
        AufliaProofNode nd;
        nd.kind = AufliaNodeKind::SPLIT_TRICHOTOMY;
        nd.split_t1 = 1;
        nd.split_t2 = 2;
        nd.lt_child = 0;
        nd.eq_child = 0;
        nd.gt_child = 0;
        cyclic.nodes.push_back(nd);
        auto res = verify_auflia_unsat_proof(inst, cyclic);
        expect(!res.ok, "T08: Adversarial cyclic AUFLIA proof tree rejected");
    }

    // T09: E2E v17 QF_AUFLIA benchmark suite (7 benchmarks: 5 UNSAT + 2 SAT).
    {
        auto suite = build_auflia_benchmark_suite();
        int ok_cnt = 0;
        for (const auto& b : suite) {
            auto r = solve_and_certify_auflia(b.name, b.domain, b.inst);
            bool ok = r.certified && (r.status == b.expected_status);
            if (ok) ++ok_cnt;
            else {
                std::cerr << "    [DEBUG] " << b.name << " status=" << auflia_status_str(r.status)
                          << " cert=" << r.certified << " reason=" << r.verify_reason << "\n";
            }
        }
        expect(ok_cnt == static_cast<int>(suite.size()) && suite.size() == 7,
               "T09: E2E v17 QF_AUFLIA suite (7/7 benchmarks certified by frozen v7 oracle)");
    }

    // T10..T15: v18 IEEE-754 Directed-Rounding Interval & Affine Oracle Adversarial Tests.
    auto fp_suite = build_fp_benchmark_suite();
    const auto& poly_bench = fp_suite[3]; // sin(x) - (x - x^3/6) on [-0.4, 0.4]

    // T10: Valid Interval and Affine certificates accepted.
    {
        auto r_iv = analyze_and_certify_fp(poly_bench.expr, poly_bench.root_box, FpBoundMode::INTERVAL, 0, 1);
        auto r_af = analyze_and_certify_fp(poly_bench.expr, poly_bench.root_box, FpBoundMode::AFFINE, 0, 1);
        expect(r_iv.certified && r_af.certified && r_af.width < r_iv.width,
               "T10: Valid FP64 Interval & Affine certificates accepted (Affine tighter than Interval)");

        // T11: Adversarial — tightened upper bound missing valid Halton/corner point rejected.
        auto forged_hi = r_af.cert;
        forged_hi.claimed_hi = r_af.max_sample_val - 1e-4;
        forged_hi.nodes[0].leaf_hi = forged_hi.claimed_hi;
        auto v_hi = verify_fp_range_certificate(poly_bench.expr, poly_bench.root_box, forged_hi);
        expect(!v_hi.ok, "T11: Adversarial FP64 under-approximated upper bound rejected");

        // T12: Adversarial — tightened lower bound missing valid Halton/corner point rejected.
        auto forged_lo = r_af.cert;
        forged_lo.claimed_lo = r_af.min_sample_val + 1e-4;
        forged_lo.nodes[0].leaf_lo = forged_lo.claimed_lo;
        auto v_lo = verify_fp_range_certificate(poly_bench.expr, poly_bench.root_box, forged_lo);
        expect(!v_lo.ok, "T12: Adversarial FP64 under-approximated lower bound rejected");

        // T13: Adversarial — micro-tightened bound inside directed-rounding margin rejected.
        auto forged_micro = r_af.cert;
        forged_micro.claimed_hi -= 1e-6;
        forged_micro.nodes[0].leaf_hi -= 1e-6;
        auto v_micro = verify_fp_range_certificate(poly_bench.expr, poly_bench.root_box, forged_micro);
        expect(!v_micro.ok, "T13: Adversarial FP64 micro-tightened directed-rounding bound rejected");
    }

    // T14: Adversarial — FP subpaving with gap (right_lo > left_hi) rejected.
    {
        auto r_bnb = analyze_and_certify_fp(poly_bench.expr, poly_bench.root_box, FpBoundMode::AFFINE, 2, 1);
        expect(r_bnb.certified && r_bnb.leaf_count == 4, "T14a: Valid 4-leaf FP subpaving accepted");
        auto gapped = r_bnb.cert;
        gapped.nodes[0].right_lo = gapped.nodes[0].left_hi + 0.01; // gap!
        auto v_gap = verify_fp_range_certificate(poly_bench.expr, poly_bench.root_box, gapped);
        expect(!v_gap.ok, "T14b: Adversarial FP subpaving with gap rejected");
    }

    // T15: Adversarial — FP subpaving with cycle rejected.
    {
        FpRangeCertificate cyc;
        cyc.mode = FpBoundMode::AFFINE;
        cyc.claimed_lo = -10.0;
        cyc.claimed_hi = 10.0;
        FpSubpavingNode nd;
        nd.is_leaf = false;
        nd.split_dim = 0;
        nd.left_hi = 0.0;
        nd.right_lo = 0.0;
        nd.left_child = 0;
        nd.right_child = 0;
        cyc.nodes.push_back(nd);
        auto v_cyc = verify_fp_range_certificate(poly_bench.expr, poly_bench.root_box, cyc);
        expect(!v_cyc.ok, "T15: Adversarial cyclic FP subpaving rejected");
    }

    // T16: E2E v18 FP64 suite (6 kernels: 100% certified, Affine >= 2x tighter on every kernel).
    {
        int ok_cnt = 0;
        for (const auto& kb : fp_suite) {
            auto rep = evaluate_fp_kernel(kb, 4);
            bool ok = rep.all_certified && (rep.affine_tightening_ratio >= 2.0) &&
                      (rep.bnb_tightening_ratio >= rep.affine_tightening_ratio * 0.99);
            if (ok) ++ok_cnt;
            else {
                std::cerr << "    [DEBUG] " << kb.name << " all_cert=" << rep.all_certified
                          << " ratio=" << rep.affine_tightening_ratio
                          << " bnb_ratio=" << rep.bnb_tightening_ratio << "\n";
            }
        }
        expect(ok_cnt == static_cast<int>(fp_suite.size()) && fp_suite.size() == 6,
               "T16: E2E v18 FP64 suite (6/6 kernels certified, Affine >= 2x tighter than Interval)");
    }

    std::cout << "Summary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
