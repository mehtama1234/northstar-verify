# NorthStar-Verify v6.0.0

A 100% self-contained, zero-false-positive **Certified `QF_EUF` Congruence-Closure Prover + Certified `QF_LIA` Integer Branch-and-Bound Engine + Unified C ABI v6 (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified `QF_NRA` Outward-Rounded Interval Subpaving + Certified `k`-Induction Infinite-Horizon Safety (`t = 0 .. infinity`) + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v6.0.0

1. **Frozen v6 Oracle (`oracle/euf_lia_oracle.hpp`, locked in `oracle/ORACLE_V6.sha256`):**
   - **Certified `QF_EUF` Congruence-Closure Proof & Model Verifier:**
     - *UNSAT*: independently verifies formal equality proof steps (`AXIOM`, `REFL`, `SYMM`, `TRANS`, `CONG`) deriving `lhs == rhs` from ground equalities & uninterpreted function symbols to contradict an asserted disequality `lhs != rhs` (zero false positives, zero forward references).
     - *SAT*: independently verifies every asserted equality, disequality, and function-congruence axiom holds under the returned partition/interpretation.
   - **Certified `QF_LIA` Integer Branch-and-Bound Proof-Tree & Witness Verifier:**
     - *SAT*: verifies integrality (`|x_i - round(x_i)| < 1e-12`) AND primal feasibility `A x <= b` (`max_viol < 1e-9` via frozen `oracle/farkas_oracle.hpp`).
     - *UNSAT*: replays the binary branch-and-bound proof tree verifying every internal node branches cleanly on a valid integer variable `x_j <= left_upper` vs `x_j >= right_lower` with zero gap in `Z` (`right_lower <= left_upper + 1`, zero cycles) and EVERY leaf carries an independent Farkas LP infeasibility certificate verified by frozen `oracle/farkas_oracle.hpp` (`y >= -1e-12`, `||y^T A||_inf < 1e-9`, `y^T b < -1e-7`).
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`), `oracle/drat_checker.hpp` (`ORACLE_V2.sha256`), `oracle/maxsat_oracle.hpp` (`ORACLE_V3.sha256`), `oracle/farkas_oracle.hpp` (`ORACLE_V4.sha256`), and `oracle/nra_kinduction_oracle.hpp` (`ORACLE_V5.sha256`).
2. **Certified `QF_EUF` Congruence Closure Prover with Proof-Forest Explanation Extraction (`solvers/v15_certified_euf.hpp`):**
   - Certifies 6 benchmarks (4 UNSAT hardware register-bypass / compiler CSE-GVN / nested congruence chain / cache tag-alias proofs + 2 SAT counterexample partitions) — **6/6 100% certified by frozen v6 oracle**.
3. **Certified `QF_LIA` Integer Branch-and-Bound Solver (`solvers/v16_certified_lia_bnb.hpp`):**
   - Uses `v10_certified_lra_simplex.hpp` at every node to extract exact Farkas certificates at infeasible leaves, certifying 6 integer feasibility & optimality benchmarks (3 SAT integer points + 3 UNSAT integer-infeasible polytopes where the root LP relaxation IS feasible, requiring real integer branching with 100% Farkas-certified leaves) — **6/6 100% certified by frozen v6 oracle**.
4. **Backwards-Compatible Unified C ABI v6 (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Preserves 100% backwards compatibility with all v5 symbols (`ns_verify_sat_cnf`, `ns_verify_lra_feasibility`, `ns_verify_nra_lyapunov_safe`, `ns_verify_railway_kinduction`) and adds `ns_verify_euf_equiv` and `ns_verify_lia_branch_bound`, bumping `ns_verify_version() -> "6.0.0"` and `ns_verify_abi_version() -> 6`.
   - Verified end-to-end by both `tests/test_cabi_v5.py` (8/8 checks) and `tests/test_cabi_v6.py` (6/6 checks).
5. **17-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`site/index.html`):**
   - Verifies all 6 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror` (0 warnings), runs v1–v6 adversarial test suites (including 21 new v6 checks in `tests/test_v6_euf_lia.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs `tests/test_cabi_v5.py` + `tests/test_cabi_v6.py`, runs v1–v6 benchmarks, and validates all JSON receipts.

## Measured v6.0.0 Verification Results (`results/verify_v6_results.json`)

- **12 / 12 v6.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **14 / 14 C ABI + Python SDK E2E checks passed (`tests/test_cabi_v5.py` 8/8 + `tests/test_cabi_v6.py` 6/6)**
- **9 / 9 v5.0.0 certified checks passed (0 failures)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified `QF_EUF` Congruence Closure (`v15_certified_euf.hpp`)
- `EUF-Pipeline-Register-Bypass-UNSAT`: **UNSAT** — **0.0213 ms**, 6 formal proof steps (`CONG PROOF OK`)
- `EUF-Compiler-CSE-GVN-UNSAT`: **UNSAT** — **0.0230 ms**, 18 formal proof steps (`CONG PROOF OK`)
- `EUF-Diamond-Congruence-Chain-UNSAT`: **UNSAT** — **0.0092 ms**, 8 formal proof steps (`CONG PROOF OK`)
- `EUF-Cache-Coherence-Tag-Alias-UNSAT`: **UNSAT** — **0.0138 ms**, 11 formal proof steps (`CONG PROOF OK`)
- `EUF-Distinct-Branch-Paths-SAT`: **SAT** — **0.0042 ms**, 7 equivalence classes (`PARTITION OK`)
- `EUF-Non-Commutative-ALU-SAT`: **SAT** — **0.0027 ms**, 6 equivalence classes (`PARTITION OK`)

### Certified `QF_LIA` Integer Branch-and-Bound (`v16_certified_lia_bnb.hpp`)
- `LIA-Knapsack-Budget-SAT`: **SAT** — **0.030 ms**, `x = [3, 0, 1]` (`INT WITNESS OK`)
- `LIA-Job-Scheduling-Slots-SAT`: **SAT** — **0.008 ms**, `x = [2, 2, 3]` (`INT WITNESS OK`)
- `LIA-Resource-Allocation-Opt-SAT`: **SAT** — **0.004 ms**, `x = [0, 0, 2, 2]` (`INT WITNESS OK`)
- `LIA-2D-Fractional-Diamond-UNSAT`: **UNSAT** — **0.014 ms**, 4 Farkas-certified leaves, depth 2, `max y^T b = -0.5000` (`B&B FARKAS OK`)
- `LIA-Parity-Diophantine-2x2y-UNSAT`: **UNSAT** — **0.028 ms**, 5 Farkas-certified leaves, depth 4, `max y^T b = -0.4500` (`B&B FARKAS OK`)
- `LIA-3D-Cross-Polytope-Hole-UNSAT`: **UNSAT** — **0.060 ms**, 9 Farkas-certified leaves, depth 5, `max y^T b = -0.4000` (`B&B FARKAS OK`)

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier & Raft Consensus Trace Verifier.
- **`oracle/farkas_oracle.hpp`** *(frozen in `oracle/ORACLE_V4.sha256`)*: Independent `QF_LRA` Primal / Farkas UNSAT / LP Strong-Duality Verifier & Autonomous Drone Braking Physics Evaluator.
- **`oracle/nra_kinduction_oracle.hpp`** *(frozen in `oracle/ORACLE_V5.sha256`)*: Independent `QF_NRA` Outward-Rounded Interval Subpaving / Witness Verifier & `k`-Induction Infinite-Horizon DRAT Verifier.
- **`oracle/euf_lia_oracle.hpp`** *(frozen in `oracle/ORACLE_V6.sha256`)*: Independent `QF_EUF` Congruence-Closure Proof/Model Verifier & `QF_LIA` Integer Branch-and-Bound Proof-Tree/Witness Verifier.
- **`cabi/` & `python/`**: Unified C ABI v6 (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp`, `tests/test_v6_euf_lia.cpp` (21 adversarial & E2E v6 checks), `tests/test_cabi_v5.py`, and `tests/test_cabi_v6.py`.
- **`solvers/`**: `v0_dpll.hpp` .. `v16_certified_lia_bnb.hpp`.
- **`site/index.html`**: Zero-CDN interactive dashboard showcasing v6 + v5 + v4 + v3 + v2.

## Running All 17 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
