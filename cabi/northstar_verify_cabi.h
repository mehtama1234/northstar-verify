#ifndef NORTHSTAR_VERIFY_CABI_H
#define NORTHSTAR_VERIFY_CABI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Return codes for verification functions:
//   NS_STATUS_UNSAT   (0):  Proven UNSAT / Safe (certified by frozen oracle)
//   NS_STATUS_SAT     (1):  Proven SAT / Counterexample found (certified by frozen oracle)
//   NS_STATUS_UNKNOWN (-1): Unknown, timeout, or invalid arguments
#define NS_STATUS_UNSAT   0
#define NS_STATUS_SAT     1
#define NS_STATUS_UNKNOWN (-1)

// Returns the library version string ("5.0.0").
const char* ns_verify_version(void);

// Returns the integer C ABI version (5).
int ns_verify_abi_version(void);

// Solves and certifies a DIMACS CNF instance using CdclV4InprocSolver.
// - clause_offsets has length (num_clauses + 1). Clause i is
//   clause_lits[clause_offsets[i] .. clause_offsets[i + 1] - 1].
// - If SAT and out_model != NULL, writes num_vars entries (0 or 1 for vars 1..num_vars).
// - If UNSAT and out_drat_steps != NULL, writes verified DRAT step count.
// - out_certified (if non-NULL) is set to 1 iff verified by frozen sat_oracle/drat_checker.
int ns_verify_sat_cnf(int num_vars,
                      int num_clauses,
                      const int* clause_lits,
                      const int* clause_offsets,
                      int* out_model,
                      int* out_certified,
                      uint64_t* out_drat_steps);

// Solves and certifies QF_LRA linear feasibility A x <= b using Two-Phase Simplex.
// - A_rowmajor has length (num_constraints * num_vars).
// - b has length num_constraints.
// - If SAT and out_x != NULL, writes num_vars primal coordinates.
// - If UNSAT and out_farkas_y != NULL, writes num_constraints Farkas dual multipliers.
// - out_certified (if non-NULL) is set to 1 iff verified by frozen farkas_oracle.
int ns_verify_lra_feasibility(int num_vars,
                              int num_constraints,
                              const double* A_rowmajor,
                              const double* b,
                              double* out_x,
                              double* out_farkas_y,
                              int* out_certified);

// Certifies nonlinear Damped Pendulum Lyapunov stability V_dot(x, y) < 0 on
// [x_lo, x_hi] x [y_lo, y_hi] using outward-rounded interval branch-and-bound.
// - Returns NS_STATUS_UNSAT (0) if safe everywhere, NS_STATUS_SAT (1) if counterexample found.
// - If UNSAT: populates out_leaf_count and out_max_sup (if non-NULL).
// - If SAT: populates out_witness_xy[0..1] (if non-NULL).
// - out_certified (if non-NULL) is set to 1 iff verified by frozen nra_kinduction_oracle.
int ns_verify_nra_lyapunov_safe(double x_lo,
                                double x_hi,
                                double y_lo,
                                double y_hi,
                                int* out_certified,
                                uint64_t* out_leaf_count,
                                double* out_max_sup,
                                double* out_witness_xy);

// Proves unbounded infinite-horizon safety (t = 0 .. infinity) of the 4-Track
// Railway Interlocking Safe Controller via k-induction (Base DRAT + Step DRAT).
// - Returns NS_STATUS_UNSAT (0) when both Base Case and Inductive Step are UNSAT & certified.
// - Populates out_certified, out_base_drat_steps, out_step_drat_steps (if non-NULL).
int ns_verify_railway_kinduction(int k,
                                 int* out_certified,
                                 uint64_t* out_base_drat_steps,
                                 uint64_t* out_step_drat_steps);

#ifdef __cplusplus
}
#endif

#endif // NORTHSTAR_VERIFY_CABI_H
