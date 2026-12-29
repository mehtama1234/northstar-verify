#pragma once

#include "drat_checker.hpp"
#include "sat_oracle.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// Part A: Certified Weighted Partial MaxSAT Optimality Verifier
// ============================================================================

struct SoftClause {
    std::vector<int> lits; // DIMACS literals: +v or -v, 1 <= v <= num_vars
    uint64_t weight = 1;   // strictly positive weight (>= 1)
};

struct WeightedMaxSatInstance {
    int num_vars = 0;
    std::vector<std::vector<int>> hard_clauses;
    std::vector<SoftClause> soft_clauses;
};

struct MaxSatCertificate {
    uint64_t opt_cost = 0;
    std::vector<int> model;      // 1-indexed {0, 1}, size == num_vars + 1
    DratProof lower_bound_proof; // Proves Hard /\ (Cost <= opt_cost - 1) is UNSAT when opt_cost > 0
};

struct MaxSatVerifyReport {
    bool valid = false;
    bool instance_ok = false;
    bool hard_ok = false;
    bool cost_match = false;
    bool lower_bound_ok = false;
    uint64_t actual_cost = 0;
    DratCheckStats drat_stats;
};

inline bool validate_maxsat_instance(const WeightedMaxSatInstance& inst) {
    if (inst.num_vars < 0) {
        return false;
    }
    for (const auto& cl : inst.hard_clauses) {
        for (int lit : cl) {
            int v = std::abs(lit);
            if (lit == 0 || v < 1 || v > inst.num_vars) {
                return false;
            }
        }
    }
    uint64_t total_w = 0;
    for (const auto& sc : inst.soft_clauses) {
        if (sc.weight == 0) {
            return false;
        }
        if (sc.weight > std::numeric_limits<uint64_t>::max() - total_w) {
            return false; // weight sum overflow
        }
        total_w += sc.weight;
        for (int lit : sc.lits) {
            int v = std::abs(lit);
            if (lit == 0 || v < 1 || v > inst.num_vars) {
                return false;
            }
        }
    }
    return true;
}

inline bool eval_clause_under_model(const std::vector<int>& clause,
                                    const std::vector<int>& model) {
    for (int lit : clause) {
        int var = std::abs(lit);
        int val = model[static_cast<std::size_t>(var)];
        if ((lit > 0 && val == 1) || (lit < 0 && val == 0)) {
            return true;
        }
    }
    return false;
}

// Evaluates exact sum of falsified soft-clause weights for a valid model.
inline uint64_t evaluate_maxsat_cost(const WeightedMaxSatInstance& inst,
                                     const std::vector<int>& model) {
    uint64_t cost = 0;
    for (const auto& sc : inst.soft_clauses) {
        if (!eval_clause_under_model(sc.lits, model)) {
            cost += sc.weight;
        }
    }
    return cost;
}

namespace detail_maxsat {

// Balanced Totalizer Tree encoding for: sum(unary_vectors) <= bound.
// Sound and equisatisfiable in both directions:
//   - Any assignment with sum <= bound extends to a satisfying assignment.
//   - Any satisfying assignment forces sum <= bound.
inline std::vector<int> merge_totalizer(CNF& cnf,
                                        const std::vector<int>& a,
                                        const std::vector<int>& b,
                                        uint64_t bound,
                                        bool is_root) {
    const std::size_t na = a.size();
    const std::size_t nb = b.size();
    const std::size_t max_out = static_cast<std::size_t>(
        std::min<uint64_t>(static_cast<uint64_t>(na + nb), bound));

    std::vector<int> out;
    if (!is_root) {
        out.resize(max_out);
        for (std::size_t k = 0; k < max_out; ++k) {
            ++cnf.num_vars;
            out[k] = cnf.num_vars;
        }
    }

    for (std::size_t ia = 0; ia <= na; ++ia) {
        for (std::size_t ib = 0; ib <= nb; ++ib) {
            const std::size_t s = ia + ib;
            if (s == 0) {
                continue;
            }
            if (static_cast<uint64_t>(s) == bound + 1) {
                // Blocking clause: cannot reach bound + 1.
                std::vector<int> cl;
                if (ia > 0) cl.push_back(-a[ia - 1]);
                if (ib > 0) cl.push_back(-b[ib - 1]);
                cnf.clauses.push_back(std::move(cl));
            } else if (!is_root && static_cast<uint64_t>(s) <= bound) {
                // Counting clause: (a >= ia) /\ (b >= ib) => (out >= ia + ib).
                std::vector<int> cl;
                if (ia > 0) cl.push_back(-a[ia - 1]);
                if (ib > 0) cl.push_back(-b[ib - 1]);
                cl.push_back(out[s - 1]);
                cnf.clauses.push_back(std::move(cl));
            }
        }
    }
    return out;
}

inline std::vector<int> build_totalizer_rec(CNF& cnf,
                                            const std::vector<std::vector<int>>& leaves,
                                            std::size_t lo,
                                            std::size_t hi,
                                            uint64_t bound,
                                            bool is_root) {
    if (hi - lo == 1) {
        return leaves[lo];
    }
    const std::size_t mid = lo + (hi - lo) / 2;
    auto left = build_totalizer_rec(cnf, leaves, lo, mid, bound, false);
    auto right = build_totalizer_rec(cnf, leaves, mid, hi, bound, false);
    return merge_totalizer(cnf, left, right, bound, is_root);
}

} // namespace detail_maxsat

