# NorthStar-Verify v5.0.0

A 100% self-contained, zero-false-positive **Certified `QF_NRA` Outward-Rounded Interval Subpaving Engine + Certified `k`-Induction Infinite-Horizon Safety Prover (`t = 0 .. infinity`) + Unified C ABI (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v5.0.0

1. **Frozen v5 Oracle (`oracle/nra_kinduction_oracle.hpp`, locked in `oracle/ORACLE_V5.sha256`):**
   - **Certified `QF_NRA` Outward-Rounded Interval Subpaving Verifier:**
     - Implements sound outward-rounded FP64 interval arithmetic (`std::nextafter` outward inflation on `+`, `-`, `*`, `sq`, `pow`, and multivariate polynomials).
     - *UNSAT nonlinear safety certificate (`f(x) < 0` on box `B`)*: replays the binary split-tree subpaving from root box `B`, independently verifying an exact gap-free cover/partition (`right_lo <= left_hi`, zero cycles/dangling children) AND outward-rounded `sup(f(B_i)) < 0` on EVERY leaf `B_i`.
     - *SAT counterexample witness `x* in B`*: directly verifies `x*` lies inside `B` and outward-rounded `inf(f(x*)) > 0`.
   - **Certified `k`-Induction Infinite-Horizon Safety Verifier:**
     - Independently verifies BOTH (1) Base Case `I(s_0) /\ T(0..k-1) /\ Violation(0..k-1)` UNSAT + DRAT proof AND (2) Inductive Step `Safe(0..k-1) /\ T(0..k) /\ Violation(k)` UNSAT + DRAT proof via frozen `oracle/drat_checker.hpp`, mathematically proving safety for **all `t = 0 .. infinity`**.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`), `oracle/drat_checker.hpp` (`ORACLE_V2.sha256`), `oracle/maxsat_oracle.hpp` (`ORACLE_V3.sha256`), and `oracle/farkas_oracle.hpp` (`ORACLE_V4.sha256`).
2. **Certified `QF_NRA` Interval Branch-and-Bound Prover (`solvers/v13_certified_nra_interval.hpp`):**
   - Certifies 6 nonlinear control & physics obligations (4 UNSAT certified subpavings: Damped Pendulum Lyapunov stability `V_dot < 0`, Quadrotor 3D Attitude Barrier, Nonlinear Collision-Avoidance Ring `x^2 + y^2 > R^2`, and Rosenbrock Lower-Bound with 9,404 verified leaves; plus 2 SAT nonlinear counterexamples on unsafe boxes) — **6/6 100% certified**.
3. **Certified `k`-Induction Infinite-Horizon Safety Prover (`solvers/v14_kinduction_infinite.hpp`):**
   - Proves unbounded `t -> infinity` safety (Base Case DRAT + Inductive Step DRAT) for:
     - 4-Track Railway Interlocking Safe Controller (`k = 2`, 7 base + 8 step DRAT steps, 0.17 ms),
     - 2-Phase Traffic / Mutual-Exclusion Arbiter (`k = 2`, 2 base + 6 step DRAT steps, 0.07 ms),
     - 16-Bit Autonomous Drone Geofence Controller (`k = 1`, 1 base + 486 step DRAT steps, 21.08 ms).
4. **Unified C ABI (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Exports `ns_verify_version`, `ns_verify_abi_version`, `ns_verify_sat_cnf`, `ns_verify_lra_feasibility`, `ns_verify_nra_lyapunov_safe`, and `ns_verify_railway_kinduction` compiled with `-O3 -march=native -fopenmp -fPIC -shared -Wall -Wextra -Werror`.
   - Zero-dependency Python `ctypes` SDK verified end-to-end by `tests/test_cabi_v5.py` (8/8 E2E checks passing).
5. **15-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`site/index.html`):**
   - Verifies all 5 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror` (0 warnings), runs v1–v5 adversarial test suites (including 20 new v5 tests in `tests/test_v5_nra_kinduction.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs `tests/test_cabi_v5.py`, runs v1–v5 benchmarks, and validates all JSON receipts.

## Measured v5.0.0 Verification Results (`results/verify_v5_results.json`)

- **9 / 9 v5.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **8 / 8 C ABI + Python SDK E2E checks passed (`tests/test_cabi_v5.py`)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified `QF_NRA` Nonlinear Safety (`v13_certified_nra_interval.hpp`)
- `NRA-Pendulum-Lyapunov-Safe`: **UNSAT** — **0.057 ms**, 23 leaves, `max_sup = -0.002292` (`SUBPAVING OK`)
- `NRA-Quadrotor-Attitude-Barrier-Safe`: **UNSAT** — **0.110 ms**, 56 leaves, `max_sup = -0.000062` (`SUBPAVING OK`)
- `NRA-Collision-Avoidance-Ring-Safe`: **UNSAT** — **0.004 ms**, 1 leaf, `max_sup = -0.500000` (`SUBPAVING OK`)
- `NRA-Rosenbrock-LowerBound-Safe`: **UNSAT** — **24.285 ms**, 9,404 leaves, `max_sup = -0.000004` (`SUBPAVING OK`)
- `NRA-Pendulum-Unsafe-ROA-CE`: **SAT** — **0.110 ms**, `x* = (2.675, 0.0)`, `inf(f(x*)) = +0.689102` (`WITNESS OK`)
- `NRA-Collision-Ring-Breach-CE`: **SAT** — **0.003 ms**, `x* = (0.5, 0.5)`, `inf(f(x*)) = +3.500000` (`WITNESS OK`)

### Certified `k`-Induction Infinite-Horizon Safety (`v14_kinduction_infinite.hpp`)
- `KInd-Railway-4Track-Safe-Infinite`: **UNSAT (`t = 0..inf`)** — `k = 2`, **0.171 ms** (Base: 7 DRAT steps, Step: 8 DRAT steps, `K-IND DRAT OK`)
- `KInd-Traffic-Mutex-Arbiter-Infinite`: **UNSAT (`t = 0..inf`)** — `k = 2`, **0.068 ms** (Base: 2 DRAT steps, Step: 6 DRAT steps, `K-IND DRAT OK`)
- `KInd-Drone-Geofence-16bit-Infinite`: **UNSAT (`t = 0..inf`)** — `k = 1`, **21.084 ms** (Base: 1 DRAT step, Step: 486 DRAT steps, `K-IND DRAT OK`)

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier & Raft Consensus Trace Verifier.
- **`oracle/farkas_oracle.hpp`** *(frozen in `oracle/ORACLE_V4.sha256`)*: Independent `QF_LRA` Primal / Farkas UNSAT / LP Strong-Duality Verifier & Autonomous Drone Braking Physics Evaluator.
- **`oracle/nra_kinduction_oracle.hpp`** *(frozen in `oracle/ORACLE_V5.sha256`)*: Independent `QF_NRA` Outward-Rounded Interval Subpaving / Witness Verifier & `k`-Induction Infinite-Horizon DRAT Verifier.
- **`cabi/` & `python/`**: Unified C ABI (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp` (20 adversarial & E2E v5 tests), and `tests/test_cabi_v5.py`.
- **`solvers/`**: `v0_dpll.hpp` .. `v14_kinduction_infinite.hpp`.
- **`site/index.html`**: Zero-CDN interactive dashboard showcasing v5 + v4 + v3 + v2.

## Running All 15 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
