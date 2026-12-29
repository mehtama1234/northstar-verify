#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace northstar::oracle {

// ============================================================================
// NorthStar-Verify v4.0.0 Frozen Oracle (SHA-256 locked in ORACLE_V4.sha256)
//
// 1. Certified QF_LRA & LP Strong-Duality / Farkas Lemma Verifier:
//    - SAT primal feasibility:  A x <= b (max_violation < 1e-9)
//    - UNSAT Farkas proof:      y >= -1e-12, ||y^T A||_inf < 1e-9, y^T b < -1e-7
//    - LP Strong Duality:       min c^T x s.t. A x <= b
//                               primal A x <= b, dual y >= -1e-12,
//                               ||A^T y + c||_inf < 1e-9, |c^T x + b^T y| < 1e-8
//
// 2. Autonomous Drone Braking-Distance Safety Physics Evaluator:
//    - Independent discrete-time tick-by-tick kinematics simulator checking
//      whether a returned fixed-point counterexample (v0, d_wall) genuinely
//      starts inside the controller's safe zone and breaches the wall.
// ============================================================================

struct LraInstance {
    int num_vars = 0;                     // n
    std::vector<std::vector<double>> A;   // m x n
    std::vector<double> b;                // m (A x <= b)
    std::vector<double> c;                // optional n (LP: min c^T x)
};

struct LraPrimalVerifyResult {
    bool ok = false;
    double max_violation = 0.0;
    std::string reason;
};

struct FarkasVerifyResult {
    bool ok = false;
    double min_y = 0.0;
    double yTA_inf_norm = 0.0;
    double yTb = 0.0;
    std::string reason;
};

struct LpDualVerifyResult {
    bool ok = false;
    double primal_obj = 0.0;
    double dual_obj = 0.0;
    double duality_gap = 0.0;
    double max_primal_violation = 0.0;
    double dual_stationarity_inf = 0.0;
    double min_y = 0.0;
    std::string reason;
};

namespace detail_v4 {

inline bool validate_matrix_ab(const LraInstance& inst, std::string& err) {
    if (inst.num_vars <= 0) {
        err = "Invalid num_vars <= 0";
        return false;
    }
    if (inst.A.empty() || inst.A.size() != inst.b.size()) {
        err = "Dimension mismatch between A and b or empty A";
        return false;
    }
    const std::size_t n = static_cast<std::size_t>(inst.num_vars);
    for (std::size_t i = 0; i < inst.A.size(); ++i) {
        if (inst.A[i].size() != n) {
            err = "Row " + std::to_string(i) + " of A does not match num_vars";
            return false;
        }
        if (!std::isfinite(inst.b[i])) {
            err = "Non-finite entry in b at index " + std::to_string(i);
            return false;
        }
        for (std::size_t j = 0; j < n; ++j) {
            if (!std::isfinite(inst.A[i][j])) {
                err = "Non-finite entry in A at (" + std::to_string(i) + "," + std::to_string(j) + ")";
                return false;
            }
        }
    }
    return true;
}

} // namespace detail_v4

// 1a. Independently verify SAT primal feasibility: A x <= b (max_violation < 1e-9).
inline LraPrimalVerifyResult verify_lra_primal(const LraInstance& inst,
                                               const std::vector<double>& x,
                                               double tol = 1e-9) {
    LraPrimalVerifyResult res;
    if (!detail_v4::validate_matrix_ab(inst, res.reason)) {
        return res;
    }
    const std::size_t n = static_cast<std::size_t>(inst.num_vars);
    const std::size_t m = inst.A.size();
    if (x.size() != n) {
        res.reason = "Primal vector x size mismatch";
        return res;
    }
    for (std::size_t j = 0; j < n; ++j) {
        if (!std::isfinite(x[j])) {
            res.reason = "Non-finite value in primal vector x";
            return res;
        }
    }

    double max_viol = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        double lhs = 0.0;
        for (std::size_t j = 0; j < n; ++j) {
            lhs += inst.A[i][j] * x[j];
        }
        double viol = lhs - inst.b[i];
        if (viol > max_viol) {
            max_viol = viol;
        }
    }

    res.max_violation = max_viol;
    if (!(max_viol < tol)) {
        res.reason = "Primal infeasibility: max(Ax - b) = " + std::to_string(max_viol) +
                     " >= " + std::to_string(tol);
        return res;
    }
    res.ok = true;
    res.reason = "OK";
    return res;
}