// Canonical oracle CNF encoding of: Hard /\ (Cost(soft) <= max_allowed_cost).
// Deterministic given (inst, max_allowed_cost); used by both solvers and the independent oracle.
inline CNF build_cost_bound_cnf(const WeightedMaxSatInstance& inst,
                                uint64_t max_allowed_cost) {
    CNF cnf;
    cnf.num_vars = inst.num_vars;
    cnf.clauses = inst.hard_clauses;

    std::vector<std::vector<int>> leaves;
    leaves.reserve(inst.soft_clauses.size());

    for (const auto& sc : inst.soft_clauses) {
        if (sc.weight > max_allowed_cost) {
            // Falsifying this soft clause alone would exceed max_allowed_cost -> hard!
            cnf.clauses.push_back(sc.lits);
        } else {
            ++cnf.num_vars;
            int relax_var = cnf.num_vars;
            std::vector<int> relaxed = sc.lits;
            relaxed.push_back(relax_var);
            cnf.clauses.push_back(std::move(relaxed));

            // Unary leaf of length sc.weight (each slot is relax_var).
            leaves.emplace_back(static_cast<std::size_t>(sc.weight), relax_var);
        }
    }

    if (leaves.size() >= 2) {
        (void)detail_maxsat::build_totalizer_rec(
            cnf, leaves, 0, leaves.size(), max_allowed_cost, true);
    }
    // Note: if leaves.size() <= 1, every remaining leaf has weight <= max_allowed_cost,
    // so sum <= max_allowed_cost is automatically satisfied.
    return cnf;
}

// Independently verifies BOTH:
//   1. Upper-bound witness: model satisfies 100% of hard clauses AND exact falsified soft weight == opt_cost.
//   2. Lower-bound optimality certificate: independent DRAT proof (checked by frozen drat_checker.hpp)
//      proves Hard /\ (Cost <= opt_cost - 1) is UNSAT (when opt_cost > 0).
inline bool verify_maxsat_optimality(const WeightedMaxSatInstance& inst,
                                     const MaxSatCertificate& cert,
                                     MaxSatVerifyReport* report = nullptr) {
    MaxSatVerifyReport rep;
    rep.instance_ok = validate_maxsat_instance(inst);
    if (!rep.instance_ok) {
        if (report) *report = rep;
        return false;
    }

    // 1. Verify hard clauses against frozen v1 SAT oracle.
    CNF hard_cnf;
    hard_cnf.num_vars = inst.num_vars;
    hard_cnf.clauses = inst.hard_clauses;
    rep.hard_ok = verify_sat_model(hard_cnf, cert.model);
    if (!rep.hard_ok) {
        if (report) *report = rep;
        return false;
    }

    // 2. Verify exact falsified soft-clause weight == opt_cost.
    rep.actual_cost = evaluate_maxsat_cost(inst, cert.model);
    rep.cost_match = (rep.actual_cost == cert.opt_cost);
    if (!rep.cost_match) {
        if (report) *report = rep;
        return false;
    }

    // 3. Verify lower-bound optimality certificate via frozen v2 DRAT oracle.
    if (cert.opt_cost == 0) {
        rep.lower_bound_ok = true;
    } else {
        CNF bound_cnf = build_cost_bound_cnf(inst, cert.opt_cost - 1);
        rep.lower_bound_ok = verify_drat_proof(bound_cnf, cert.lower_bound_proof, &rep.drat_stats);
    }

    rep.valid = rep.instance_ok && rep.hard_ok && rep.cost_match && rep.lower_bound_ok;
    if (report) *report = rep;
    return rep.valid;
}

// ============================================================================
// Part B: Independent Distributed Consensus (Raft Leader Election) Verifier
// ============================================================================

