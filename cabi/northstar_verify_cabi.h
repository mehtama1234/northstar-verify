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

// Returns the library version string ("9.0.0").
const char* ns_verify_version(void);

// Returns the integer C ABI version (9).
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

// [C ABI v6] Solves and certifies QF_EUF congruence closure over a term table.
// - num_terms: number of terms (IDs 0 .. num_terms - 1).
// - term_symbols: array of length num_terms (NUL-terminated symbol names).
// - term_arg_ids: flattened argument term IDs.
// - term_arg_offsets: array of length (num_terms + 1); term i uses
//                     term_arg_ids[term_arg_offsets[i] .. term_arg_offsets[i + 1] - 1].
// - num_eqs: number of asserted equalities eq_lhs[i] == eq_rhs[i].
// - num_diseqs: number of asserted disequalities diseq_lhs[i] != diseq_rhs[i].
// - If SAT and out_partition != NULL, writes num_terms equivalence class IDs.
// - If UNSAT and out_proof_steps != NULL, writes verified congruence proof step count.
// - out_certified (if non-NULL) is set to 1 iff verified by frozen euf_lia_oracle.
int ns_verify_euf_equiv(int num_terms,
                        const char* const* term_symbols,
                        const int* term_arg_ids,
                        const int* term_arg_offsets,
                        int num_eqs,
                        const int* eq_lhs,
                        const int* eq_rhs,
                        int num_diseqs,
                        const int* diseq_lhs,
                        const int* diseq_rhs,
                        int* out_partition,
                        int* out_certified,
                        uint64_t* out_proof_steps);

// [C ABI v6] Solves and certifies QF_LIA integer feasibility (A x <= b, x in Z^n)
// using certified Branch-and-Bound with Farkas-certified infeasible leaves.
// - A_rowmajor has length (num_constraints * num_vars).
// - b has length num_constraints.
// - If SAT and out_x_int != NULL, writes num_vars integer coordinates.
// - If UNSAT and out_bnb_leaves != NULL, writes Farkas-certified leaf count.
// - If UNSAT and out_bnb_nodes != NULL, writes total B&B proof-tree node count.
// - out_certified (if non-NULL) is set to 1 iff verified by frozen euf_lia_oracle.
int ns_verify_lia_branch_bound(int num_vars,
                               int num_constraints,
                               const double* A_rowmajor,
                               const double* b,
                               int64_t* out_x_int,
                               int* out_certified,
                               uint64_t* out_bnb_leaves,
                               uint64_t* out_bnb_nodes);

// [C ABI v7] Term kind constants for ns_verify_auflia:
#define NS_AUFLIA_INT_VAR    0
#define NS_AUFLIA_INT_CONST  1
#define NS_AUFLIA_ARRAY_VAR  2
#define NS_AUFLIA_UF_APP     3
#define NS_AUFLIA_STORE      4
#define NS_AUFLIA_SELECT     5

// [C ABI v7] Solves and certifies a QF_AUFLIA (Arrays + UF + LIA) instance via
// Nelson-Oppen theory combination & lazy McCarthy instantiation.
// - num_int_vars: number of integer variable indices (0 .. num_int_vars - 1).
// - num_terms: number of terms (IDs 0 .. num_terms - 1).
// - term_kinds[i]: NS_AUFLIA_* kind constant.
// - term_symbols[i]: NUL-terminated symbol name (for ARRAY_VAR / UF_APP; may be "").
// - term_var_or_const[i]: int_var_idx for INT_VAR, const_val for INT_CONST, else 0.
// - term_arg_ids / term_arg_offsets (length num_terms + 1): flattened argument term IDs.
// - eq_lhs / eq_rhs (length num_eqs), diseq_lhs / diseq_rhs (length num_diseqs).
// - LIA rows: sum_k (lia_coeffs[k] * val(lia_term_ids[k])) <= lia_rhs[r]
//   with row r spanning lia_row_offsets[r] .. lia_row_offsets[r + 1] - 1.
// - If SAT and out_term_vals != NULL, writes num_terms integer values.
// - If UNSAT, writes proof_nodes, mccarthy_steps, and farkas_leaves (if non-NULL).
// - out_certified (if non-NULL) is set to 1 iff verified by frozen auflia_fp_oracle.
int ns_verify_auflia(int num_int_vars,
                     int num_terms,
                     const int* term_kinds,
                     const char* const* term_symbols,
                     const int64_t* term_var_or_const,
                     const int* term_arg_ids,
                     const int* term_arg_offsets,
                     int num_eqs,
                     const int* eq_lhs,
                     const int* eq_rhs,
                     int num_diseqs,
                     const int* diseq_lhs,
                     const int* diseq_rhs,
                     int num_lia_rows,
                     const int* lia_term_ids,
                     const int64_t* lia_coeffs,
                     const int* lia_row_offsets,
                     const int64_t* lia_rhs,
                     int64_t* out_term_vals,
                     int* out_certified,
                     uint64_t* out_proof_nodes,
                     uint64_t* out_mccarthy_steps,
                     uint64_t* out_farkas_leaves);

