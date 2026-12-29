#pragma once

#include "../oracle/farkas_oracle.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace northstar::lra {

using northstar::oracle::FarkasVerifyResult;
using northstar::oracle::LpDualVerifyResult;
using northstar::oracle::LraInstance;
using northstar::oracle::LraPrimalVerifyResult;
using northstar::oracle::verify_farkas_certificate;
using northstar::oracle::verify_lp_strong_duality;
using northstar::oracle::verify_lra_primal;

enum class LraStatus {
    SAT,
    UNSAT,
    LP_OPTIMAL,
    UNBOUNDED,
    UNKNOWN
};

inline const char* lra_status_str(LraStatus s) {
    switch (s) {
        case LraStatus::SAT: return "SAT";
        case LraStatus::UNSAT: return "UNSAT";
        case LraStatus::LP_OPTIMAL: return "LP_OPTIMAL";
        case LraStatus::UNBOUNDED: return "UNBOUNDED";
        case LraStatus::UNKNOWN: return "UNKNOWN";
    }
    return "UNKNOWN";
}

struct LraSolveResult {
    std::string name;
    std::string mode; // "QF_LRA" or "LP_OPT"
    LraStatus status = LraStatus::UNKNOWN;
    std::vector<double> primal_x;
    std::vector<double> dual_y; // Farkas certificate (UNSAT) or LP dual (LP_OPTIMAL)
    double objective = 0.0;
    double dual_objective = 0.0;
    double duality_gap = 0.0;
    double max_primal_violation = 0.0;
    double farkas_yTA_inf = 0.0;
    double farkas_yTb = 0.0;
    int num_vars = 0;
    int num_constraints = 0;
    int phase1_pivots = 0;
    int phase2_pivots = 0;
    double solve_ms = 0.0;
    double verify_ms = 0.0;
    bool certified = false;
    std::string verify_reason;
};

namespace detail_simplex {

inline void pivot_tableau(std::vector<std::vector<double>>& tab,
                          std::vector<int>& basis,
                          int row,
                          int col) {
    const int num_rows = static_cast<int>(tab.size());
    const int num_cols = static_cast<int>(tab[0].size());
    const double piv = tab[static_cast<std::size_t>(row)][static_cast<std::size_t>(col)];
    const double inv_piv = 1.0 / piv;

    auto& prow = tab[static_cast<std::size_t>(row)];
    for (int j = 0; j < num_cols; ++j) {
        prow[static_cast<std::size_t>(j)] *= inv_piv;
    }
    prow[static_cast<std::size_t>(col)] = 1.0;

    for (int i = 0; i < num_rows; ++i) {
        if (i == row) continue;
        auto& cur = tab[static_cast<std::size_t>(i)];
        const double factor = cur[static_cast<std::size_t>(col)];
        if (std::fabs(factor) == 0.0) continue;
        for (int j = 0; j < num_cols; ++j) {
            cur[static_cast<std::size_t>(j)] -= factor * prow[static_cast<std::size_t>(j)];
        }
        cur[static_cast<std::size_t>(col)] = 0.0;
    }
    basis[static_cast<std::size_t>(row)] = col;
}

// Run primal simplex on tab[0..m-1] with reduced-cost row tab[m].
// Only columns in [0, active_cols) are allowed to enter.
// Returns: 0 = OPTIMAL, 1 = UNBOUNDED, 2 = ITER_LIMIT.
inline int run_simplex_loop(std::vector<std::vector<double>>& tab,
                            std::vector<int>& basis,
                            int active_cols,
                            int& pivots_out,
                            int max_pivots = 20000) {
    const int m = static_cast<int>(tab.size()) - 1;
    const int rhs_col = static_cast<int>(tab[0].size()) - 1;
    constexpr double RC_EPS = 1e-11;
    constexpr double PIV_EPS = 1e-11;

    int stall_count = 0;
    double prev_obj = -tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(rhs_col)];