static constexpr int kRaftMaxNodes = 8;
static constexpr int kRaftMaxTerms = 4; // terms 0..3

enum class RaftRole : uint8_t {
    FOLLOWER = 0,
    CANDIDATE = 1,
    LEADER = 2
};

enum class RaftEventType : uint8_t {
    NOOP_DROP = 0,       // Network partition / asymmetric message drop (state unchanged)
    START_ELECTION = 1,  // actor increments term (<= max_term), becomes CANDIDATE, self-votes
    GRANT_VOTE = 2,      // target receives RequestVote(actor, term) and grants vote if eligible
    DELIVER_VOTE = 3     // actor receives VoteGrant(target, actor, actor.term); becomes LEADER if >= quorum
};

struct RaftConfig {
    int num_nodes = 3;   // 1..kRaftMaxNodes
    int quorum_size = 2; // Majority quorum = num_nodes / 2 + 1
    int max_term = 2;    // 1..kRaftMaxTerms-1
};

struct RaftAction {
    RaftEventType type = RaftEventType::NOOP_DROP;
    int actor = 0;  // candidate / sender node id
    int target = 0; // voter / receiver node id (for GRANT_VOTE / DELIVER_VOTE)
    int term = 0;   // term carried in RequestVote (for GRANT_VOTE)
};

struct RaftState {
    int num_nodes = 3;
    int max_term = 2;
    std::array<RaftRole, kRaftMaxNodes> role{};
    std::array<uint8_t, kRaftMaxNodes> term{};
    // Monotone network & ballot history for terms 1..max_term:
    //   req_sent[c][t]          : candidate c initiated an election in term t
    //   voted_in_term[v][c][t]  : voter v cast its unique vote for c in term t
    //   vote_delivered[v][c][t] : candidate c received VoteGrant from v in term t
    std::array<std::array<uint8_t, kRaftMaxTerms>, kRaftMaxNodes> req_sent{};
    std::array<std::array<std::array<uint8_t, kRaftMaxTerms>, kRaftMaxNodes>, kRaftMaxNodes> voted_in_term{};
    std::array<std::array<std::array<uint8_t, kRaftMaxTerms>, kRaftMaxNodes>, kRaftMaxNodes> vote_delivered{};

    bool operator==(const RaftState& o) const {
        return num_nodes == o.num_nodes &&
               max_term == o.max_term &&
               role == o.role &&
               term == o.term &&
               req_sent == o.req_sent &&
               voted_in_term == o.voted_in_term &&
               vote_delivered == o.vote_delivered;
    }
};

inline bool validate_raft_config(const RaftConfig& cfg) {
    if (cfg.num_nodes < 1 || cfg.num_nodes > kRaftMaxNodes) return false;
    if (cfg.quorum_size < 1 || cfg.quorum_size > cfg.num_nodes) return false;
    if (cfg.max_term < 1 || cfg.max_term >= kRaftMaxTerms) return false;
    return true;
}

inline RaftState initial_raft_state(const RaftConfig& cfg) {
    RaftState s;
    s.num_nodes = cfg.num_nodes;
    s.max_term = cfg.max_term;
    for (int i = 0; i < kRaftMaxNodes; ++i) {
        s.role[static_cast<std::size_t>(i)] = RaftRole::FOLLOWER;
        s.term[static_cast<std::size_t>(i)] = 0;
    }
    return s;
}

// Election Safety invariant: at most one LEADER per term across all nodes.
inline bool is_raft_election_safe(const RaftState& s) {
    for (int i = 0; i < s.num_nodes; ++i) {
        if (s.role[static_cast<std::size_t>(i)] != RaftRole::LEADER) continue;
        for (int j = i + 1; j < s.num_nodes; ++j) {
            if (s.role[static_cast<std::size_t>(j)] == RaftRole::LEADER &&
                s.term[static_cast<std::size_t>(i)] == s.term[static_cast<std::size_t>(j)]) {
                return false;
            }
        }
    }
    return true;
}

