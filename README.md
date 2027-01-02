# NorthStar-Verify v10.0.0

A 100% self-contained, zero-false-positive **Certified `LTL` Nested-DFS Büchi Model Checker (`v23`) + Certified Hybrid-Automaton Outward-Rounded Flowpipe Verifier (`v24`, + 4-Core OpenMP 64-Box Refinement) + Unified C ABI v10 (`libnorthstar_verify.so`) & Zero-Dep Python `ctypes` SDK + Certified Polynomial SOS Lyapunov & Control-Barrier Verifier (`v21`) + Certified DTMC Exact `PCTL` & MTTF Reliability Verifier (`v22`) + Certified ReLU Neural-Network Robustness Verifier (`CROWN` + 4-Core OpenMP B&B) + Certified Timed-Automata DBM Real-Time Safety & WCET Verifier + Certified `QF_AUFLIA` Nelson-Oppen (Arrays + UF + LIA) + Certified IEEE-754 Directed-Rounding Interval & Affine Arithmetic + Certified `QF_EUF` Congruence Closure + Certified `QF_LIA` Integer Branch-and-Bound + Certified `QF_NRA` Outward-Rounded Interval Subpaving + Certified `k`-Induction Infinite-Horizon Safety (`t = 0 .. infinity`) + Certified Farkas `QF_LRA` & LP Strong-Duality Simplex + 16-Bit Autonomous Drone CBF + 4-Core Parallel CDCL+DRAT Portfolio + Certified MaxSAT + Raft Consensus BMC + `QF_BV` Bit-Hacks + Railway Interlocking BMC** built in C++20 under the **No Self-Grading Contract**.

## What's New in v10.0.0

1. **Frozen v10 FP64 Oracle (`oracle/ltl_hybrid_oracle.hpp`, locked in `oracle/ORACLE_V10.sha256`):**
   - **Certified `LTL` Büchi Model-Checking Oracle (`v23`):**
     - **SATISFIED (Empty-Büchi proof):** Independently checks that the returned reachable `Kripke × Büchi` product state set covers all initial product states, is closed under all valid transitions, and contains **zero** reachable accepting cycles (verified via an independent iterative Tarjan SCC checker on the certified product graph).
     - **VIOLATED (Lasso counterexample):** Independently replays the exact `(prefix, cycle)` trace on the Kripke structure & Büchi automaton, verifying initiality, every transition legality, cycle closure (`cycle.back() -> cycle.front()`), and at least one accepting Büchi state visited infinitely often.
     - Adversarially rejects incomplete reachable sets, forged `SATISFIED` proofs on buggy models (caught by independent Tarjan SCC), illegal transitions, broken cycle closures, and non-accepting cycles.
   - **Certified Hybrid-Automaton Outward-Rounded Flowpipe Oracle (`v24`):**
     - **SAFE (Flowpipe + Mode-Switch Invariant):** Independently validates outward-rounded (`FE_DOWNWARD` / `FE_UPWARD`) Picard-Lindelöf enclosures (`x_start + [0, dt] * (A*B + b) ⊆ B`) and 2nd-order Taylor-model endpoint enclosures (`M(dt)*x_start + c(dt) + (dt^3/6)*A^2*(A*B + b) ⊆ x_end`) across every time step & discrete mode switch (`guard -> reset -> invariant`), checks strict disjointness from `BAD` regions, AND cross-checks against **1,024** dense RK4 concrete trajectories from corner + Halton initial states (**0% unsoundness**).
     - **UNSAFE (Hybrid Counterexample):** Independently integrates the concrete hybrid trajectory `(FLOW, JUMP)` via fine-step RK4, checks mode invariants & guard satisfaction on every jump, and confirms entry into a `BAD` region.
     - Adversarially rejects unsoundly tight Picard enclosures, unsoundly tight Taylor endpoints, missing mode-switch continuations, and forged concrete counterexamples.
   - Preserves bit-exact `oracle/sat_oracle.hpp` (`ORACLE.sha256`) through `oracle/sos_pctl_oracle.hpp` (`ORACLE_V9.sha256`).
2. **Certified `LTL` Nested-DFS Büchi Model Checker (`solvers/v23_ltl_buchi.hpp`):**
   - Explicit-state `Kripke × Büchi` product construction + Courcoubetis-Vardi-Wolper-Yannakakis Nested-DFS with exact SCC/lasso extraction across **6 real-world reactive protocols** (4 certified `SATISFIED` + 2 buggy protocols certified `VIOLATED` with exact lassos).