    for (int iter = 0; iter < max_pivots; ++iter) {
        const bool use_bland = (stall_count >= 25);

        int enter_col = -1;
        if (use_bland) {
            for (int j = 0; j < active_cols; ++j) {
                if (tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(j)] < -RC_EPS) {
                    enter_col = j;
                    break;
                }
            }
        } else {
            double best_rc = -RC_EPS;
            for (int j = 0; j < active_cols; ++j) {
                double rc = tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(j)];
                if (rc < best_rc) {
                    best_rc = rc;
                    enter_col = j;
                }
            }
        }

        if (enter_col == -1) {
            return 0; // Optimal
        }

        int leave_row = -1;
        double best_ratio = std::numeric_limits<double>::infinity();
        for (int i = 0; i < m; ++i) {
            double a_ij = tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(enter_col)];
            if (a_ij > PIV_EPS) {
                double rhs = tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(rhs_col)];
                if (rhs < 0.0 && rhs > -1e-12) rhs = 0.0;
                double ratio = rhs / a_ij;
                if (leave_row == -1 || ratio < best_ratio - 1e-13 ||
                    (std::fabs(ratio - best_ratio) <= 1e-13 &&
                     basis[static_cast<std::size_t>(i)] < basis[static_cast<std::size_t>(leave_row)])) {
                    best_ratio = ratio;
                    leave_row = i;
                }
            }
        }

        if (leave_row == -1) {
            return 1; // Unbounded
        }

        pivot_tableau(tab, basis, leave_row, enter_col);
        ++pivots_out;

        double cur_obj = -tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(rhs_col)];
        if (std::fabs(cur_obj - prev_obj) <= 1e-13) {
            ++stall_count;
        } else {
            stall_count = 0;
            prev_obj = cur_obj;
        }
    }
    return 2;
}

} // namespace detail_simplex