// Independent Raft Leader Election transition function.
// Returns false if `act` is illegal in state `cur`; otherwise populates `next` and returns true.
inline bool step_raft_fsm(const RaftConfig& cfg,
                          const RaftState& cur,
                          const RaftAction& act,
                          RaftState& next) {
    if (!validate_raft_config(cfg)) {
        return false;
    }
    if (cur.num_nodes != cfg.num_nodes || cur.max_term != cfg.max_term) {
        return false;
    }
    next = cur;

    switch (act.type) {
        case RaftEventType::NOOP_DROP:
            return true;

        case RaftEventType::START_ELECTION: {
            if (act.actor < 0 || act.actor >= cfg.num_nodes) return false;
            const std::size_t c = static_cast<std::size_t>(act.actor);
            const int new_t = static_cast<int>(cur.term[c]) + 1;
            if (new_t > cfg.max_term) return false;

            // Node c cannot have already voted in new_t (since cur.term[c] < new_t).
            for (int k = 0; k < cfg.num_nodes; ++k) {
                if (cur.voted_in_term[c][static_cast<std::size_t>(k)][static_cast<std::size_t>(new_t)] != 0) {
                    return false;
                }
            }

            next.term[c] = static_cast<uint8_t>(new_t);
            next.req_sent[c][static_cast<std::size_t>(new_t)] = 1;
            next.voted_in_term[c][c][static_cast<std::size_t>(new_t)] = 1;
            next.vote_delivered[c][c][static_cast<std::size_t>(new_t)] = 1;
            next.role[c] = (cfg.quorum_size <= 1) ? RaftRole::LEADER : RaftRole::CANDIDATE;
            return true;
        }

        case RaftEventType::GRANT_VOTE: {
            if (act.actor < 0 || act.actor >= cfg.num_nodes) return false;
            if (act.target < 0 || act.target >= cfg.num_nodes) return false;
            if (act.term < 1 || act.term > cfg.max_term) return false;

            const std::size_t c = static_cast<std::size_t>(act.actor);
            const std::size_t v = static_cast<std::size_t>(act.target);
            const std::size_t t = static_cast<std::size_t>(act.term);

            // Candidate c must have sent a RequestVote for term t.
            if (cur.req_sent[c][t] == 0) return false;
            // Voter v must not have advanced past term t.
            if (static_cast<int>(cur.term[v]) > act.term) return false;
            // Voter v cannot have voted for a different candidate in term t.
            for (int other = 0; other < cfg.num_nodes; ++other) {
                if (other != act.actor && cur.voted_in_term[v][static_cast<std::size_t>(other)][t] != 0) {
                    return false;
                }
            }

            // If v's term was lower, v steps up to term t and becomes FOLLOWER.
            if (static_cast<int>(cur.term[v]) < act.term) {
                next.term[v] = static_cast<uint8_t>(act.term);
                next.role[v] = RaftRole::FOLLOWER;
            }
            next.voted_in_term[v][c][t] = 1;
            return true;
        }

        case RaftEventType::DELIVER_VOTE: {
            if (act.actor < 0 || act.actor >= cfg.num_nodes) return false;
            if (act.target < 0 || act.target >= cfg.num_nodes) return false;

            const std::size_t c = static_cast<std::size_t>(act.actor);
            const std::size_t v = static_cast<std::size_t>(act.target);
            const int cur_t = static_cast<int>(cur.term[c]);
            if (cur_t < 1 || cur_t > cfg.max_term) return false;
            if (cur.role[c] != RaftRole::CANDIDATE) return false;

            const std::size_t t = static_cast<std::size_t>(cur_t);
            // VoteGrant(v -> c, cur_t) must actually exist in the network!
            if (cur.voted_in_term[v][c][t] == 0) return false;

            next.vote_delivered[v][c][t] = 1;

            int count = 0;
            for (int k = 0; k < cfg.num_nodes; ++k) {
                if (next.vote_delivered[static_cast<std::size_t>(k)][c][t] != 0) {
                    ++count;
                }
            }
            if (count >= cfg.quorum_size) {
                next.role[c] = RaftRole::LEADER;
            }
            return true;
        }
    }
    return false;
}

// Independently verifies that a synthesized split-brain counterexample trace is a 100%
// legal transition sequence from the initial Raft state violating Election Safety at the final step.
inline bool verify_raft_counterexample(const RaftConfig& cfg,
                                       const std::vector<RaftState>& trace,
                                       const std::vector<RaftAction>& actions) {
    if (!validate_raft_config(cfg)) {
        return false;
    }
    if (trace.empty() || trace.size() != actions.size() + 1) {
        return false;
    }
    if (!(trace[0] == initial_raft_state(cfg))) {
        return false;
    }
    for (std::size_t step = 0; step < actions.size(); ++step) {
        if (!is_raft_election_safe(trace[step])) {
            return false; // Must be shortest counterexample (safe prior to final state)
        }
        RaftState expected;
        if (!step_raft_fsm(cfg, trace[step], actions[step], expected)) {
            return false;
        }
        if (!(expected == trace[step + 1])) {
            return false;
        }
    }
    return !is_raft_election_safe(trace.back());
}

} // namespace northstar::oracle