// 1b. Independently verify UNSAT Farkas Lemma certificate:
//     y >= -1e-12, ||y^T A||_inf < 1e-9, y^T b < -1e-7.
inline FarkasVerifyResult verify_farkas_certificate(const LraInstance& inst,
                                                    const std::vector<double>& y) {
    FarkasVerifyResult res;
    if (!detail_v4::validate_matrix_ab(inst, res.reason)) {
        return res;
    }
    const std::size_t n = static_cast<std::size_t>(inst.num_vars);
    const std::size_t m = inst.A.size();
    if (y.size() != m) {
        res.reason = "Farkas vector y size mismatch";
        return res;
    }

    double min_y = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        if (!std::isfinite(y[i])) {
            res.reason = "Non-finite entry in Farkas vector y";
            return res;
        }
        if (i == 0 || y[i] < min_y) {
            min_y = y[i];
        }
    }
    res.min_y = min_y;
    if (!(min_y >= -1e-12)) {
        res.reason = "Farkas certificate has negative multiplier: min(y) = " + std::to_string(min_y);
        return res;
    }

    double max_abs_yTA = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        double sum = 0.0;
        for (std::size_t i = 0; i < m; ++i) {
            sum += y[i] * inst.A[i][j];
        }
        double a = std::fabs(sum);
        if (a > max_abs_yTA) {
            max_abs_yTA = a;
        }
    }
    res.yTA_inf_norm = max_abs_yTA;
    if (!(max_abs_yTA < 1e-9)) {
        res.reason = "Farkas certificate violates ||y^T A||_inf < 1e-9: " + std::to_string(max_abs_yTA);
        return res;
    }

    double yTb = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        yTb += y[i] * inst.b[i];
    }
    res.yTb = yTb;
    if (!(yTb < -1e-7)) {
        res.reason = "Farkas certificate violates y^T b < -1e-7: " + std::to_string(yTb);
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

// 1c. Independently verify LP Strong-Duality Optimality Certificate for:
//     min c^T x  subject to  A x <= b.
//     Dual: max -b^T y  subject to  A^T y + c = 0, y >= 0.
//     Checks:
//       - Primal feasibility: max(Ax - b) < 1e-9
//       - Dual non-negativity: min(y) >= -1e-12
//       - Dual stationarity: ||A^T y + c||_inf < 1e-9
//       - Zero duality gap: |c^T x + b^T y| < 1e-8
inline LpDualVerifyResult verify_lp_strong_duality(const LraInstance& inst,
                                                   const std::vector<double>& x,
                                                   const std::vector<double>& y) {
    LpDualVerifyResult res;
    if (!detail_v4::validate_matrix_ab(inst, res.reason)) {
        return res;
    }
    const std::size_t n = static_cast<std::size_t>(inst.num_vars);
    const std::size_t m = inst.A.size();
    if (inst.c.size() != n) {
        res.reason = "LP objective vector c size mismatch";
        return res;
    }
    for (std::size_t j = 0; j < n; ++j) {
        if (!std::isfinite(inst.c[j])) {
            res.reason = "Non-finite entry in objective vector c";
            return res;
        }
    }
    if (y.size() != m) {
        res.reason = "Dual vector y size mismatch";
        return res;
    }

    auto primal_chk = verify_lra_primal(inst, x, 1e-9);
    res.max_primal_violation = primal_chk.max_violation;
    if (!primal_chk.ok) {
        res.reason = "LP primal check failed: " + primal_chk.reason;
        return res;
    }

    double min_y = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        if (!std::isfinite(y[i])) {
            res.reason = "Non-finite entry in dual vector y";
            return res;
        }
        if (i == 0 || y[i] < min_y) {
            min_y = y[i];
        }
    }
    res.min_y = min_y;
    if (!(min_y >= -1e-12)) {
        res.reason = "LP dual has negative multiplier: min(y) = " + std::to_string(min_y);
        return res;
    }

    double stat_inf = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        double s = inst.c[j];
        for (std::size_t i = 0; i < m; ++i) {
            s += inst.A[i][j] * y[i];
        }
        double a = std::fabs(s);
        if (a > stat_inf) {
            stat_inf = a;
        }
    }
    res.dual_stationarity_inf = stat_inf;
    if (!(stat_inf < 1e-9)) {
        res.reason = "LP dual stationarity violated: ||A^T y + c||_inf = " + std::to_string(stat_inf);
        return res;
    }

    double primal_obj = 0.0;
    for (std::size_t j = 0; j < n; ++j) {
        primal_obj += inst.c[j] * x[j];
    }
    double bTy = 0.0;
    for (std::size_t i = 0; i < m; ++i) {
        bTy += inst.b[i] * y[i];
    }
    double dual_obj = -bTy;
    double gap = std::fabs(primal_obj + bTy);

    res.primal_obj = primal_obj;
    res.dual_obj = dual_obj;
    res.duality_gap = gap;

    if (!(gap < 1e-8)) {
        res.reason = "LP duality gap too large: |c^T x + b^T y| = " + std::to_string(gap);
        return res;
    }

    res.ok = true;
    res.reason = "OK";
    return res;
}