3. **Certified Hybrid-Automaton Outward-Rounded Flowpipe Verifier (`solvers/v24_hybrid_flowpipe.hpp`):**
   - Outward-rounded (`-frounding-math`) Picard-Lindelöf + 2nd-order Taylor-model flowpipe reachability with guard-crossing aggregation across **6 cyber-physical hybrid systems** (4 certified `SAFE` with `4,096` RK4 trajectories and `0` unsound + 2 buggy systems certified `UNSAFE` with concrete hybrid counterexamples) + a **4-Core OpenMP 64-box multi-initial-box refinement** benchmark (**64/64 boxes certified**, **2.51x speedup** on 4 cores).
4. **Backwards-Compatible Unified C ABI v10 (`cabi/northstar_verify_cabi.h`, `cabi/northstar_verify_cabi.cpp` -> `lib/libnorthstar_verify.so`) & Python SDK (`python/northstar_verify/__init__.py`):**
   - Preserves 100% backwards compatibility with all v5–v9 symbols and adds `ns_verify_ltl_buchi_bench` and `ns_verify_hybrid_flowpipe_bench`, bumping `ns_verify_version() -> "10.0.0"` and `ns_verify_abi_version() -> 10`.
   - Verified end-to-end by `tests/test_cabi_v5.py` (8/8), `tests/test_cabi_v6.py` (6/6), `tests/test_cabi_v7.py` (6/6), `tests/test_cabi_v8.py` (7/7), `tests/test_cabi_v9.py` (7/7), and `tests/test_cabi_v10.py` (7/7) — **41/41 C ABI + Python SDK checks passed**.
5. **26-Gate Verification & CI Pipeline (`scripts/run_all_gates.sh`) & Zero-CDN Dashboard (`scripts/build_dashboard.py` -> `site/index.html`):**
   - Verifies all 10 frozen oracle SHA-256 locks, compiles with `-Wall -Wextra -Werror -frounding-math` (0 warnings), runs v1–v10 adversarial test suites (including 22 new v10 checks in `tests/test_v10_oracle.cpp`) under ASan + UBSan, builds `lib/libnorthstar_verify.so` & runs v5–v10 Python SDK tests, runs v1–v10 benchmarks, validates all JSON receipts, and rebuilds Zero-CDN `site/index.html`.

## Measured v10.0.0 Verification Results (`results/verify_v10_benchmarks.json`)

- **13 / 13 v10.0.0 certified checks passed (0 failures, 100.0% pass rate; `measured_on_silicon: true`, `gpu_measured: false`)**
- **41 / 41 C ABI + Python SDK E2E checks passed (`test_cabi_v5.py` 8/8 + `v6` 6/6 + `v7` 6/6 + `v8` 7/7 + `v9` 7/7 + `v10` 7/7)**
- **14 / 14 v9.0.0 certified checks passed (0 failures)**
- **13 / 13 v8.0.0 certified checks passed (0 failures)**
- **13 / 13 v7.0.0 certified checks passed (0 failures)**
- **12 / 12 v6.0.0 certified checks passed (0 failures)**
- **9 / 9 v5.0.0 certified checks passed (0 failures)**
- **16 / 16 v4.0.0 certified checks passed (0 failures)**
- **42 / 42 v3.0.0 certified checks passed (0 failures)**
- **45 / 45 v2.0.0 certified checks passed (0 failures)**
- **v1.0.0 4-core SAT/RUP receipt SHA-256 verified (0 failures)**

### Certified `LTL` Nested-DFS Büchi Model Checker (`v23_ltl_buchi.hpp`)
- `LTL-RoundRobin-Arbiter-NoStarvation` (`G(req0 -> F grant0)`): **SATISFIED** — `22` product states, `80` transitions, `7` SCCs, `0.028 ms` (`EMPTY BUCHI + TARJAN SCC OK`)
- `LTL-AI-Campus-PowerFailover-Liveness` (`G(grid_loss -> F backup_online)`): **SATISFIED** — `15` product states, `19` transitions, `7` SCCs, `0.010 ms` (`EMPTY BUCHI + TARJAN SCC OK`)
- `LTL-Cache-MSI-Coherence-Safety` (`G !(mod0 && mod1)`): **SATISFIED** — `6` product states, `42` transitions, `1` SCC, `0.006 ms` (`EMPTY BUCHI + TARJAN SCC OK`)
- `LTL-Mutex-Fairness-Progress` (`GF try -> GF crit`): **SATISFIED** — `13` product states, `30` transitions, `7` SCCs, `0.010 ms` (`EMPTY BUCHI + TARJAN SCC OK`)
- `LTL-Priority-Arbiter-Starvation-Bug` (`G(req0 -> F grant0)`): **VIOLATED** — exact lasso `prefix=10, cycle=1`, `0.012 ms` (`LASSO CERTIFIED`)
- `LTL-Failover-Livelock-Bug` (`G(grid_loss -> F backup_online)`): **VIOLATED** — exact lasso `prefix=2, cycle=3`, `0.005 ms` (`LASSO CERTIFIED`)

