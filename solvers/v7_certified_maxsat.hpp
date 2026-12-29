#pragma once

#include "../oracle/maxsat_oracle.hpp"
#include "v4_cdcl_inproc.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace northstar::maxsat {

struct MaxSatSolveResult {
    std::string name;
    std::string family;
    int num_vars = 0;
    std::size_t num_hard = 0;
    std::size_t num_soft = 0;
    uint64_t total_soft_weight = 0;
    bool satisfiable = false;
    uint64_t opt_cost = 0;
    std::vector<int> model;
    oracle::DratProof lower_bound_proof;
    uint64_t sat_calls = 0;
    uint64_t total_conflicts = 0;
    uint64_t lb_drat_steps = 0;
    uint64_t lb_drat_deletions = 0;
    int lb_cnf_vars = 0;
    std::size_t lb_cnf_clauses = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    bool certified = false;
};

// Certified Weighted Partial MaxSAT Solver using Iterative Totalizer Tightening + CDCL v4 Inprocessing.
// Guarantees 100% zero-false-positive global optimality:
//   - Upper bound: model satisfies 100% of hard clauses with exact cost == opt_cost.
//   - Lower bound: DRAT proof certifies Hard /\ (Cost <= opt_cost - 1) is UNSAT.
inline MaxSatSolveResult solve_certified_maxsat(const std::string& name,
                                                const std::string& family,
                                                const oracle::WeightedMaxSatInstance& inst,
                                                double timeout_ms = 20000.0) {
    MaxSatSolveResult out;
    out.name = name;
    out.family = family;
    out.num_vars = inst.num_vars;
    out.num_hard = inst.hard_clauses.size();
    out.num_soft = inst.soft_clauses.size();
    for (const auto& sc : inst.soft_clauses) {
        out.total_soft_weight += sc.weight;
    }

    auto start = std::chrono::steady_clock::now();

    // Step 1: Find an initial feasible assignment satisfying all hard clauses.
    oracle::CNF hard_cnf;
    hard_cnf.num_vars = inst.num_vars;
    hard_cnf.clauses = inst.hard_clauses;

    solvers::SolverV4Config cfg;
    cfg.emit_drat_proof = true;

    auto init_res = solvers::solve_v4_cdcl_inproc(hard_cnf, cfg, timeout_ms);
    ++out.sat_calls;
    out.total_conflicts += init_res.conflicts;

    if (init_res.status != oracle::SolveStatus::SAT) {
        out.satisfiable = false;
        out.solve_ms = solvers::elapsed_ms(start);
        return out;
    }

    out.satisfiable = true;
    std::vector<int> best_model = init_res.model;
    uint64_t best_cost = oracle::evaluate_maxsat_cost(inst, best_model);

    // Step 2: Iteratively tighten upper bound via canonical totalizer encoding until
    // Hard /\ (Cost <= best_cost - 1) is proved UNSAT with a DRAT certificate.
    while (best_cost > 0) {
        double elapsed = solvers::elapsed_ms(start);
        if (elapsed >= timeout_ms) {
            out.solve_ms = elapsed;
            return out;
        }

        oracle::CNF bound_cnf = oracle::build_cost_bound_cnf(inst, best_cost - 1);
        auto res = solvers::solve_v4_cdcl_inproc(bound_cnf, cfg, timeout_ms - elapsed);
        ++out.sat_calls;
        out.total_conflicts += res.conflicts;

        if (res.status == oracle::SolveStatus::SAT) {
            std::vector<int> cand_model(static_cast<std::size_t>(inst.num_vars + 1), 0);
            for (int v = 1; v <= inst.num_vars; ++v) {
                cand_model[static_cast<std::size_t>(v)] = res.model[static_cast<std::size_t>(v)];
            }
            uint64_t cand_cost = oracle::evaluate_maxsat_cost(inst, cand_model);
            best_cost = cand_cost;
            best_model = std::move(cand_model);
        } else if (res.status == oracle::SolveStatus::UNSAT) {
            out.lower_bound_proof = std::move(res.drat_proof);
            out.lb_cnf_vars = bound_cnf.num_vars;
            out.lb_cnf_clauses = bound_cnf.clauses.size();
            break;
        } else {
            out.solve_ms = solvers::elapsed_ms(start);
            return out;
        }
    }

    out.opt_cost = best_cost;
    out.model = std::move(best_model);
    out.solve_ms = solvers::elapsed_ms(start);

    // Step 3: Independently certify BOTH upper-bound witness AND lower-bound DRAT proof.
    auto vstart = std::chrono::steady_clock::now();
    oracle::MaxSatCertificate cert;
    cert.opt_cost = out.opt_cost;
    cert.model = out.model;
    cert.lower_bound_proof = out.lower_bound_proof;

    oracle::MaxSatVerifyReport rep;
    out.certified = oracle::verify_maxsat_optimality(inst, cert, &rep);
    out.lb_drat_steps = rep.drat_stats.total_steps;
    out.lb_drat_deletions = rep.drat_stats.deletions;
    out.verify_ms = solvers::elapsed_ms(vstart);
    return out;
}