// Certified Two-Phase Simplex Solver for:
//   - QF_LRA feasibility (solve_lp = false): finds primal x (A x <= b) or Farkas y.
//   - LP optimization    (solve_lp = true):  min c^T x s.t. A x <= b, emitting (x, y)
//     for Strong Duality or Farkas y if infeasible.
inline LraSolveResult solve_and_certify_lra(const std::string& name,
                                            const LraInstance& inst,
                                            bool solve_lp = false) {
    auto t0 = std::chrono::steady_clock::now();
    LraSolveResult out;
    out.name = name;
    out.mode = solve_lp ? "LP_OPT" : "QF_LRA";
    out.num_vars = inst.num_vars;
    out.num_constraints = static_cast<int>(inst.A.size());

    const int n = inst.num_vars;
    const int m = static_cast<int>(inst.A.size());
    if (n <= 0 || m <= 0 || static_cast<int>(inst.b.size()) != m) {
        out.status = LraStatus::UNKNOWN;
        out.verify_reason = "Invalid instance dimensions";
        return out;
    }

    // Column layout:
    //   [0 .. n-1]             : x^+_k >= 0
    //   [n .. 2n-1]            : x^-_k >= 0   (x_k = x^+_k - x^-_k)
    //   [2n .. 2n+m-1]         : slack s_i >= 0
    //   [2n+m .. 2n+m+k_art-1] : artificial variables a_r >= 0 (for rows with b_i < 0)
    const int slack_offset = 2 * n;
    const int art_offset = 2 * n + m;

    std::vector<int> row_art_col(static_cast<std::size_t>(m), -1);
    int num_art = 0;
    for (int i = 0; i < m; ++i) {
        if (inst.b[static_cast<std::size_t>(i)] < 0.0) {
            row_art_col[static_cast<std::size_t>(i)] = art_offset + num_art;
            ++num_art;
        }
    }

    const int total_vars = art_offset + num_art;
    const int rhs_col = total_vars;
    std::vector<std::vector<double>> tab(
        static_cast<std::size_t>(m + 1),
        std::vector<double>(static_cast<std::size_t>(total_vars + 1), 0.0)
    );
    std::vector<int> basis(static_cast<std::size_t>(m), -1);

    for (int i = 0; i < m; ++i) {
        const double sign = (inst.b[static_cast<std::size_t>(i)] < 0.0) ? -1.0 : 1.0;
        for (int j = 0; j < n; ++j) {
            double a_ij = sign * inst.A[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
            tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)] = a_ij;
            tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(n + j)] = -a_ij;
        }
        tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(slack_offset + i)] = sign;
        tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(rhs_col)] =
            sign * inst.b[static_cast<std::size_t>(i)];

        if (row_art_col[static_cast<std::size_t>(i)] != -1) {
            int acol = row_art_col[static_cast<std::size_t>(i)];
            tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(acol)] = 1.0;
            basis[static_cast<std::size_t>(i)] = acol;
        } else {
            basis[static_cast<std::size_t>(i)] = slack_offset + i;
        }
    }

    // Phase I objective: minimize sum of artificial variables.
    for (int a = 0; a < num_art; ++a) {
        tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(art_offset + a)] = 1.0;
    }
    for (int i = 0; i < m; ++i) {
        if (basis[static_cast<std::size_t>(i)] >= art_offset) {
            for (int j = 0; j <= rhs_col; ++j) {
                tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(j)] -=
                    tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
            }
        }
    }

    int p1_rc = detail_simplex::run_simplex_loop(tab, basis, total_vars, out.phase1_pivots);
    if (p1_rc != 0) {
        out.status = LraStatus::UNKNOWN;
        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        out.verify_reason = "Phase I failed to converge";
        return out;
    }

    const double phase1_obj = -tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(rhs_col)];
    if (phase1_obj > 1e-8) {
        // Infeasible! Extract exact Farkas certificate directly from slack reduced costs.
        out.status = LraStatus::UNSAT;
        out.dual_y.assign(static_cast<std::size_t>(m), 0.0);
        for (int i = 0; i < m; ++i) {
            double yi = tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(slack_offset + i)];
            if (yi < 0.0 && yi > -1e-12) yi = 0.0;
            out.dual_y[static_cast<std::size_t>(i)] = yi;
        }
        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();

        auto v0 = std::chrono::steady_clock::now();
        FarkasVerifyResult fchk = verify_farkas_certificate(inst, out.dual_y);
        out.verify_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - v0).count();
        out.certified = fchk.ok;
        out.farkas_yTA_inf = fchk.yTA_inf_norm;
        out.farkas_yTb = fchk.yTb;
        out.verify_reason = fchk.reason;
        return out;
    }

    auto extract_primal = [&]() {
        std::vector<double> u(static_cast<std::size_t>(total_vars), 0.0);
        for (int i = 0; i < m; ++i) {
            int bv = basis[static_cast<std::size_t>(i)];
            if (bv >= 0 && bv < total_vars) {
                u[static_cast<std::size_t>(bv)] =
                    tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(rhs_col)];
            }
        }
        std::vector<double> x(static_cast<std::size_t>(n), 0.0);
        for (int j = 0; j < n; ++j) {
            x[static_cast<std::size_t>(j)] =
                u[static_cast<std::size_t>(j)] - u[static_cast<std::size_t>(n + j)];
        }
        return x;
    };

    if (!solve_lp) {
        out.status = LraStatus::SAT;
        out.primal_x = extract_primal();
        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();

        auto v0 = std::chrono::steady_clock::now();
        LraPrimalVerifyResult pchk = verify_lra_primal(inst, out.primal_x);
        out.verify_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - v0).count();
        out.certified = pchk.ok;
        out.max_primal_violation = pchk.max_violation;
        out.verify_reason = pchk.reason;
        return out;
    }

    // Phase II: Pivot out any remaining degenerate artificial variables from the basis.
    for (int i = 0; i < m; ++i) {
        if (basis[static_cast<std::size_t>(i)] >= art_offset) {
            int piv_col = -1;
            double best_abs = 1e-11;
            for (int j = 0; j < art_offset; ++j) {
                double a_ij = std::fabs(tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
                if (a_ij > best_abs) {
                    best_abs = a_ij;
                    piv_col = j;
                }
            }
            if (piv_col != -1) {
                detail_simplex::pivot_tableau(tab, basis, i, piv_col);
            }
        }
    }

    // Set up Phase II objective: min c^T x^+ - c^T x^-.
    std::fill(tab[static_cast<std::size_t>(m)].begin(),
              tab[static_cast<std::size_t>(m)].end(), 0.0);
    for (int j = 0; j < n; ++j) {
        double cj = (j < static_cast<int>(inst.c.size())) ? inst.c[static_cast<std::size_t>(j)] : 0.0;
        tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(j)] = cj;
        tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(n + j)] = -cj;
    }
    for (int i = 0; i < m; ++i) {
        int bv = basis[static_cast<std::size_t>(i)];
        if (bv >= 0 && bv < art_offset) {
            double coef = tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(bv)];
            if (std::fabs(coef) > 0.0) {
                for (int j = 0; j <= rhs_col; ++j) {
                    tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(j)] -=
                        coef * tab[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
                }
            }
        }
    }

    int p2_rc = detail_simplex::run_simplex_loop(tab, basis, art_offset, out.phase2_pivots);
    if (p2_rc == 1) {
        out.status = LraStatus::UNBOUNDED;
        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        out.verify_reason = "LP is unbounded";
        return out;
    }
    if (p2_rc != 0) {
        out.status = LraStatus::UNKNOWN;
        out.solve_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        out.verify_reason = "Phase II failed to converge";
        return out;
    }

    out.status = LraStatus::LP_OPTIMAL;
    out.primal_x = extract_primal();
    out.dual_y.assign(static_cast<std::size_t>(m), 0.0);
    for (int i = 0; i < m; ++i) {
        double yi = tab[static_cast<std::size_t>(m)][static_cast<std::size_t>(slack_offset + i)];
        if (yi < 0.0 && yi > -1e-12) yi = 0.0;
        out.dual_y[static_cast<std::size_t>(i)] = yi;
    }
    out.solve_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();

    auto v0 = std::chrono::steady_clock::now();
    LpDualVerifyResult dchk = verify_lp_strong_duality(inst, out.primal_x, out.dual_y);
    out.verify_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - v0).count();
    out.certified = dchk.ok;
    out.objective = dchk.primal_obj;
    out.dual_objective = dchk.dual_obj;
    out.duality_gap = dchk.duality_gap;
    out.max_primal_violation = dchk.max_primal_violation;
    out.verify_reason = dchk.reason;
    return out;
}