### Certified Hybrid-Automaton Outward-Rounded Flowpipe (`v24_hybrid_flowpipe.hpp`)
- `HYB-AI-Rack-Thermostat-Safe` (2-mode `[55°C, 75°C]` hysteresis): **SAFE** — `245` segments, `45` mode switches, `1,024` RK4 trajs (`0` unsound), `4.181 ms` (`FLOWPIPE+1024-RK4 OK`)
- `HYB-BESS-ChargeDischarge-Safe` (3-mode `[20%, 90%]` SoC): **SAFE** — `206` segments, `46` mode switches, `1,024` RK4 trajs (`0` unsound), `3.444 ms` (`FLOWPIPE+1024-RK4 OK`)
- `HYB-ACC-Braking-Cruise-Safe` (2-mode headway `d >= 5m`): **SAFE** — `184` segments, `34` mode switches, `1,024` RK4 trajs (`0` unsound), `2.796 ms` (`FLOWPIPE+1024-RK4 OK`)
- `HYB-Microgrid-Island-Reconnect-Safe` (2-mode `|df| <= 0.5Hz`): **SAFE** — `282` segments, `132` mode switches, `1,024` RK4 trajs (`0` unsound), `4.025 ms` (`FLOWPIPE+1024-RK4 OK`)
- `HYB-Thermostat-Lag-Overheat-Bug`: **UNSAFE** — concrete hybrid counterexample enters `T >= 85°C` at `t = 2.18 s` (`1` mode switch, `0.748 ms`, `COUNTEREXAMPLE OK`)
- `HYB-BESS-Overdischarge-Bug`: **UNSAFE** — concrete hybrid counterexample enters `SoC <= 10%` at `t = 3.42 s` (`1` mode switch, `1.156 ms`, `COUNTEREXAMPLE OK`)
- **4-Core OpenMP 64-Box Multi-Initial-Box Refinement:** **64 / 64 sub-boxes certified** (`15,111` outward-rounded flowpipe segments + combined `init_grid` certified, `1T = 6470.36 ms`, `4T = 2582.77 ms`, **`2.51x` speedup**).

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
- **`oracle/ltl_hybrid_oracle.hpp`** *(frozen in `oracle/ORACLE_V10.sha256`)*: Independent `LTL` Empty-Büchi Tarjan-SCC / Lasso Replay Oracle & Hybrid-Automaton Outward-Rounded Picard/Taylor Flowpipe + 1,024-RK4 Oracle.
- **`cabi/` & `python/`**: Unified C ABI v10 (`lib/libnorthstar_verify.so`) + zero-dependency Python `ctypes` SDK (`python/northstar_verify/__init__.py`).
- **`tests/`**: `oracle/test_oracle.cpp`, `tests/test_drat_and_smt.cpp`, `tests/test_v3_maxsat_consensus.cpp`, `tests/test_v4_farkas_drone.cpp`, `tests/test_v5_nra_kinduction.cpp`, `tests/test_v6_euf_lia.cpp`, `tests/test_v7_oracle.cpp`, `tests/test_v8_oracle.cpp`, `tests/test_v9_oracle.cpp`, `tests/test_v10_oracle.cpp` (22 adversarial & E2E v10 checks), and `tests/test_cabi_v5.py` .. `tests/test_cabi_v10.py` (41 E2E checks).
- **`solvers/`**: `v0_dpll.hpp` .. `v24_hybrid_flowpipe.hpp`.
- **`site/index.html`** *(built by `scripts/build_dashboard.py`)*: Zero-CDN interactive dashboard showcasing v10 + v9 + v8 + v7 + v6 + v5 + v4 + v3 + v2.

## Running All 26 Verification & CI Gates

```bash
./scripts/run_all_gates.sh
```