// [C ABI v7] Evaluates and certifies IEEE-754 directed-rounding (FE_DOWNWARD/FE_UPWARD)
// Interval (mode=0) or Affine (mode=1) bounds on one of the 6 safety-critical
// numerical kernels (kernel_id: 0=PID, 1=Biquad, 2=Quaternion, 3=PolyApprox,
// 4=RoboticArm, 5=BatterySoC), with optional OpenMP multi-box B&B refinement.
// - Returns NS_STATUS_UNSAT (0) when certified sound by frozen auflia_fp_oracle,
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments or certification failure.
int ns_verify_fp_kernel_range(int kernel_id,
                              int mode,
                              int split_depth,
                              int num_threads,
                              double* out_lo,
                              double* out_hi,
                              double* out_interval_width,
                              int* out_certified,
                              uint64_t* out_leaves,
                              uint64_t* out_samples);

// [C ABI v8] Certifies ReLU neural-network robustness (CROWN + outward rounding +
// 4-Core OpenMP B&B) on one of the 7 safety-critical MLP controllers
// (bench_id: 0=ACAS-Xu, 1=InvertedPendulum, 2=PowerGridDroop, 3=BatteryThermal,
//  4=DroneGeofence, 5=LaneKeep-BnB, 6=Perturbed-UNSAFE).
// - Returns NS_STATUS_UNSAT (0) for certified SAFE, NS_STATUS_SAT (1) for certified UNSAFE
//   counterexample, or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_nn_crown_bench(int bench_id,
                             int max_bnb_leaves,
                             int num_threads,
                             double* out_ibp_width,
                             double* out_crown_width,
                             double* out_bnb_lo,
                             double* out_tightening_ratio,
                             int* out_certified,
                             uint64_t* out_leaves,
                             uint64_t* out_samples);

// [C ABI v8] Certifies Timed-Automata DBM safety & WCET on one of the 6 real-time
// safety protocols (bench_id: 0=QEC-SAFE, 1=PowerGrid-SAFE, 2=AEB-SAFE,
//  3=Fischer-SAFE, 4=QEC-Slow-UNSAFE, 5=Fischer-Race-UNSAFE).
// - Returns NS_STATUS_UNSAT (0) for certified SAFE DBM inductive invariant,
//   NS_STATUS_SAT (1) for certified UNSAFE exact-rational timed counterexample,
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_timed_automaton_bench(int bench_id,
                                    int* out_certified,
                                    uint64_t* out_invariant_zones,
                                    uint64_t* out_transitions_checked,
                                    uint64_t* out_trace_len,
                                    double* out_counterexample_time);

// [C ABI v8] Certifies a parameterized 2-process Fischer real-time mutual-exclusion
// timed automaton with write bound A and wait bound B (SAFE iff A < B).
// - Returns NS_STATUS_UNSAT (0) for certified SAFE, NS_STATUS_SAT (1) for certified UNSAFE.
int ns_verify_timed_fischer(int64_t bound_a,
                            int64_t bound_b,
                            int* out_certified,
                            uint64_t* out_invariant_zones,
                            uint64_t* out_transitions_checked,
                            uint64_t* out_trace_len,
                            double* out_counterexample_time);