// ============================================================================
// Real-World Combinatorial Optimization Benchmarks (Weighted Partial MaxSAT)
// ============================================================================

inline oracle::WeightedMaxSatInstance make_mvc_from_edges(
    int num_vertices,
    const std::vector<std::pair<int, int>>& edges) {
    oracle::WeightedMaxSatInstance inst;
    inst.num_vars = num_vertices;
    // Hard clauses: every edge (u, v) must have at least one endpoint in the vertex cover.
    for (const auto& [u, v] : edges) {
        inst.hard_clauses.push_back({u, v});
    }
    // Soft clauses: prefer excluding each vertex (weight 1) -> minimizing falsified softs = MVC size.
    for (int v = 1; v <= num_vertices; ++v) {
        inst.soft_clauses.push_back({{-v}, 1});
    }
    return inst;
}

// Petersen Graph: 10 vertices, 15 edges, known exact Minimum Vertex Cover = 6.
inline oracle::WeightedMaxSatInstance make_mvc_petersen() {
    std::vector<std::pair<int, int>> edges = {
        // Outer 5-cycle: 1-2-3-4-5-1
        {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 1},
        // Inner pentagram: 6-8-10-7-9-6
        {6, 8}, {8, 10}, {10, 7}, {7, 9}, {9, 6},
        // Spokes: i -- (i+5)
        {1, 6}, {2, 7}, {3, 8}, {4, 9}, {5, 10}
    };
    return make_mvc_from_edges(10, edges);
}

// Mycielski M4 (Grötzsch Graph): 11 vertices, 20 edges, triangle-free, chromatic=4, exact MVC = 6.
inline oracle::WeightedMaxSatInstance make_mvc_mycielski_m4() {
    std::vector<std::pair<int, int>> edges = {
        // Base 5-cycle: 1..5
        {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 1},
        // Shadow vertices 6..10 connected to neighbors of (i-5) in base 5-cycle
        {6, 2}, {6, 5},
        {7, 1}, {7, 3},
        {8, 2}, {8, 4},
        {9, 3}, {9, 5},
        {10, 4}, {10, 1},
        // Apex vertex 11 connected to all shadow vertices 6..10
        {11, 6}, {11, 7}, {11, 8}, {11, 9}, {11, 10}
    };
    return make_mvc_from_edges(11, edges);
}

// Deterministic Erdos-Renyi Random Graph G(n, edge_pct%) for Minimum Vertex Cover.
inline oracle::WeightedMaxSatInstance make_mvc_random_graph(int n, uint64_t seed, int edge_pct = 35) {
    uint64_t state = seed ? seed : 1ULL;
    auto next_u64 = [&]() -> uint64_t {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    };
    std::vector<std::pair<int, int>> edges;
    for (int u = 1; u <= n; ++u) {
        for (int v = u + 1; v <= n; ++v) {
            if (static_cast<int>(next_u64() % 100ULL) < edge_pct) {
                edges.emplace_back(u, v);
            }
        }
    }
    return make_mvc_from_edges(n, edges);
}

