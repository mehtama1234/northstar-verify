#!/usr/bin/env python3
"""End-to-end verification tests for NorthStar-Verify v10.0.0 C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import NorthStarVerify


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI v10 checks
    ver = ns.version()
    abi = ns.abi_version()
    assert ver == "10.0.0", f"Expected version 10.0.0, got {ver!r}"
    assert abi == 10, f"Expected ABI version 10, got {abi}"
    print(f"  [PASS] C ABI v10 version={ver}, abi={abi}")

    # 2. v23 LTL Round-Robin Arbiter No-Starvation (SATISFIED) & AI Campus Failover Liveness (SATISFIED)
    rr = ns.verify_ltl_buchi_bench(bench_id=0)
    fo = ns.verify_ltl_buchi_bench(bench_id=1)
    assert rr["verdict"] == "SATISFIED" and rr["certified"] is True and rr["scc_count"] > 0
    assert fo["verdict"] == "SATISFIED" and fo["certified"] is True and fo["scc_count"] > 0
    print(
        f"  [PASS] C ABI v10 LTL Round-Robin (states={rr['product_states']}, sccs={rr['scc_count']}) & "
        f"AI-Campus Failover (states={fo['product_states']}) SATISFIED certified"
    )

    # 3. v23 LTL Cache MSI Coherence Safety & Mutex Fairness Progress (SATISFIED)
    msi = ns.verify_ltl_buchi_bench(bench_id=2)
    mtx = ns.verify_ltl_buchi_bench(bench_id=3)
    assert msi["verdict"] == "SATISFIED" and msi["certified"] is True
    assert mtx["verdict"] == "SATISFIED" and mtx["certified"] is True
    print(
        f"  [PASS] C ABI v10 LTL Cache-MSI (states={msi['product_states']}) & "
        f"Mutex-Fairness (states={mtx['product_states']}) SATISFIED certified"
    )

    # 4. v23 LTL Priority-Arbiter Starvation Bug & Failover Livelock Bug (VIOLATED — exact lassos!)
    prio = ns.verify_ltl_buchi_bench(bench_id=4)
    live = ns.verify_ltl_buchi_bench(bench_id=5)
    assert prio["verdict"] == "VIOLATED" and prio["certified"] is True and prio["lasso_cycle_len"] >= 1
    assert live["verdict"] == "VIOLATED" and live["certified"] is True and live["lasso_cycle_len"] >= 1
    print(
        f"  [PASS] C ABI v10 LTL Priority-Arbiter (lasso={prio['lasso_prefix_len']}+{prio['lasso_cycle_len']}) & "
        f"Failover-Livelock (lasso={live['lasso_prefix_len']}+{live['lasso_cycle_len']}) VIOLATED certified"
    )

    # 5. v24 Hybrid AI-Rack Thermostat & BESS Charge/Discharge (SAFE, 1,024 RK4 trajectories, 0% unsound)
    therm = ns.verify_hybrid_flowpipe_bench(bench_id=0)
    bess = ns.verify_hybrid_flowpipe_bench(bench_id=1)
    assert therm["status"] == "SAFE" and therm["certified"] is True
    assert therm["rk4_trajectories"] >= 1024 and therm["rk4_unsound"] == 0 and therm["mode_switches"] >= 1
    assert bess["status"] == "SAFE" and bess["certified"] is True
    assert bess["rk4_trajectories"] >= 1024 and bess["rk4_unsound"] == 0 and bess["mode_switches"] >= 1
    print(
        f"  [PASS] C ABI v10 Hybrid AI-Rack Thermostat (segs={therm['segments_checked']}, sw={therm['mode_switches']}) & "
        f"BESS (segs={bess['segments_checked']}, sw={bess['mode_switches']}) SAFE certified"
    )

    # 6. v24 Hybrid Thermostat-Lag Overheat Bug & BESS Overdischarge Bug (UNSAFE — concrete hybrid counterexamples)
    tbug = ns.verify_hybrid_flowpipe_bench(bench_id=4)
    bbug = ns.verify_hybrid_flowpipe_bench(bench_id=5)
    assert tbug["status"] == "UNSAFE" and tbug["certified"] is True and tbug["bad_time"] > 0.0
    assert bbug["status"] == "UNSAFE" and bbug["certified"] is True and bbug["bad_time"] > 0.0
    print(
        f"  [PASS] C ABI v10 Hybrid Thermostat-Lag Bug (t={tbug['bad_time']:.2f}s) & "
        f"BESS-Overdischarge Bug (t={bbug['bad_time']:.2f}s) UNSAFE certified"
    )

    # 7. Backwards-compat spot check on v9 DTMC AI Campus Five-Nines
    campus = ns.verify_dtmc_pctl_bench(bench_id=1)
    assert campus["verdict"] == "SATISFIED" and campus["certified"] is True and campus["availability_pct"] >= 99.999
    print(f"  [PASS] C ABI v10 backwards-compat v9 DTMC Five-Nines check passed: avail={campus['availability_pct']:.5f}%")

    print("All 7 C ABI v10 + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
