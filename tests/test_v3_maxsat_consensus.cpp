#include "../oracle/maxsat_oracle.hpp"
#include "../solvers/v7_certified_maxsat.hpp"
#include "../solvers/v8_consensus_bmc.hpp"
#include "../solvers/v9_bithack_equiv.hpp"

#include <cstdlib>
#include <iostream>
#include <vector>

using namespace northstar::oracle;
using namespace northstar::maxsat;
using namespace northstar::consensus;
using namespace northstar::bithack;

namespace {

int g_passed = 0;
int g_failed = 0;

void check(bool cond, const char* name) {
    if (cond) {
        ++g_passed;
        std::cout << "[PASS] " << name << "\n";
    } else {
        ++g_failed;
        std::cerr << "[FAIL] " << name << "\n";
    }
}

} // namespace

int main() {
    std::cout << "=== NorthStar-Verify v3.0.0 Adversarial MaxSAT, Consensus & Bit-Hack Tests ===\n";

    // Test 1: Valid certified MaxSAT optimal accepted (Petersen Graph MVC = 6).
    auto pet_inst = make_mvc_petersen();
    auto pet_res = solve_certified_maxsat("MVC-Petersen", "MVC", pet_inst);
    check(pet_res.satisfiable && pet_res.certified && pet_res.opt_cost == 6 && pet_res.lb_drat_steps > 0,
          "T01: Valid certified MaxSAT optimal accepted (Petersen MVC == 6)");

    // Test 2: Suboptimal MaxSAT claim rejected (cost 7 model + bogus proof claiming <=6 is UNSAT).
    {
        MaxSatCertificate subopt;
        subopt.opt_cost = 7;
        subopt.model = pet_res.model;
        // Flip one excluded vertex to 1 so actual cost becomes 7 (still satisfies all hard edges).
        for (int v = 1; v <= pet_inst.num_vars; ++v) {
            if (subopt.model[static_cast<std::size_t>(v)] == 0) {
                subopt.model[static_cast<std::size_t>(v)] = 1;
                break;
            }
        }
        // Try to reuse the <=5 DRAT proof as if it proved <=6 UNSAT (must FAIL!).
        subopt.lower_bound_proof = pet_res.lower_bound_proof;
        MaxSatVerifyReport rep;
        bool ok = verify_maxsat_optimality(pet_inst, subopt, &rep);
        check(!ok && rep.hard_ok && rep.cost_match && !rep.lower_bound_ok,
              "T02: Suboptimal MaxSAT claim rejected (cost 7 cannot prove <=6 UNSAT)");
    }

    // Test 3: Cost mismatch rejected (model has cost 7, cert falsely claims opt_cost = 6).
    {
        MaxSatCertificate lied;
        lied.opt_cost = 6;
        lied.model = pet_res.model;
        for (int v = 1; v <= pet_inst.num_vars; ++v) {
            if (lied.model[static_cast<std::size_t>(v)] == 0) {
                lied.model[static_cast<std::size_t>(v)] = 1;
                break;
            }
        }
        lied.lower_bound_proof = pet_res.lower_bound_proof;
        MaxSatVerifyReport rep;
        bool ok = verify_maxsat_optimality(pet_inst, lied, &rep);
        check(!ok && rep.hard_ok && !rep.cost_match && rep.actual_cost == 7,
              "T03: Falsified opt_cost claim rejected (actual_cost != opt_cost)");
    }

    // Test 4: Invalid hard-clause model rejected (all zeros violates hard edge clauses).
    {
        MaxSatCertificate bad_hard;
        bad_hard.opt_cost = 0;
        bad_hard.model.assign(static_cast<std::size_t>(pet_inst.num_vars + 1), 0);
        MaxSatVerifyReport rep;
        bool ok = verify_maxsat_optimality(pet_inst, bad_hard, &rep);
        check(!ok && !rep.hard_ok,
              "T04: Invalid hard-clause model rejected");
    }

    // Test 5: Corrupted lower-bound DRAT proof rejected (bogus non-RUP step inserted).
    {
        MaxSatCertificate corrupt;
        corrupt.opt_cost = pet_res.opt_cost;
        corrupt.model = pet_res.model;
        corrupt.lower_bound_proof = pet_res.lower_bound_proof;
        // Prepend a non-RUP unit clause {1} that is not implied by the formula.
        corrupt.lower_bound_proof.steps.insert(
            corrupt.lower_bound_proof.steps.begin(),
            DratStep{DratAction::ADD, {1}});
        MaxSatVerifyReport rep;
        bool ok = verify_maxsat_optimality(pet_inst, corrupt, &rep);
        check(!ok && rep.hard_ok && rep.cost_match && !rep.lower_bound_ok,
              "T05: Corrupted lower-bound DRAT proof rejected");
    }

    // Test 6: Truncated lower-bound DRAT proof (missing empty clause {}) rejected.
    {
        MaxSatCertificate trunc;
        trunc.opt_cost = pet_res.opt_cost;
        trunc.model = pet_res.model;
        trunc.lower_bound_proof = pet_res.lower_bound_proof;
        if (!trunc.lower_bound_proof.steps.empty()) {
            trunc.lower_bound_proof.steps.pop_back();
        }
        MaxSatVerifyReport rep;
        bool ok = verify_maxsat_optimality(pet_inst, trunc, &rep);
        check(!ok && !rep.lower_bound_ok,
              "T06: Truncated lower-bound DRAT proof (missing empty clause) rejected");
    }

    // Test 7: Zero-cost optimal MaxSAT accepted (all hard + soft satisfied -> opt_cost == 0).
    {
        WeightedMaxSatInstance zero_inst;
        zero_inst.num_vars = 2;
        zero_inst.hard_clauses = {{1, 2}};
        zero_inst.soft_clauses = {{{1}, 5}, {{2}, 3}};
        auto zres = solve_certified_maxsat("ZeroCost-Trivial", "Unit", zero_inst);
        check(zres.satisfiable && zres.certified && zres.opt_cost == 0,
              "T07: Zero-cost optimal MaxSAT accepted without needing DRAT proof");
    }

    // Test 8: Weighted Cloud VM Placement certified optimal accepted.
    {
        auto vm_inst = make_cloud_vm_placement();
        auto vm_res = solve_certified_maxsat("Cloud-VM-Placement", "Scheduling", vm_inst);
        check(vm_res.satisfiable && vm_res.certified && vm_res.opt_cost > 0 && vm_res.lb_drat_steps > 0,
              "T08: Weighted Cloud VM Placement with Hard Affinity certified optimal");
    }

    // Test 9: Petersen Max-Cut certified optimal accepted (exact Min-Uncut == 3 => Max-Cut == 12).
    {
        auto mc_inst = make_maxcut_petersen();
        auto mc_res = solve_certified_maxsat("MaxCut-Petersen", "MaxCut", mc_inst);
        check(mc_res.satisfiable && mc_res.certified && mc_res.opt_cost == 3,
              "T09: Petersen Max-Cut certified optimal (Min-Uncut == 3, Max-Cut == 12)");
    }

    // Test 10: Invalid Raft trace rejected — forged leader without quorum votes.
    {
        RaftConfig cfg{3, 2, 2};
        RaftState s0 = initial_raft_state(cfg);
        RaftState s1 = s0;
        s1.role[0] = RaftRole::LEADER;
        s1.term[0] = 1;
        s1.role[1] = RaftRole::LEADER;
        s1.term[1] = 1;
        std::vector<RaftState> trace = {s0, s1};
        std::vector<RaftAction> acts = {{RaftEventType::NOOP_DROP, 0, 0, 0}};
        check(!verify_raft_counterexample(cfg, trace, acts),
              "T10: Invalid Raft trace rejected (forged leader transition)");
    }

    // Test 11: Invalid Raft trace rejected — double-voting in the same term.
    {
        RaftConfig cfg{3, 2, 2};
        RaftState s0 = initial_raft_state(cfg);
        RaftState s1, s2, s3, s4;
        bool ok1 = step_raft_fsm(cfg, s0, {RaftEventType::START_ELECTION, 0, 0, 0}, s1);
        bool ok2 = step_raft_fsm(cfg, s1, {RaftEventType::START_ELECTION, 1, 0, 0}, s2);
        bool ok3 = step_raft_fsm(cfg, s2, {RaftEventType::GRANT_VOTE, 0, 2, 1}, s3);
        // Voter 2 already voted for candidate 0 in term 1 -> voting for candidate 1 in term 1 must fail!
        bool ok4 = step_raft_fsm(cfg, s3, {RaftEventType::GRANT_VOTE, 1, 2, 1}, s4);
        check(ok1 && ok2 && ok3 && !ok4,
              "T11: Invalid Raft transition rejected (double-voting in same term)");
    }

    // Test 12: Invalid Raft trace rejected — delivering an ungranted VoteGrant message.
    {
        RaftConfig cfg{3, 2, 2};
        RaftState s0 = initial_raft_state(cfg);
        RaftState s1, s2;
        bool ok1 = step_raft_fsm(cfg, s0, {RaftEventType::START_ELECTION, 0, 0, 0}, s1);
        // Voter 1 never voted for candidate 0 -> DELIVER_VOTE(0, 1) must fail!
        bool ok2 = step_raft_fsm(cfg, s1, {RaftEventType::DELIVER_VOTE, 0, 1, 0}, s2);
        check(ok1 && !ok2,
              "T12: Invalid Raft transition rejected (forged VoteGrant delivery)");
    }

    // Test 13: Invalid Raft trace rejected — non-initial starting state.
    {
        RaftConfig cfg{3, 1, 2};
        RaftState bad_s0 = initial_raft_state(cfg);
        bad_s0.term[0] = 1;
        bad_s0.role[0] = RaftRole::LEADER;
        RaftState bad_s1 = bad_s0;
        bad_s1.term[1] = 1;
        bad_s1.role[1] = RaftRole::LEADER;
        check(!verify_raft_counterexample(cfg, {bad_s0, bad_s1}, {{RaftEventType::NOOP_DROP, 0, 0, 0}}),
              "T13: Invalid Raft trace rejected (non-initial starting state)");
    }

    // Test 14: Valid Raft Election Safety (N=3, quorum=2, k=1..5) UNSAT + DRAT-certified.
    {
        RaftConfig safe_cfg{3, 2, 2};
        bool all_safe = true;
        for (int k = 1; k <= 5; ++k) {
            auto r = check_raft_consensus_bmc(safe_cfg, k);
            if (r.status != SolveStatus::UNSAT || !r.certified) {
                all_safe = false;
                break;
            }
        }
        check(all_safe, "T14: Valid Raft Election Safety (N=3, Q=2, k=1..5) UNSAT + DRAT-certified");
    }

    // Test 15: Valid Raft split-brain synthesis (N=4, quorum=2, k=6) + independent simulator verification.
    {
        RaftConfig buggy4{4, 2, 2};
        auto r5 = check_raft_consensus_bmc(buggy4, 5);
        auto r6 = check_raft_consensus_bmc(buggy4, 6);
        check(r5.status == SolveStatus::UNSAT && r5.certified &&
                  r6.status == SolveStatus::SAT && r6.certified &&
                  r6.trace.size() == 7 && !is_raft_election_safe(r6.trace.back()),
              "T15: Valid Raft split-brain counterexample (N=4, Q=2, k=6) synthesized & sim-verified");
    }

    // Test 16: Certified Bit-Hack proofs (abs, min, max, buggy abs(INT_MIN)).
    {
        auto r_abs = prove_branchless_abs(16);
        auto r_min = prove_branchless_min_16bit();
        auto r_max = prove_branchless_max_16bit();
        auto r_bug = check_buggy_abs_int_min_16bit();
        bool bug_val_ok = (r_bug.counterexample.count("x") == 1 &&
                           r_bug.counterexample.at("x") == 0x8000ULL &&
                           northstar::smt::sign_extend(r_bug.counterexample.at("x"), 16) == -32768);
        check(r_abs.status == SolveStatus::UNSAT && r_abs.certified &&
                  r_min.status == SolveStatus::UNSAT && r_min.certified &&
                  r_max.status == SolveStatus::UNSAT && r_max.certified &&
                  r_bug.status == SolveStatus::SAT && r_bug.certified && bug_val_ok,
              "T16: Certified Bit-Hack proofs & exact abs(INT_MIN) = -32768 counterexample");
    }

    std::cout << "\nSummary: " << g_passed << "/" << (g_passed + g_failed) << " v3 tests passed.\n";
    return (g_failed == 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