// ============================================================================
// 8 Benchmark Suite for Certified QF_LRA & Strong-Duality LP
// ============================================================================

struct LraBenchmark {
    std::string name;
    bool solve_lp = false;
    LraStatus expected_status = LraStatus::SAT;
    LraInstance inst;
};

inline void add_le(LraInstance& inst, std::vector<double> row, double rhs) {
    inst.A.push_back(std::move(row));
    inst.b.push_back(rhs);
}

inline void add_ge(LraInstance& inst, std::vector<double> row, double rhs) {
    for (double& v : row) v = -v;
    inst.A.push_back(std::move(row));
    inst.b.push_back(-rhs);
}

inline void add_eq(LraInstance& inst, const std::vector<double>& row, double rhs) {
    add_le(inst, row, rhs);
    add_ge(inst, row, rhs);
}

inline std::vector<LraBenchmark> build_lra_lp_suite() {
    std::vector<LraBenchmark> suite;

    // 1. LRA-Feasible-Polytope-6D (SAT)
    {
        LraInstance inst;
        inst.num_vars = 6;
        for (int j = 0; j < 6; ++j) {
            std::vector<double> e(6, 0.0);
            e[static_cast<std::size_t>(j)] = 1.0;
            add_ge(inst, e, 1.0 + 0.5 * j);
            add_le(inst, e, 10.0);
        }
        add_le(inst, {1, 1, 1, 0, 0, 0}, 15.0);
        add_le(inst, {0, 0, 0, 1, 1, 1}, 20.0);
        add_ge(inst, {1, 2, 1, 1, 2, 1}, 22.0);
        add_le(inst, {2, 1, 1, 2, 1, 1}, 40.0);
        suite.push_back({"LRA-Feasible-Polytope-6D", false, LraStatus::SAT, std::move(inst)});
    }

    // 2. LRA-Feasible-NetworkFlow-8D (SAT)
    // 4-node flow network: source S -> {A, B} -> {C, D} -> T, 8 directed edges.
    {
        LraInstance inst;
        inst.num_vars = 8;
        const std::vector<double> cap = {12, 10, 8, 6, 7, 9, 11, 13};
        for (int e = 0; e < 8; ++e) {
            std::vector<double> row(8, 0.0);
            row[static_cast<std::size_t>(e)] = 1.0;
            add_ge(inst, row, 0.0);
            add_le(inst, row, cap[static_cast<std::size_t>(e)]);
        }
        // Flow conservation at A (e0 = e2 + e3), B (e1 = e4 + e5), C (e2 + e4 = e6), D (e3 + e5 = e7)
        add_eq(inst, {1, 0, -1, -1, 0, 0, 0, 0}, 0.0);
        add_eq(inst, {0, 1, 0, 0, -1, -1, 0, 0}, 0.0);
        add_eq(inst, {0, 0, 1, 0, 1, 0, -1, 0}, 0.0);
        add_eq(inst, {0, 0, 0, 1, 0, 1, 0, -1}, 0.0);
        // Demand at sink >= 18
        add_ge(inst, {0, 0, 0, 0, 0, 0, 1, 1}, 18.0);
        suite.push_back({"LRA-Feasible-NetworkFlow-8D", false, LraStatus::SAT, std::move(inst)});
    }

    // 3. LRA-Infeasible-Resource-Conflict (UNSAT + Farkas)
    // 4 tasks requiring minimum CPU shares summing to 110% of 100% capacity.
    {
        LraInstance inst;
        inst.num_vars = 4;
        add_ge(inst, {1, 0, 0, 0}, 30.0);
        add_ge(inst, {0, 1, 0, 0}, 25.0);
        add_ge(inst, {0, 0, 1, 0}, 35.0);
        add_ge(inst, {0, 0, 0, 1}, 20.0);
        add_le(inst, {1, 1, 1, 1}, 100.0);
        add_le(inst, {1, 1, 0, 0}, 60.0);
        suite.push_back({"LRA-Infeasible-Resource-Conflict", false, LraStatus::UNSAT, std::move(inst)});
    }

    // 4. LRA-Infeasible-Scheduling-Deadlines (UNSAT + Farkas)
    // 5-job precedence chain: t0 >= 0, t1 - t0 >= 4, t2 - t1 >= 5, t3 - t2 >= 6, t4 - t3 >= 3, t4 <= 15.
    {
        LraInstance inst;
        inst.num_vars = 5;
        add_ge(inst, {1, 0, 0, 0, 0}, 0.0);
        add_ge(inst, {-1, 1, 0, 0, 0}, 4.0);
        add_ge(inst, {0, -1, 1, 0, 0}, 5.0);
        add_ge(inst, {0, 0, -1, 1, 0}, 6.0);
        add_ge(inst, {0, 0, 0, -1, 1}, 3.0);
        add_le(inst, {0, 0, 0, 0, 1}, 15.0); // Critical path requires 18 > 15!
        suite.push_back({"LRA-Infeasible-Scheduling-Deadlines", false, LraStatus::UNSAT, std::move(inst)});
    }

    // 5. LRA-Infeasible-DC-OPF-Thermal-Cut (UNSAT + Farkas)
    // 3-bus DC-OPF:
    //   Variables: [g1, g2, f13, f23] (MW)
    //   Bus 1 (gen g1, export f13): g1 - f13 = 0, 0 <= g1 <= 120
    //   Bus 2 (gen g2, export f23): g2 - f23 = 0, 0 <= g2 <= 100
    //   Bus 3 (load 150 MW): f13 + f23 = 150
    //   Thermal limits on cutset lines into Bus 3: |f13| <= 75, |f23| <= 60 (max cut = 135 < 150!)
    {
        LraInstance inst;
        inst.num_vars = 4;
        add_ge(inst, {1, 0, 0, 0}, 0.0);
        add_le(inst, {1, 0, 0, 0}, 120.0);
        add_ge(inst, {0, 1, 0, 0}, 0.0);
        add_le(inst, {0, 1, 0, 0}, 100.0);
        add_eq(inst, {1, 0, -1, 0}, 0.0);
        add_eq(inst, {0, 1, 0, -1}, 0.0);
        add_eq(inst, {0, 0, 1, 1}, 150.0);
        add_le(inst, {0, 0, 1, 0}, 75.0);
        add_ge(inst, {0, 0, 1, 0}, -75.0);
        add_le(inst, {0, 0, 0, 1}, 60.0);
        add_ge(inst, {0, 0, 0, 1}, -60.0);
        suite.push_back({"LRA-Infeasible-DC-OPF-Thermal-Cut", false, LraStatus::UNSAT, std::move(inst)});
    }

    // 6. LP-Optimal-Economic-Dispatch (LP_OPT + Strong Duality)
    // 4-generator power dispatch minimizing cost $/MWh subject to bounds, reserve, and 260 MW demand.
    {
        LraInstance inst;
        inst.num_vars = 4;
        inst.c = {20.0, 32.0, 45.0, 60.0}; // $/MWh
        const std::vector<double> pmin = {20.0, 15.0, 10.0, 0.0};
        const std::vector<double> pmax = {100.0, 90.0, 80.0, 70.0};
        for (int g = 0; g < 4; ++g) {
            std::vector<double> e(4, 0.0);
            e[static_cast<std::size_t>(g)] = 1.0;
            add_ge(inst, e, pmin[static_cast<std::size_t>(g)]);
            add_le(inst, e, pmax[static_cast<std::size_t>(g)]);
        }
        // Load balance: sum(g) >= 260
        add_ge(inst, {1, 1, 1, 1}, 260.0);
        // Carbon emission cap: 0.9*g0 + 0.6*g1 + 0.3*g2 + 0.1*g3 <= 155
        add_le(inst, {0.9, 0.6, 0.3, 0.1}, 155.0);
        suite.push_back({"LP-Optimal-Economic-Dispatch", true, LraStatus::LP_OPTIMAL, std::move(inst)});
    }

    // 7. LP-Optimal-Refinery-Blending (LP_OPT + Strong Duality)
    // 5 feedstocks blended to produce >= 1000 barrels meeting octane >= 91 and sulfur <= 0.45%.
    {
        LraInstance inst;
        inst.num_vars = 5;
        inst.c = {52.0, 61.0, 74.0, 83.0, 95.0}; // $/bbl
        const std::vector<double> max_avail = {350.0, 400.0, 350.0, 300.0, 250.0};
        for (int j = 0; j < 5; ++j) {
            std::vector<double> e(5, 0.0);
            e[static_cast<std::size_t>(j)] = 1.0;
            add_ge(inst, e, 0.0);
            add_le(inst, e, max_avail[static_cast<std::size_t>(j)]);
        }
        // Volume = 1000 bbl
        add_eq(inst, {1, 1, 1, 1, 1}, 1000.0);
        // Octane >= 91: (84-91)*x0 + (88-91)*x1 + (92-91)*x2 + (96-91)*x3 + (102-91)*x4 >= 0
        add_ge(inst, {-7.0, -3.0, 1.0, 5.0, 11.0}, 0.0);
        // Sulfur <= 0.45%: (0.8-0.45)*x0 + (0.6-0.45)*x1 + (0.4-0.45)*x2 + (0.25-0.45)*x3 + (0.1-0.45)*x4 <= 0
        add_le(inst, {0.35, 0.15, -0.05, -0.20, -0.35}, 0.0);
        suite.push_back({"LP-Optimal-Refinery-Blending", true, LraStatus::LP_OPTIMAL, std::move(inst)});
    }

    // 8. LP-Optimal-Cloud-Autoscaling (LP_OPT + Strong Duality)
    // 6 instance tiers minimizing hourly cost subject to vCPU, RAM, GPU-equiv, and HA spread limits.
    {
        LraInstance inst;
        inst.num_vars = 6;
        inst.c = {0.18, 0.34, 0.65, 1.20, 2.10, 3.80}; // $/hr
        for (int j = 0; j < 6; ++j) {
            std::vector<double> e(6, 0.0);
            e[static_cast<std::size_t>(j)] = 1.0;
            add_ge(inst, e, 0.0);
            add_le(inst, e, 40.0);
        }
        // vCPU >= 240
        add_ge(inst, {2, 4, 8, 16, 32, 64}, 240.0);
        // RAM (GB) >= 720
        add_ge(inst, {4, 16, 32, 64, 128, 256}, 720.0);
        // High-memory tier minimum (x3 + x4 + x5 >= 4)
        add_ge(inst, {0, 0, 0, 1, 1, 1}, 4.0);
        // Max fleet count <= 60
        add_le(inst, {1, 1, 1, 1, 1, 1}, 60.0);
        suite.push_back({"LP-Optimal-Cloud-Autoscaling", true, LraStatus::LP_OPTIMAL, std::move(inst)});
    }

    return suite;
}

} // namespace northstar::lra
