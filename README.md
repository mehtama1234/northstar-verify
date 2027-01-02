# NorthStar-Verify v9.0.0

A 100% self-contained, zero-false-positive **Certified Polynomial Sum-of-Squares (SOS) Lyapunov & Control-Barrier Verifier (`v21`) + Certified DTMC Exact `PCTL` Probabilistic Model Checker & MTTF Reliability Verifier (`v22`, + 4-Core OpenMP 64-Curve Sweep) + Unified C ABI v9 (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified ReLU Neural-Network Robustness Verifier (`CROWN` + 4-Core OpenMP B&B) + Certified Timed-Automata DBM Real-Time Safety & WCET Verifier + Certified `QF_AUFLIA` Nelson-Oppen (Arrays + UF + LIA) + Certified IEEE-754 Directed-Rounding Interval & Affine Arithmetic + Certified `QF_EUF` Congruence Closure + Certified `QF_LIA` Integer Branch-and-Bound + Certified `QF_NRA` Outward-Rounded Interval Subpaving + Certified `k`-Induction Infinite-Horizon Safety (`t = 0 .. infinity`) + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v9.0.0

1. **Frozen v9 FP64 Oracle (`oracle/sos_pctl_oracle.hpp`, locked in `oracle/ORACLE_V9.sha256`):**
   - **Certified Polynomial SOS Lyapunov / Control-Barrier Oracle (`v21`):**
     - Independently verifies symmetry (`|Q_ij - Q_ji| <= 1e-12`) and strict positive definiteness ($Q \succ 0$) via **outward-rounded (`FE_DOWNWARD` / `FE_UPWARD`) interval Cholesky** (all lower-bound diagonal pivots $L^{\text{lo}}_{ii} > 0$), independently expands $m(x)^T Q m(x)$ and computes the Lie derivative $\dot{V}(x) = \nabla V \cdot f(x)$ (or $\dot{h} + \alpha h$), and checks exact polynomial coefficient identity to `< 1e-11` — proving global/regional asymptotic stability or barrier forward invariance with **zero sampling gaps**.
     - Certifies intentionally unstable systems via exact Jacobian linearization $Df(0)$ eigenpair witnesses ($\lambda > 0$, $\|J v - \lambda v\|_\infty < 10^{-11}$).
     - Adversarially rejects indefinite Gram matrices, asymmetric matrices, polynomial coefficient mismatches, NaNs, and forged instability witnesses.
   - **Certified DTMC Exact `PCTL` Reachability & MTTF Reliability Oracle (`v22`):**
     - Independently verifies stochastic matrix row sums ($\sum_j P_{ij} = 1$ to `< 1e-13`, $P_{ij} \ge 0$), independently verifies both exact linear systems $\|(I - P_T) x - b\|_\infty < 10^{-12}$ and $\|(I - P_T) m - \mathbf{1}\|_\infty < 10^{-12}$ using outward-rounded interval residuals, certifies rigorous interval enclosure `[p_lo, p_hi]` (via exact M-matrix norm bound $\|A^{-1}\|_\infty = \|m\|_\infty$ for unbounded PCTL and outward-rounded binary exponentiation $P^H$ for bounded PCTL), and verifies the `PCTL` threshold query (`P(<> fail) <= theta`).
     - Adversarially rejects non-stochastic rows, negative probabilities, perturbed reachability/MTTF vectors, unsoundly tight bounds, and forged SLA verdicts.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`) through `oracle/nn_timed_oracle.hpp` (`ORACLE_V8.sha256`).
2. **Certified Polynomial SOS Lyapunov & Control-Barrier Verifier (`solvers/v21_sos_lyapunov.hpp`):**
   - Synthesizes exact strictly positive-definite Gram matrices ($Q_V, Q_D \succ 0$) via Gram-nullspace smooth eigenvalue-ascent across **7 nonlinear polynomial control systems** (6 certified STABLE / BARRIER_SAFE + 1 intentionally UNSTABLE system cleanly rejected) with `min_cholesky_pivot = 0.4282` and `max_poly_identity_err = 8.88e-16` (`< 1e-12`).
3. **Certified DTMC Exact `PCTL` Probabilistic Model Checker & MTTF Verifier (`solvers/v22_dtmc_pctl.hpp`):**
   - Partial-pivoting LU + extended-precision (`long double`) iterative refinement + outward-rounded interval enclosure across **6 safety-critical infrastructure reliability models** (including **100 MW AI Campus N-1-1 Power/Cooling Backup** proving **99.9996% >= 99.999% Five-Nines availability**, plus an under-provisioned **N+0 SPOF** campus cleanly failing the `99.999%` SLA) + a **4-Core OpenMP 64-curve parameter sweep** (`64/64` curves certified by the frozen v9 oracle).
4. **Backwards-Compatible Unified C ABI v9 (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Preserves 100% backwards compatibility with all v5–v8 symbols and adds `ns_verify_sos_lyapunov_bench` and `ns_verify_dtmc_pctl_bench`, bumping `ns_verify_version() -> "9.0.0"` and `ns_verify_abi_version() -> 9`.
   - Verified end-to-end by `tests/test_cabi_v5.py` (8/8), `tests/test_cabi_v6.py` (6/6), `tests/test_cabi_v7.py` (6/6), `tests/test_cabi_v8.py` (7/7), and `tests/test_cabi_v9.py` (7/7) — **34/34 C ABI + Python SDK checks passed**.
5. **24-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`scripts/build_dashboard.py` -> `site/index.html`):**
   - Verifies all 9 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror -frounding-math` (0 warnings), runs v1–v9 adversarial test suites (including 20 new v9 checks in `tests/test_v9_oracle.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs v5–v9 Python SDK tests, runs v1–v9 benchmarks, validates all JSON receipts, and rebuilds Zero-CDN `site/index.html`.

## Measured v9.0.0 Verification Results (`results/verify_v9_benchmarks.json`)

- **14 / 14 v9.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **34 / 34 C ABI + Python SDK E2E checks passed (`test_cabi_v5.py` 8/8 + `v6` 6/6 + `v7` 6/6 + `v8` 7/7 + `v9` 7/7)**
- **13 / 13 v8.0.0 certified checks passed (0 failures)**
- **13 / 13 v7.0.0 certified checks passed (0 failures)**
- **12 / 12 v6.0.0 certified checks passed (0 failures)**
- **9 / 9 v5.0.0 certified checks passed (0 failures)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified Polynomial SOS Lyapunov & Control-Barrier (`v21_sos_lyapunov.hpp`)
- `SOS-Cubic-Damped-Oscillator` (2D Global): **STABLE** — `min_piv = 0.7071`, `id_err = 0.00e+00`, `0.039 ms` (`SOS CHOLESKY OK`)
- `SOS-Nonlinear-Pendulum-ROA` (2D S-Proc ROA): **STABLE** — `min_piv = 0.4282`, `id_err = 1.11e-16`, `0.082 ms` (`SOS CHOLESKY OK`)
- `SOS-VanDerPol-Reversed-ROA` (2D S-Proc ROA): **STABLE** — `min_piv = 0.6124`, `id_err = 0.00e+00`, `0.070 ms` (`SOS CHOLESKY OK`)
- `SOS-Microgrid-Droop-Stabilizer` (3D Global): **STABLE** — `min_piv = 0.7071`, `id_err = 0.00e+00`, `0.095 ms` (`SOS CHOLESKY OK`)
- `SOS-Aerospace-PitchRate-Barrier` (2D CBF): **BARRIER_SAFE** — `min_piv = 0.7071`, `id_err = 8.88e-16`, `0.036 ms` (`SOS CHOLESKY OK`)
- `SOS-Coupled-Quartic-Robotic-Arm` (2D Coupled): **STABLE** — `min_piv = 0.9682`, `id_err = 4.44e-16`, `0.082 ms` (`SOS CHOLESKY OK`)
- `SOS-Unstable-Nonlinear-REJECTED` (2D Unstable): **UNSTABLE** — `lambda = 1.0000`, `eig_res = 0.00e+00`, `0.012 ms` (`EIGENPAIR OK`)

### Certified DTMC Exact `PCTL` & MTTF Reliability (`v22_dtmc_pctl.hpp`)
- `DTMC-TMR-Triple-Modular-Redundancy`: **SATISFIED** — `P_hi = 6.177e-05`, **99.9938%** reliability, MTTF `52.8 weeks` (`PCTL+MTTF OK`)
- `DTMC-AI-Campus-100MW-N11-FiveNines`: **SATISFIED** — `P_hi = 3.873e-06`, **99.9996%** (`>= 99.999%` Five-Nines!) availability, MTTF `52.4 weeks` (`PCTL+MTTF OK`)
- `DTMC-QEC-Logical-Qubit-Survival` (`H=10` cycles): **SATISFIED** — `P_hi = 1.089e-02`, **98.9113%** survival, MTTF `824.5 cycles` (`PCTL+MTTF OK`)
- `DTMC-RAID6-Storage-Scrubbing`: **SATISFIED** — `P_hi = 2.308e-06`, **99.9998%** 5-year durability, MTTF `60.3 months` (`PCTL+MTTF OK`)
- `DTMC-Avionics-Dual-Flight-Computer` (`H=100` flights): **SATISFIED** — `P_hi = 1.715e-05`, **99.9983%** reliability, MTTF `101.1 flights` (`PCTL+MTTF OK`)
- `DTMC-AI-Campus-N0-SPOF-SLA-FAIL`: **VIOLATED** — `P_hi = 1.349e-01`, **86.5052%** availability (fails 99.999% SLA cleanly; `PCTL+MTTF OK`)
- **4-Core OpenMP 64-Curve Parameter Sweep:** **64 / 64 curves certified** (`20 SATISFIED`, `44 VIOLATED`, `1T = 5.87 ms`, `4T = 4.87 ms`, `1.20x` speedup).

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier & Raft Consensus Trace Verifier.
- **`oracle/farkas_oracle.hpp`** *(frozen in `oracle/ORACLE_V4.sha256`)*: Independent `QF_LRA` Primal / Farkas UNSAT / LP Strong-Duality Verifier & Autonomous Drone Braking Physics Evaluator.
- **`oracle/nra_kinduction_oracle.hpp`** *(frozen in `oracle/ORACLE_V5.sha256`)*: Independent `QF_NRA` Outward-Rounded Interval Subpaving / Witness Verifier & `k`-Induction Infinite-Horizon DRAT Verifier.
- **`oracle/euf_lia_oracle.hpp`** *(frozen in `oracle/ORACLE_V6.sha256`)*: Independent `QF_EUF` Congruence-Closure Proof/Model Verifier & `QF_LIA` Integer Branch-and-Bound Proof-Tree/Witness Verifier.
- **`oracle/auflia_fp_oracle.hpp`** *(frozen in `oracle/ORACLE_V7.sha256`)*: Independent `QF_AUFLIA` (Arrays + UF + LIA) Model/Proof-Tree Verifier & IEEE-754 Directed-Rounding Interval/Affine Soundness Oracle.
- **`oracle/nn_timed_oracle.hpp`** *(frozen in `oracle/ORACLE_V8.sha256`)*: Independent ReLU NN CROWN+B&B+PGD Robustness Oracle & Timed-Automata DBM Inductive-Invariant / Exact-Rational Trace Oracle.
- **`oracle/sos_pctl_oracle.hpp`** *(frozen in `oracle/ORACLE_V9.sha256`)*: Independent Outward-Rounded Interval Cholesky Polynomial SOS Lyapunov/CBF Oracle & DTMC Exact `PCTL` Reachability / MTTF Oracle.
- **`cabi/` & `python/`**: Unified C ABI v9 (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp`, `tests/test_v6_euf_lia.cpp`, `tests/test_v7_oracle.cpp`, `tests/test_v8_oracle.cpp`, `tests/test_v9_oracle.cpp` (20 adversarial & E2E v9 checks), and `tests/test_cabi_v5.py` .. `tests/test_cabi_v9.py` (34 E2E checks).
- **`solvers/`**: `v0_dpll.hpp` .. `v22_dtmc_pctl.hpp`.
- **`site/index.html`** *(built by `scripts/build_dashboard.py`)*: Zero-CDN interactive dashboard showcasing v9 + v8 + v7 + v6 + v5 + v4 + v3 + v2.

## Running All 24 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