// ============================================================================
// 2. Autonomous Drone Braking-Distance Safety Physics Evaluator
// ============================================================================

struct DroneBrakingSpec {
    uint16_t v_max = 63;            // Max initial speed (integer fixed-point ticks)
    uint16_t a_brake_actual = 4;    // True physical deceleration per tick (>= 1)
    uint16_t a_brake_assumed = 4;   // Controller's assumed deceleration per tick (>= 1)
    uint16_t latency_ticks = 0;     // Sensor/actuator latency before braking engages
    bool latency_compensated = false; // Whether CBF adds latency_ticks * v0 margin
    uint16_t d_wall_max = 4095;     // Maximum wall distance considered
};

struct DroneBrakingEval {
    uint16_t v0 = 0;
    uint16_t d_wall = 0;
    uint32_t d_safe = 0;
    uint32_t d_stop = 0;
    uint32_t ticks_to_stop = 0;
    bool in_domain = false;
    bool in_safe_zone = false;
    bool breached_wall = false;
    std::string reason;
};

// Exact integer discrete-time stopping distance for nominal zero-latency braking
// with deceleration a_brake: at each tick, x += v; v = max(0, v - a_brake).
inline uint32_t drone_nominal_stopping_distance(uint16_t v0, uint16_t a_brake) {
    if (a_brake == 0) return UINT32_MAX;
    uint32_t x = 0;
    uint32_t v = v0;
    while (v > 0) {
        x += v;
        v = (v > a_brake) ? (v - a_brake) : 0U;
    }
    return x;
}

// Independent tick-by-tick physics evaluation of a drone braking trajectory.
inline DroneBrakingEval evaluate_drone_braking(const DroneBrakingSpec& spec,
                                               uint16_t v0,
                                               uint16_t d_wall) {
    DroneBrakingEval ev;
    ev.v0 = v0;
    ev.d_wall = d_wall;

    if (spec.a_brake_actual == 0 || spec.a_brake_assumed == 0) {
        ev.reason = "Invalid deceleration parameter (0)";
        return ev;
    }

    ev.in_domain = (v0 <= spec.v_max) && (d_wall <= spec.d_wall_max);

    // Controller's CBF safe distance threshold.
    uint32_t d_safe = drone_nominal_stopping_distance(v0, spec.a_brake_assumed);
    if (spec.latency_compensated) {
        d_safe += static_cast<uint32_t>(spec.latency_ticks) * static_cast<uint32_t>(v0);
    }
    ev.d_safe = d_safe;
    ev.in_safe_zone = ev.in_domain && (static_cast<uint32_t>(d_wall) >= d_safe);

    // Independent discrete-time physics simulation:
    // 1. Latency ticks: drone coasts at v0 without braking.
    uint32_t x = 0;
    uint32_t v = v0;
    uint32_t ticks = 0;
    for (uint16_t t = 0; t < spec.latency_ticks; ++t) {
        x += v;
        ++ticks;
    }
    // 2. Braking ticks: position advances by v, then velocity drops by a_brake_actual.
    while (v > 0) {
        x += v;
        v = (v > spec.a_brake_actual) ? (v - spec.a_brake_actual) : 0U;
        ++ticks;
    }

    ev.d_stop = x;
    ev.ticks_to_stop = ticks;
    ev.breached_wall = (x > static_cast<uint32_t>(d_wall));
    ev.reason = ev.breached_wall ? "WALL_BREACH" : "SAFE_STOP";
    return ev;
}

// Verifies that a returned counterexample (v0, d_wall) genuinely lies inside
// the controller's declared safe zone AND physically breaches the wall.
inline bool verify_drone_crash_counterexample(const DroneBrakingSpec& spec,
                                              uint16_t v0,
                                              uint16_t d_wall,
                                              DroneBrakingEval* out_eval = nullptr) {
    DroneBrakingEval ev = evaluate_drone_braking(spec, v0, d_wall);
    if (out_eval) *out_eval = ev;
    return ev.in_domain && ev.in_safe_zone && ev.breached_wall;
}

} // namespace northstar::oracle
