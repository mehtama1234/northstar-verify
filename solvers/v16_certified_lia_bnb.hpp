#pragma once

#include "../oracle/euf_lia_oracle.hpp"
#include "v10_certified_lra_simplex.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::lia {

using northstar::lra::LraSolveResult;
using northstar::lra::LraStatus;
using northstar::lra::solve_and_certify_lra;
using northstar::oracle::LiaBnbNode;
using northstar::oracle::LiaBnbProofTree;
using northstar::oracle::LiaSatVerifyResult;
using northstar::oracle::LiaUnsatVerifyResult;
using northstar::oracle::LraInstance;
using northstar::oracle::verify_lia_sat_model;
using northstar::oracle::verify_lia_unsat_proof;

enum class LiaStatus {
    SAT,
    UNSAT,
    UNKNOWN
};

inline const char* lia_status_str(LiaStatus s) {
    switch (s) {
        case LiaStatus::SAT: return "SAT";
        case LiaStatus::UNSAT: return "UNSAT";
        case LiaStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct LiaSolveResult {
    std::string name;
    std::string domain;
    LiaStatus status = LiaStatus::UNKNOWN;
    bool certified = false;
    bool root_lp_feasible = false;
    int num_vars = 0;
    int num_constraints = 0;
    std::vector<int64_t> integer_x;
    LiaBnbProofTree proof_tree;
    std::size_t lp_nodes_solved = 0;
    std::size_t leaf_count = 0;
    std::size_t internal_count = 0;
    std::size_t max_depth = 0;
    double max_integrality_err = 0.0;
    double max_primal_violation = 0.0;
    double worst_yTA_inf = 0.0;
    double max_yTb = 0.0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    std::string verify_reason;
};

struct LiaBenchmark {
    std::string name;
    std::string domain;
    LraInstance inst;
    LiaStatus expected_status = LiaStatus::SAT;
    bool expect_root_lp_feasible = true;
};

// Certified QF_LIA Integer Branch-and-Bound Solver.
// At every node solves the LP relaxation via v10_certified_lra_simplex.hpp:
//   - Integer-feasible solution -> returns SAT integer witness verified by frozen v6 oracle.
//   - Infeasible LP node -> extracts exact Farkas certificate leaf.
//   - Fractional LP node -> branches cleanly x_j <= floor(x_j) vs x_j >= floor(x_j) + 1.
inline LiaSolveResult solve_and_certify_lia(const std::string& name,
                                            const std::string& domain,
                                            const LraInstance& inst,
                                            std::size_t max_lp_nodes = 4096,
                                            std::size_t max_depth = 48) {
    auto t0 = std::chrono::steady_clock::now();
    LiaSolveResult out;
    out.name = name;
    out.domain = domain;
    out.num_vars = inst.num_vars;
    out.num_constraints = static_cast<int>(inst.A.size());

    if (inst.num_vars <= 0 || inst.A.empty() || inst.A.size() != inst.b.size()) {
        out.status = LiaStatus::UNKNOWN;
        out.verify_reason = "Invalid LIA instance dimensions";
        return out;
    }

    LiaBnbProofTree tree;
    LraInstance local_inst = inst;
    std::vector<double> found_x;
    bool found_sat = false;
    bool aborted = false;

    // Returns node index in tree.nodes if UNSAT, or -1 if SAT / aborted.
    auto bnb_dfs = [&](auto&& self, std::size_t depth) -> int {
        if (found_sat || aborted) return -1;
        if (out.lp_nodes_solved >= max_lp_nodes || depth > max_depth) {
            aborted = true;
            return -1;
        }

        ++out.lp_nodes_solved;
        LraSolveResult lra = solve_and_certify_lra("lia_bnb_node", local_inst, false);

        if (depth == 0) {
            out.root_lp_feasible = (lra.status == LraStatus::SAT);
        }

        if (lra.status == LraStatus::UNSAT) {
            if (!lra.certified) {
                aborted = true;
                return -1;
            }
            LiaBnbNode leaf;
            leaf.is_leaf = true;
            leaf.farkas_y = std::move(lra.dual_y);
            int idx = static_cast<int>(tree.nodes.size());
            tree.nodes.push_back(std::move(leaf));
            return idx;
        }

        if (lra.status != LraStatus::SAT) {
            aborted = true;
            return -1;
        }

        // Check if primal_x is integer-feasible for the base instance.
        const int n = inst.num_vars;
        std::vector<double> rounded(static_cast<std::size_t>(n), 0.0);
        double max_frac_dist = 0.0;
        int best_var = -1;
        double best_score = -1.0;

        for (int j = 0; j < n; ++j) {
            double v = lra.primal_x[static_cast<std::size_t>(j)];
            double r = std::round(v);
            rounded[static_cast<std::size_t>(j)] = r;
            double dist = std::fabs(v - r);
            if (dist > max_frac_dist) {
                max_frac_dist = dist;
            }
            double f = v - std::floor(v);
            double score = std::min(f, 1.0 - f);
            if (score > best_score) {
                best_score = score;
                best_var = j;
            }
        }

        if (max_frac_dist < 1e-7) {
            LiaSatVerifyResult sat_chk = verify_lia_sat_model(inst, rounded);
            if (sat_chk.ok) {
                found_x = std::move(rounded);
                found_sat = true;
                return -1;
            }
        }

        if (best_var < 0) {
            aborted = true;
            return -1;
        }

        double v_branch = lra.primal_x[static_cast<std::size_t>(best_var)];
        int64_t k = static_cast<int64_t>(std::floor(v_branch));
        // Guard against near-integer value where floor(v) == round(v) - 1 or round(v)
        if (std::fabs(v_branch - static_cast<double>(k)) < 1e-9 && v_branch < static_cast<double>(k) + 1e-9) {
            // If v_branch is essentially k, split on x <= k - 1 vs x >= k if k failed,
            // or standard k vs k+1 (if k was already integer, another var must be fractional;
            // if all were integer and violated base_inst, fail cleanly).
            if (best_score < 1e-9) {
                aborted = true;
                return -1;
            }
        }

        // Left branch: x[best_var] <= k
        int left_idx = -1;
        {
            std::vector<double> row(static_cast<std::size_t>(n), 0.0);
            row[static_cast<std::size_t>(best_var)] = 1.0;
            local_inst.A.push_back(std::move(row));
            local_inst.b.push_back(static_cast<double>(k));
            left_idx = self(self, depth + 1);
            local_inst.A.pop_back();
            local_inst.b.pop_back();
        }
        if (found_sat || aborted || left_idx < 0) return -1;

        // Right branch: -x[best_var] <= -(k + 1)  (x[best_var] >= k + 1)
        int right_idx = -1;
        {
            std::vector<double> row(static_cast<std::size_t>(n), 0.0);
            row[static_cast<std::size_t>(best_var)] = -1.0;
            local_inst.A.push_back(std::move(row));
            local_inst.b.push_back(-static_cast<double>(k + 1));
            right_idx = self(self, depth + 1);
            local_inst.A.pop_back();
            local_inst.b.pop_back();
        }
        if (found_sat || aborted || right_idx < 0) return -1;

        LiaBnbNode internal;
        internal.is_leaf = false;
        internal.branch_var = best_var;
        internal.left_upper = k;
        internal.right_lower = k + 1;
        internal.left_child = left_idx;
        internal.right_child = right_idx;
        int idx = static_cast<int>(tree.nodes.size());
        tree.nodes.push_back(std::move(internal));
        return idx;
    };

    int root_idx = bnb_dfs(bnb_dfs, 0);
    out.solve_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    if (found_sat) {
        out.status = LiaStatus::SAT;
        out.integer_x.reserve(found_x.size());
        for (double v : found_x) {
            out.integer_x.push_back(static_cast<int64_t>(std::llround(v)));
        }
        auto v0 = std::chrono::steady_clock::now();
        LiaSatVerifyResult vres = verify_lia_sat_model(inst, found_x);
        out.verify_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - v0).count();
        out.certified = vres.ok;
        out.max_integrality_err = vres.max_integrality_err;
        out.max_primal_violation = vres.max_primal_violation;
        out.verify_reason = vres.reason;
        return out;
    }

    if (!aborted && root_idx >= 0) {
        out.status = LiaStatus::UNSAT;
        tree.root = root_idx;
        auto v0 = std::chrono::steady_clock::now();
        LiaUnsatVerifyResult vres = verify_lia_unsat_proof(inst, tree);
        out.verify_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - v0).count();
        out.certified = vres.ok;
        out.leaf_count = vres.leaf_count;
        out.internal_count = vres.internal_count;
        out.max_depth = vres.max_depth;
        out.worst_yTA_inf = vres.worst_yTA_inf;
        out.max_yTb = vres.max_yTb;
        out.verify_reason = vres.reason;
        out.proof_tree = std::move(tree);
        return out;
    }

    out.status = LiaStatus::UNKNOWN;
    out.verify_reason = "LIA Branch-and-Bound node/depth limit reached or simplex failure";
    return out;
}

