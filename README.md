# NorthStar-Verify v8.0.0

A 100% self-contained, zero-false-positive **Certified ReLU Neural-Network Robustness Verifier (`CROWN` + 4-Core OpenMP Branch-and-Bound) + Certified Timed-Automata DBM Real-Time Safety & WCET Verifier + Unified C ABI v8 (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified `QF_AUFLIA` Nelson-Oppen (Arrays + UF + LIA) + Certified IEEE-754 Directed-Rounding Interval & Affine Arithmetic + Certified `QF_EUF` Congruence Closure + Certified `QF_LIA` Integer Branch-and-Bound + Certified `QF_NRA` Outward-Rounded Interval Subpaving + Certified `k`-Induction Infinite-Horizon Safety (`t = 0 .. infinity`) + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v8.0.0

1. **Frozen v8 Oracle (`oracle/nn_timed_oracle.hpp`, locked in `oracle/ORACLE_V8.sha256`):**
   - **Certified Neural-Network Robustness Oracle (`v19`):**
     - *SAFE*: independently verifies gap-free B&B proof trees, outward-rounded (`FE_DOWNWARD` / `FE_UPWARD`) layer-by-layer CROWN pre-activation bounds and ReLU triangle-relaxation slopes/intercepts on `[l, u]`, AND cross-checks against `2,048+` adversarial corner, Halton, and Projected Gradient Descent (PGD) input samples to confirm `0%` unsoundness (`y_min_cert <= y(x)`). Adversarially rejects forged overly-tight bounds, unsound triangle relaxations, and coverage gaps.
     - *UNSAFE*: independently evaluates the exact ReLU MLP on the witness `x*` inside the `L_inf` ball `||x* - x0||_inf <= eps` and confirms `c^T f(x*) < threshold`.
   - **Certified Timed-Automata DBM Safety & WCET Oracle (`v20`):**
     - *SAFE*: independently verifies that the returned set of canonical Difference-Bound Matrix (DBM) zones is non-empty, canonical, BAD-free, covers the initial state, and is closed under time elapse (`up`), guards, clock resets, and location invariants (proving infinite-horizon safety).
     - *UNSAFE*: replays the exact rational timed trace `(delay_num / delay_den, edge_idx)` with `__int128` arithmetic (zero clock drift), verifying every invariant, guard, reset, and target transition until reaching a `BAD` location.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`), `oracle/drat_checker.hpp` (`ORACLE_V2.sha256`), `oracle/maxsat_oracle.hpp` (`ORACLE_V3.sha256`), `oracle/farkas_oracle.hpp` (`ORACLE_V4.sha256`), `oracle/nra_kinduction_oracle.hpp` (`ORACLE_V5.sha256`), `oracle/euf_lia_oracle.hpp` (`ORACLE_V6.sha256`), and `oracle/auflia_fp_oracle.hpp` (`ORACLE_V7.sha256`).
2. **Certified ReLU Neural-Network Robustness Verifier (`solvers/v19_nn_crown_verify.hpp`):**
   - Outward-rounded backward `CROWN` linear relaxation (`-frounding-math`) + 4-core OpenMP parallel Branch-and-Bound refinement across **7 realistic safety-critical MLP controllers** (6 SAFE including a multi-leaf B&B-refined lane-keeping controller + 1 intentionally UNSAFE perturbed controller with exact counterexample) — achieving **3.72x geomean CROWN tightening** (**4.03x geomean B&B tightening**, up to **8.99x** tighter vs naive IBP) with **0% unsoundness**.
3. **Certified Timed-Automata DBM Safety & WCET Verifier (`solvers/v20_timed_automata_dbm.hpp`):**
   - Canonical Floyd-Warshall DBM zone engine (exact strict `<` vs non-strict `<=` bounds) with forward zone reachability, inductive-invariant zone extraction, and shortest exact-rational timed counterexample synthesis across **6 real-time safety protocols** (4 SAFE + 2 UNSAFE).
4. **Backwards-Compatible Unified C ABI v8 (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Preserves 100% backwards compatibility with all v5–v7 symbols and adds `ns_verify_nn_crown_bench`, `ns_verify_timed_automaton_bench`, and `ns_verify_timed_fischer`, bumping `ns_verify_version() -> "8.0.0"` and `ns_verify_abi_version() -> 8`.
   - Verified end-to-end by `tests/test_cabi_v5.py` (8/8), `tests/test_cabi_v6.py` (6/6), `tests/test_cabi_v7.py` (6/6), and `tests/test_cabi_v8.py` (7/7) — **27/27 C ABI + Python SDK checks passed**.
5. **22-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`scripts/build_dashboard.py` -> `site/index.html`):**
   - Verifies all 8 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror -frounding-math` (0 warnings), runs v1–v8 adversarial test suites (including 22 new v8 checks in `tests/test_v8_oracle.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs v5+v6+v7+v8 Python SDK tests, runs v1–v8 benchmarks, validates all JSON receipts, and rebuilds Zero-CDN `site/index.html`.

## Measured v8.0.0 Verification Results (`results/verify_v8_benchmarks.json`)

- **13 / 13 v8.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **27 / 27 C ABI + Python SDK E2E checks passed (`test_cabi_v5.py` 8/8 + `test_cabi_v6.py` 6/6 + `test_cabi_v7.py` 6/6 + `test_cabi_v8.py` 7/7)**
- **13 / 13 v7.0.0 certified checks passed (0 failures)**
- **12 / 12 v6.0.0 certified checks passed (0 failures)**
- **9 / 9 v5.0.0 certified checks passed (0 failures)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified ReLU Neural-Network CROWN + 4T OpenMP B&B (`v19_nn_crown_verify.hpp`)
- `NN-ACAS-Xu-Collision-Avoidance`: **SAFE** — IBP `3.460` -> CROWN `0.397` (**8.72x** tighter), 1 leaf, 2,048 samples (`CROWN+PGD OK`)
- `NN-Inverted-Pendulum-Stabilizer`: **SAFE** — IBP `1.975` -> CROWN `1.178` (**1.68x** tighter), 1 leaf, 2,048 samples (`CROWN+PGD OK`)
- `NN-PowerGrid-Frequency-Droop`: **SAFE** — IBP `2.787` -> CROWN `1.019` (**2.73x** tighter), 1 leaf, 2,048 samples (`CROWN+PGD OK`)
- `NN-Battery-Thermal-Guard`: **SAFE** — IBP `2.291` -> CROWN `0.651` (**3.52x** tighter), 1 leaf, 2,048 samples (`CROWN+PGD OK`)
- `NN-Drone-Geofence-Controller`: **SAFE** — IBP `6.130` -> CROWN `0.681` (**8.99x** tighter), 1 leaf, 2,048 samples (`CROWN+PGD OK`)
- `NN-LaneKeep-BnB-Refined`: **SAFE** — IBP `8.491` -> CROWN `4.049` (**2.10x** single-box, **3.41x** 4T B&B), **20 B&B leaves**, 2,048 samples (`CROWN+PGD OK`)
- `NN-Perturbed-Controller-UNSAFE`: **UNSAFE** — IBP `41.842` -> CROWN `13.539` (**3.09x** tighter), exact counterexample certified (`COUNTEREX OK`)
- **Geomean CROWN Tightening: `3.72x` | Geomean 4T B&B Tightening: `4.03x` | Unsoundness: `0%`**

### Certified Timed-Automata DBM Safety & WCET (`v20_timed_automata_dbm.hpp`)
- `TA-QEC-Microsecond-Decoder-SAFE`: **SAFE** — **0.023 ms**, 5 invariant zones, 5 transitions checked (`DBM INVARIANT OK`)
- `TA-PowerGrid-Protection-Relay-SAFE`: **SAFE** — **0.013 ms**, 5 invariant zones, 5 transitions checked (`DBM INVARIANT OK`)
- `TA-AEB-Emergency-Braking-Watchdog-SAFE`: **SAFE** — **4.072 ms**, 5 invariant zones, 5 transitions checked (`DBM INVARIANT OK`)
- `TA-Fischer-Mutual-Exclusion-SAFE` (`A=2 < B=4`): **SAFE** — **0.096 ms**, **27 invariant zones**, **48 transitions checked** (`DBM INVARIANT OK`)
- `TA-QEC-Slow-Decoder-Bug-UNSAFE`: **UNSAFE** — **0.027 ms**, **4-step exact rational trace**, `t = 11.00 us` (`RATIONAL TRACE OK`)
- `TA-Fischer-Race-Condition-Bug-UNSAFE` (`A=4 > B=2`): **UNSAFE** — **0.039 ms**, **6-step exact rational trace**, `t = 4.00 ms` (`RATIONAL TRACE OK`)

## Architecture

- **`oracle/sat_oracle.hpp`** *(frozen in `oracle/ORACLE.sha256`)*: Independent SAT model checker & RUP UNSAT proof checker.
- **`oracle/drat_checker.hpp`** *(frozen in `oracle/ORACLE_V2.sha256`)*: Independent DRAT (RUP + RAT + `d` deletions) UNSAT proof checker.
- **`oracle/maxsat_oracle.hpp`** *(frozen in `oracle/ORACLE_V3.sha256`)*: Independent Weighted Partial MaxSAT Optimality Verifier & Raft Consensus Trace Verifier.
- **`oracle/farkas_oracle.hpp`** *(frozen in `oracle/ORACLE_V4.sha256`)*: Independent `QF_LRA` Primal / Farkas UNSAT / LP Strong-Duality Verifier & Autonomous Drone Braking Physics Evaluator.
- **`oracle/nra_kinduction_oracle.hpp`** *(frozen in `oracle/ORACLE_V5.sha256`)*: Independent `QF_NRA` Outward-Rounded Interval Subpaving / Witness Verifier & `k`-Induction Infinite-Horizon DRAT Verifier.
- **`oracle/euf_lia_oracle.hpp`** *(frozen in `oracle/ORACLE_V6.sha256`)*: Independent `QF_EUF` Congruence-Closure Proof/Model Verifier & `QF_LIA` Integer Branch-and-Bound Proof-Tree/Witness Verifier.
- **`oracle/auflia_fp_oracle.hpp`** *(frozen in `oracle/ORACLE_V7.sha256`)*: Independent `QF_AUFLIA` (Arrays + UF + LIA) Model/Proof-Tree Verifier & IEEE-754 Directed-Rounding Interval/Affine Soundness Oracle.
- **`oracle/nn_timed_oracle.hpp`** *(frozen in `oracle/ORACLE_V8.sha256`)*: Independent ReLU NN CROWN+B&B+PGD Robustness Oracle & Timed-Automata DBM Inductive-Invariant / Exact-Rational Trace Oracle.
- **`cabi/` & `python/`**: Unified C ABI v8 (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp`, `tests/test_v6_euf_lia.cpp`, `tests/test_v7_oracle.cpp`, `tests/test_v8_oracle.cpp` (22 adversarial & E2E v8 checks), `tests/test_cabi_v5.py`, `tests/test_cabi_v6.py`, `tests/test_cabi_v7.py`, and `tests/test_cabi_v8.py`.
- **`solvers/`**: `v0_dpll.hpp` .. `v20_timed_automata_dbm.hpp`.
- **`site/index.html`** *(built by `scripts/build_dashboard.py`)*: Zero-CDN interactive dashboard showcasing v8 + v7 + v6 + v5 + v4 + v3 + v2.

## Running All 22 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