// [C ABI v9] Certifies Polynomial Sum-of-Squares (SOS) Lyapunov stability or Control-Barrier
// forward invariance on one of the 7 nonlinear polynomial control systems
// (bench_id: 0=CubicOscillator, 1=PendulumROA, 2=VanDerPolROA, 3=MicrogridDroop3D,
//  4=AerospacePitchBarrier, 5=CoupledQuarticArm, 6=UnstableNonlinear-REJECTED).
// - Returns NS_STATUS_UNSAT (0) for certified STABLE / BARRIER_SAFE,
//   NS_STATUS_SAT (1) for certified UNSTABLE (Jacobian eigenpair witness),
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_sos_lyapunov_bench(int bench_id,
                                 int* out_certified,
                                 double* out_min_cholesky_pivot,
                                 double* out_max_identity_err,
                                 double* out_unstable_lambda);

// [C ABI v9] Certifies Discrete-Time Markov Chain (DTMC) exact PCTL reachability & MTTF
// on one of the 6 safety-critical infrastructure reliability models
// (bench_id: 0=TMR, 1=AI-Campus-100MW-N11-FiveNines, 2=QEC-Survival,
//  3=RAID6-Scrubbing, 4=Avionics-Dual-FC, 5=AI-Campus-N0-SPOF-SLA-FAIL).
// - Returns NS_STATUS_UNSAT (0) when PCTL SLA is certified SATISFIED (p_hi <= theta),
//   NS_STATUS_SAT (1) when PCTL SLA is certified VIOLATED (p_lo > theta),
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_dtmc_pctl_bench(int bench_id,
                              int* out_certified,
                              double* out_p_lo,
                              double* out_p_hi,
                              double* out_mttf_init,
                              double* out_max_linear_residual);

// [C ABI v10] Certifies LTL Nested-DFS Buchi model checking on one of the 6 reactive
// protocols (bench_id: 0=RoundRobin-Arbiter, 1=AI-Campus-PowerFailover, 2=Cache-MSI-Coherence,
//  3=Mutex-Fairness, 4=Priority-Arbiter-Starvation-Bug, 5=Failover-Livelock-Bug).
// - Returns NS_STATUS_UNSAT (0) when LTL formula is certified SATISFIED (empty Buchi + Tarjan SCC),
//   NS_STATUS_SAT (1) when LTL formula is certified VIOLATED (exact lasso counterexample),
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_ltl_buchi_bench(int bench_id,
                              int* out_certified,
                              uint64_t* out_product_states,
                              uint64_t* out_transitions_checked,
                              uint64_t* out_scc_count,
                              uint64_t* out_lasso_prefix_len,
                              uint64_t* out_lasso_cycle_len);

// [C ABI v10] Certifies Hybrid-Automaton outward-rounded Picard/Taylor flowpipe reachability
// on one of the 6 cyber-physical hybrid systems (bench_id: 0=AI-Rack-Thermostat-Safe,
//  1=BESS-ChargeDischarge-Safe, 2=ACC-Braking-Cruise-Safe, 3=Microgrid-Island-Reconnect-Safe,
//  4=Thermostat-Lag-Overheat-Bug, 5=BESS-Overdischarge-Bug).
// - Returns NS_STATUS_UNSAT (0) for certified SAFE (outward-rounded flowpipe + 1024 RK4 OK),
//   NS_STATUS_SAT (1) for certified UNSAFE (concrete hybrid counterexample),
//   or NS_STATUS_UNKNOWN (-1) on invalid arguments / failure.
int ns_verify_hybrid_flowpipe_bench(int bench_id,
                                    int* out_certified,
                                    uint64_t* out_segments_checked,
                                    uint64_t* out_mode_switches,
                                    uint64_t* out_rk4_trajectories,
                                    uint64_t* out_rk4_unsound,
                                    double* out_bad_time);

#ifdef __cplusplus
}
#endif

#endif // NORTHSTAR_VERIFY_CABI_H