// ============================================================================
// 6 Certified QF_LIA Benchmarks (3 SAT Integer + 3 UNSAT LP-Feasible Polytopes)
// ============================================================================
inline std::vector<LiaBenchmark> build_lia_benchmark_suite() {
    std::vector<LiaBenchmark> suite;

    // 1. Integer Knapsack Budget Feasibility (SAT)
    {
        LraInstance inst;
        inst.num_vars = 3;
        // 3x0 + 4x1 + 5x2 <= 14
        // 5x0 + 7x1 + 9x2 >= 24  -> -5x0 - 7x1 - 9x2 <= -24
        // x0 + x1 + x2 <= 4
        // 0 <= x0, x1, x2 <= 3
        inst.A = {
            { 3.0,  4.0,  5.0},
            {-5.0, -7.0, -9.0},
            { 1.0,  1.0,  1.0},
            {-1.0,  0.0,  0.0},
            { 0.0, -1.0,  0.0},
            { 0.0,  0.0, -1.0},
            { 1.0,  0.0,  0.0},
            { 0.0,  1.0,  0.0},
            { 0.0,  0.0,  1.0}
        };
        inst.b = {14.0, -24.0, 4.0, 0.0, 0.0, 0.0, 3.0, 3.0, 3.0};
        suite.push_back({"LIA-Knapsack-Budget-SAT", "Combinatorial Opt", std::move(inst), LiaStatus::SAT, true});
    }

    // 2. Discrete Job-Scheduling Slot Allocation (SAT)
    {
        LraInstance inst;
        inst.num_vars = 3;
        // t0 + t1 + t2 >= 7       -> -t0 - t1 - t2 <= -7
        // 2*t0 - t1 <= 2
        // t1 + 2*t2 <= 8
        // 1 <= t0, t1 <= 5; 2 <= t2 <= 5
        inst.A = {
            {-1.0, -1.0, -1.0},
            { 2.0, -1.0,  0.0},
            { 0.0,  1.0,  2.0},
            {-1.0,  0.0,  0.0},
            { 0.0, -1.0,  0.0},
            { 0.0,  0.0, -1.0},
            { 1.0,  0.0,  0.0},
            { 0.0,  1.0,  0.0},
            { 0.0,  0.0,  1.0}
        };
        inst.b = {-7.0, 2.0, 8.0, -1.0, -1.0, -2.0, 5.0, 5.0, 5.0};
        suite.push_back({"LIA-Job-Scheduling-Slots-SAT", "Task Scheduling", std::move(inst), LiaStatus::SAT, true});
    }

    // 3. 4-Variable Server Resource Allocation (SAT)
    {
        LraInstance inst;
        inst.num_vars = 4;
        // s0 + s1 + s2 + s3 <= 6
        // 2*s0 + 3*s1 + 5*s2 + 7*s3 >= 24  -> -2*s0 - 3*s1 - 5*s2 - 7*s3 <= -24
        // 0 <= s0, s1 <= 4; 0 <= s2, s3 <= 2
        inst.A = {
            { 1.0,  1.0,  1.0,  1.0},
            {-2.0, -3.0, -5.0, -7.0},
            {-1.0,  0.0,  0.0,  0.0},
            { 0.0, -1.0,  0.0,  0.0},
            { 0.0,  0.0, -1.0,  0.0},
            { 0.0,  0.0,  0.0, -1.0},
            { 1.0,  0.0,  0.0,  0.0},
            { 0.0,  1.0,  0.0,  0.0},
            { 0.0,  0.0,  1.0,  0.0},
            { 0.0,  0.0,  0.0,  1.0}
        };
        inst.b = {6.0, -24.0, 0.0, 0.0, 0.0, 0.0, 4.0, 4.0, 2.0, 2.0};
        suite.push_back({"LIA-Resource-Allocation-Opt-SAT", "Cloud Capacity", std::move(inst), LiaStatus::SAT, true});
    }

    // 4. 2D Fractional Diamond (UNSAT: LP feasible at (0.5, 0.5), zero integer points!)
    {
        LraInstance inst;
        inst.num_vars = 2;
        // x + y <= 1.5, -x - y <= -0.5, x - y <= 0.5, -x + y <= 0.5
        inst.A = {
            { 1.0,  1.0},
            {-1.0, -1.0},
            { 1.0, -1.0},
            {-1.0,  1.0}
        };
        inst.b = {1.5, -0.5, 0.5, 0.5};
        suite.push_back({"LIA-2D-Fractional-Diamond-UNSAT", "Integer Polytope", std::move(inst), LiaStatus::UNSAT, true});
    }

    // 5. Parity Diophantine Band 2x + 2y in [2.9, 3.1] on [0, 3]^2 (UNSAT: LP feasible at (0.75, 0.75)!)
    {
        LraInstance inst;
        inst.num_vars = 2;
        inst.A = {
            { 2.0,  2.0},
            {-2.0, -2.0},
            {-1.0,  0.0},
            { 0.0, -1.0},
            { 1.0,  0.0},
            { 0.0,  1.0}
        };
        inst.b = {3.1, -2.9, 0.0, 0.0, 3.0, 3.0};
        suite.push_back({"LIA-Parity-Diophantine-2x2y-UNSAT", "Diophantine Parity", std::move(inst), LiaStatus::UNSAT, true});
    }

    // 6. 3D Parity Hole 2(x + y + z) in [2.8, 3.2] on [0, 2]^3 (UNSAT: LP feasible at (0.5, 0.5, 0.5)!)
    {
        LraInstance inst;
        inst.num_vars = 3;
        inst.A = {
            { 2.0,  2.0,  2.0},
            {-2.0, -2.0, -2.0},
            {-1.0,  0.0,  0.0},
            { 0.0, -1.0,  0.0},
            { 0.0,  0.0, -1.0},
            { 1.0,  0.0,  0.0},
            { 0.0,  1.0,  0.0},
            { 0.0,  0.0,  1.0}
        };
        inst.b = {3.2, -2.8, 0.0, 0.0, 0.0, 2.0, 2.0, 2.0};
        suite.push_back({"LIA-3D-Cross-Polytope-Hole-UNSAT", "3D Integer Hole", std::move(inst), LiaStatus::UNSAT, true});
    }

    return suite;
}

} // namespace northstar::lia
