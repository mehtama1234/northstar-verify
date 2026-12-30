# NorthStar-Verify v7.0.0

A 100% self-contained, zero-false-positive **Certified `QF_AUFLIA` Nelson-Oppen Theory-Combination Solver (Arrays + UF + LIA) + Certified IEEE-754 Directed-Rounding Interval & Affine Arithmetic Range Analyzer (4-Core OpenMP B&B) + Unified C ABI v7 (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified `QF_EUF` Congruence Closure + Certified `QF_LIA` Integer Branch-and-Bound + Certified `QF_NRA` Outward-Rounded Interval Subpaving + Certified `k`-Induction Infinite-Horizon Safety (`t = 0 .. infinity`) + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v7.0.0

1. **Frozen v7 Oracle (`oracle/auflia_fp_oracle.hpp`, locked in `oracle/ORACLE_V7.sha256`):**
   - **Certified `QF_AUFLIA` Oracle (`v17`):**
     - *SAT*: independently verifies exact McCarthy array semantics `select(store(a, i, v), j) == (i == j ? v : select(a, j))`, extensional array equalities/disequalities, UF congruence `x == y => f(x) == f(y)`, and exact `__int128` linear integer inequalities.
     - *UNSAT*: independently replays the Nelson-Oppen trichotomy proof tree (`t1 < t2 | t1 == t2 | t1 > t2`, zero gap in `Z`, zero cycles), every EUF/McCarthy derivation step (`AXIOM_EQ`, `ASSUMED_EQ`, `REFL`, `SYMM`, `TRANS`, `CONG`, `MCCARTHY_ROW1`, `MCCARTHY_ROW2`), every EUF contradiction leaf, and every LIA refutation leaf via frozen `oracle/euf_lia_oracle.hpp` + `oracle/farkas_oracle.hpp`.
   - **Certified IEEE-754 Directed-Rounding Interval & Affine Soundness Oracle (`v18`):**
     - Independently verifies gap-free subpaving covers, hardware directed-rounding (`FE_DOWNWARD` / `FE_UPWARD`) interval and affine soundness bounds on every leaf box (including IEEE-754 FP64 roundoff bounds), AND 2,048+ adversarial corner + interior + Halton exact FP64 evaluations with zero unsound under-approximations.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`), `oracle/drat_checker.hpp` (`ORACLE_V2.sha256`), `oracle/maxsat_oracle.hpp` (`ORACLE_V3.sha256`), `oracle/farkas_oracle.hpp` (`ORACLE_V4.sha256`), `oracle/nra_kinduction_oracle.hpp` (`ORACLE_V5.sha256`), and `oracle/euf_lia_oracle.hpp` (`ORACLE_V6.sha256`).
2. **Certified `QF_AUFLIA` Nelson-Oppen Theory-Combination Solver (`solvers/v17_qf_auflia.hpp`):**
   - Combines McCarthy array axioms (`store`/`select`), `QF_EUF` congruence closure, and `QF_LIA` Farkas Branch-and-Bound (`v16`) via trichotomy splitting and lazy McCarthy instantiation, certifying **7 / 7 realistic verification benchmarks** (5 UNSAT + 2 SAT) against the frozen v7 oracle.
3. **Certified IEEE-754 Directed-Rounding Interval & Affine Arithmetic Analyzer (`solvers/v18_fp_interval_affine.hpp`):**
   - Hardware `fesetround(FE_DOWNWARD)` / `fesetround(FE_UPWARD)` Interval & Affine Arithmetic eliminating dependency wrapping, plus 4-core OpenMP multi-box B&B refinement across **6 safety-critical numerical kernels** — achieving **15.73x geomean tighter single-box bounds** and **61.81x geomean tighter 4-core B&B bounds** with **0% unsoundness** certified by the frozen v7 oracle.
4. **Backwards-Compatible Unified C ABI v7 (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Preserves 100% backwards compatibility with all v5–v6 symbols and adds `ns_verify_auflia` and `ns_verify_fp_kernel_range`, bumping `ns_verify_version() -> "7.0.0"` and `ns_verify_abi_version() -> 7`.
   - Verified end-to-end by `tests/test_cabi_v5.py` (8/8), `tests/test_cabi_v6.py` (6/6), and `tests/test_cabi_v7.py` (6/6) — **20/20 C ABI + Python SDK checks passed**.
5. **20-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`scripts/build_dashboard.py` -> `site/index.html`):**
   - Verifies all 7 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror -frounding-math` (0 warnings), runs v1–v7 adversarial test suites (including 17 new v7 checks in `tests/test_v7_oracle.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs v5+v6+v7 Python SDK tests, runs v1–v7 benchmarks, validates all JSON receipts, and rebuilds Zero-CDN `site/index.html`.

## Measured v7.0.0 Verification Results (`results/verify_v7_benchmarks.json`)

- **13 / 13 v7.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **20 / 20 C ABI + Python SDK E2E checks passed (`test_cabi_v5.py` 8/8 + `test_cabi_v6.py` 6/6 + `test_cabi_v7.py` 6/6)**
- **12 / 12 v6.0.0 certified checks passed (0 failures)**
- **9 / 9 v5.0.0 certified checks passed (0 failures)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified `QF_AUFLIA` Nelson-Oppen (`v17_qf_auflia.hpp`)
- `AUFLIA-Swap-Invariant-UNSAT`: **UNSAT** — **0.104 ms**, 10 proof nodes, 13 McCarthy ROW steps (`MCCARTHY+FARKAS OK`)
- `AUFLIA-RingBuffer-Alias-UNSAT`: **UNSAT** — **0.034 ms**, 4 proof nodes, 1 McCarthy ROW step, 3 Farkas leaves (`MCCARTHY+FARKAS OK`)
- `AUFLIA-Store-Load-UF-Congruence-UNSAT`: **UNSAT** — **0.056 ms**, 10 proof nodes, 3 McCarthy ROW steps, 4 Farkas leaves (`MCCARTHY+FARKAS OK`)
- `AUFLIA-Buffer-Bounds-NonInterference-UNSAT`: **UNSAT** — **0.038 ms**, 4 proof nodes, 3 McCarthy ROW steps, 3 Farkas leaves (`MCCARTHY+FARKAS OK`)
- `AUFLIA-StateMachine-Parity-UNSAT`: **UNSAT** — **0.256 ms**, 4 proof nodes, 3 McCarthy ROW steps, 7 Farkas leaves (`MCCARTHY+FARKAS OK`)
- `AUFLIA-RingBuffer-Overwrite-SAT`: **SAT** — **0.082 ms**, 9 terms (`ARRAY+UF MODEL OK`)
- `AUFLIA-Memory-Alias-Bug-SAT`: **SAT** — **0.036 ms**, 7 terms (`ARRAY+UF MODEL OK`)

### Certified IEEE-754 Directed-Rounding Interval vs Affine + 4T OpenMP B&B (`v18_fp_interval_affine.hpp`)
- `FP-PID-Controller-Saturation`: Interval width `10.0000` -> Affine `1.2000` (**8.33x** tighter), 4T OpenMP **1.37x** (`DIR-ROUND OK`)
- `FP-Biquad-IIR-Filter-Stability`: Interval width `9.5780` -> Affine `0.3780` (**25.34x** tighter), 4T OpenMP **1.07x** (`DIR-ROUND OK`)
- `FP-Aerospace-Quaternion-Norm`: Interval width `0.4800` -> Affine `0.0192` (**25.00x** tighter), 4T OpenMP **1.80x** (`DIR-ROUND OK`)
- `FP-Polynomial-Approx-Error`: Interval width `1.6002` -> Affine `0.1813` (**8.82x** single-box, **9408.84x** 4T B&B), 4T OpenMP **1.18x** (`DIR-ROUND OK`)
- `FP-Robotic-Arm-Forward-Kinematics`: Interval width `0.9795` -> Affine `0.1860` (**5.27x** single-box, **15.58x** 4T B&B), 4T OpenMP **1.42x** (`DIR-ROUND OK`)
- `FP-Battery-SoC-Estimator`: Interval width `3.0825` -> Affine `0.0500` (**61.65x** single-box, **72.53x** 4T B&B), 4T OpenMP **1.64x** (`DIR-ROUND OK`)
- **Geomean Affine Tightening: `15.73x` | Geomean 4T B&B Tightening: `61.81x` | Geomean 4T OpenMP Speedup: `1.39x`**

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier & Raft Consensus Trace Verifier.
- **`oracle/farkas_oracle.hpp`** *(frozen in `oracle/ORACLE_V4.sha256`)*: Independent `QF_LRA` Primal / Farkas UNSAT / LP Strong-Duality Verifier & Autonomous Drone Braking Physics Evaluator.
- **`oracle/nra_kinduction_oracle.hpp`** *(frozen in `oracle/ORACLE_V5.sha256`)*: Independent `QF_NRA` Outward-Rounded Interval Subpaving / Witness Verifier & `k`-Induction Infinite-Horizon DRAT Verifier.
- **`oracle/euf_lia_oracle.hpp`** *(frozen in `oracle/ORACLE_V6.sha256`)*: Independent `QF_EUF` Congruence-Closure Proof/Model Verifier & `QF_LIA` Integer Branch-and-Bound Proof-Tree/Witness Verifier.
- **`oracle/auflia_fp_oracle.hpp`** *(frozen in `oracle/ORACLE_V7.sha256`)*: Independent `QF_AUFLIA` (Arrays + UF + LIA) Model/Proof-Tree Verifier & IEEE-754 Directed-Rounding Interval/Affine Soundness Oracle.
- **`cabi/` & `python/`**: Unified C ABI v7 (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp`, `tests/test_v6_euf_lia.cpp`, `tests/test_v7_oracle.cpp` (17 adversarial & E2E v7 checks), `tests/test_cabi_v5.py`, `tests/test_cabi_v6.py`, and `tests/test_cabi_v7.py`.
- **`solvers/`**: `v0_dpll.hpp` .. `v18_fp_interval_affine.hpp`.
- **`site/index.html`** *(built by `scripts/build_dashboard.py`)*: Zero-CDN interactive dashboard showcasing v7 + v6 + v5 + v4 + v3 + v2.

## Running All 20 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