// Weighted Cloud VM Placement with Hard Affinity, Anti-Affinity & Host Capacity Constraints:
//   - 6 VMs (0..5) placed onto 3 physical hosts (0..2) -> 18 boolean vars x(vm, host) = vm*3 + host + 1.
//   - Hard constraints:
//       1. Exactly-one host per VM.
//       2. Anti-affinity: DB-Primary (VM 0) != DB-Replica (VM 1), Gateway-A (VM 2) != Gateway-B (VM 3).
//       3. Affinity: Frontend (VM 4) == Cache (VM 5) (must share a host for low-latency IPC).
//       4. Capacity: at most 2 VMs per host (every triple of VMs cannot share the same host).
//   - Soft constraints (weighted placement cost):
//       Falsifying {-x(vm, host)} incurs cost_matrix[vm][host] in [1..7].
inline oracle::WeightedMaxSatInstance make_cloud_vm_placement() {
    constexpr int kVms = 6;
    constexpr int kHosts = 3;
    auto var = [](int vm, int h) { return vm * kHosts + h + 1; };

    oracle::WeightedMaxSatInstance inst;
    inst.num_vars = kVms * kHosts;

    // 1. Each VM placed on exactly one host.
    for (int v = 0; v < kVms; ++v) {
        std::vector<int> alo;
        for (int h = 0; h < kHosts; ++h) {
            alo.push_back(var(v, h));
        }
        inst.hard_clauses.push_back(std::move(alo));
        for (int h1 = 0; h1 < kHosts; ++h1) {
            for (int h2 = h1 + 1; h2 < kHosts; ++h2) {
                inst.hard_clauses.push_back({-var(v, h1), -var(v, h2)});
            }
        }
    }

    // 2. Hard anti-affinity: (0, 1) and (2, 3) cannot share a host.
    for (int h = 0; h < kHosts; ++h) {
        inst.hard_clauses.push_back({-var(0, h), -var(1, h)});
        inst.hard_clauses.push_back({-var(2, h), -var(3, h)});
    }

    // 3. Hard affinity: VM 4 and VM 5 must share the same host.
    for (int h = 0; h < kHosts; ++h) {
        inst.hard_clauses.push_back({-var(4, h), var(5, h)});
        inst.hard_clauses.push_back({var(4, h), -var(5, h)});
    }

    // 4. Hard host capacity: at most 2 VMs per host (forbid any 3 VMs on the same host).
    for (int h = 0; h < kHosts; ++h) {
        for (int a = 0; a < kVms; ++a) {
            for (int b = a + 1; b < kVms; ++b) {
                for (int c = b + 1; c < kVms; ++c) {
                    inst.hard_clauses.push_back({-var(a, h), -var(b, h), -var(c, h)});
                }
            }
        }
    }

    // 5. Weighted soft placement costs: cost_matrix[vm][host].
    const uint64_t cost[kVms][kHosts] = {
        {1, 4, 6}, // VM 0 (DB-Primary)
        {2, 3, 5}, // VM 1 (DB-Replica)
        {5, 1, 4}, // VM 2 (Gateway-A)
        {6, 2, 3}, // VM 3 (Gateway-B)
        {4, 5, 1}, // VM 4 (Frontend)
        {5, 4, 2}  // VM 5 (Cache)
    };
    for (int v = 0; v < kVms; ++v) {
        for (int h = 0; h < kHosts; ++h) {
            inst.soft_clauses.push_back({{-var(v, h)}, cost[v][h]});
        }
    }
    return inst;
}

// Weighted Max-Cut encoded as Weighted Partial MaxSAT:
//   For each edge (u, v) with weight w:
//     Soft {+u, +v} (weight w) and Soft {-u, -v} (weight w).
//   If x_u != x_v (cut edge), cost = 0; if x_u == x_v (uncut edge), cost = w.
//   Thus Max-Cut Weight = TotalEdgeWeight - opt_cost.
inline oracle::WeightedMaxSatInstance make_maxcut_from_weighted_edges(
    int num_vertices,
    const std::vector<std::tuple<int, int, uint64_t>>& edges) {
    oracle::WeightedMaxSatInstance inst;
    inst.num_vars = num_vertices;
    // Symmetry breaking: fix vertex 1 to partition 0.
    inst.hard_clauses.push_back({-1});
    for (const auto& [u, v, w] : edges) {
        inst.soft_clauses.push_back({{u, v}, w});
        inst.soft_clauses.push_back({{-u, -v}, w});
    }
    return inst;
}

// Petersen Graph Max-Cut: 10 vertices, 15 unit-weight edges. Known exact Max-Cut = 12 (Min-Uncut = 3).
inline oracle::WeightedMaxSatInstance make_maxcut_petersen() {
    std::vector<std::tuple<int, int, uint64_t>> edges = {
        {1, 2, 1}, {2, 3, 1}, {3, 4, 1}, {4, 5, 1}, {5, 1, 1},
        {6, 8, 1}, {8, 10, 1}, {10, 7, 1}, {7, 9, 1}, {9, 6, 1},
        {1, 6, 1}, {2, 7, 1}, {3, 8, 1}, {4, 9, 1}, {5, 10, 1}
    };
    return make_maxcut_from_weighted_edges(10, edges);
}

// Weighted 10-Node Network Max-Cut: 10 vertices, 18 weighted edges (weights 1..4).
inline oracle::WeightedMaxSatInstance make_maxcut_weighted_network() {
    std::vector<std::tuple<int, int, uint64_t>> edges = {
        {1, 2, 3}, {2, 3, 2}, {3, 4, 4}, {4, 5, 1}, {5, 1, 3},
        {6, 7, 2}, {7, 8, 3}, {8, 9, 2}, {9, 10, 4}, {10, 6, 1},
        {1, 6, 4}, {2, 7, 1}, {3, 8, 3}, {4, 9, 2}, {5, 10, 3},
        {1, 8, 2}, {3, 10, 1}, {2, 5, 2}
    };
    return make_maxcut_from_weighted_edges(10, edges);
}

} // namespace northstar::maxsat
