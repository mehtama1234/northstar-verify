#!/usr/bin/env python3
"""End-to-end verification tests for NorthStar-Verify v8.0.0 C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import NorthStarVerify


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI checks (backwards-compatible with ABI >= 8)
    ver = ns.version()
    abi = ns.abi_version()
    major = int(ver.split(".")[0]) if ver else 0
    assert major >= 8, f"Expected version >= 8.0.0, got {ver!r}"
    assert abi >= 8, f"Expected ABI version >= 8, got {abi}"
    print(f"  [PASS] C ABI v8+ version={ver}, abi={abi}")

    # 2. v19 ACAS-Xu Collision Avoidance MLP (SAFE, CROWN tightening >= 5x, >= 2048 samples)
    acas = ns.verify_nn_crown_bench(bench_id=0, max_bnb_leaves=64, num_threads=4)
    assert acas["status"] == "SAFE" and acas["certified"] is True
    assert acas["tightening_ratio"] >= 5.0 and acas["samples_checked"] >= 2048
    print(
        f"  [PASS] C ABI v8 NN ACAS-Xu SAFE certified: "
        f"IBP_w={acas['ibp_width']:.3f}, CROWN_w={acas['crown_width']:.3f}, "
        f"tightening={acas['tightening_ratio']:.2f}x, samples={acas['samples_checked']}"
    )

    # 3. v19 LaneKeep MLP (SAFE via 4-Core OpenMP B&B multi-leaf refinement)
    lanekeep = ns.verify_nn_crown_bench(bench_id=5, max_bnb_leaves=128, num_threads=4)
    assert lanekeep["status"] == "SAFE" and lanekeep["certified"] is True
    assert lanekeep["leaves"] > 1 and lanekeep["bnb_lo"] >= 0.0
    print(
        f"  [PASS] C ABI v8 NN LaneKeep 4T OpenMP B&B SAFE certified: "
        f"leaves={lanekeep['leaves']}, bnb_lo={lanekeep['bnb_lo']:.4f}, "
        f"tightening={lanekeep['tightening_ratio']:.2f}x"
    )

    # 4. v19 Perturbed Unsafe MLP (UNSAFE counterexample certified by frozen v8 oracle)
    unsafe_nn = ns.verify_nn_crown_bench(bench_id=6, max_bnb_leaves=64, num_threads=4)
    assert unsafe_nn["status"] == "UNSAFE" and unsafe_nn["certified"] is True
    print(f"  [PASS] C ABI v8 NN Perturbed-Controller UNSAFE counterexample certified")

    # 5. v20 QEC Microsecond Decoder Timed Automaton (SAFE DBM inductive invariant)
    qec_safe = ns.verify_timed_automaton_bench(bench_id=0)
    assert qec_safe["status"] == "SAFE" and qec_safe["certified"] is True
    assert qec_safe["invariant_zones"] >= 4 and qec_safe["transitions_checked"] >= 4
    print(
        f"  [PASS] C ABI v8 Timed-Automata QEC SAFE certified: "
        f"inv_zones={qec_safe['invariant_zones']}, trans={qec_safe['transitions_checked']}"
    )

    # 6. v20 Parameterized Fischer Mutual Exclusion SAFE (A=2 < B=5) & UNSAFE (A=5 > B=2)
    f_safe = ns.verify_timed_fischer(bound_a=2, bound_b=5)
    assert f_safe["status"] == "SAFE" and f_safe["certified"] is True
    assert f_safe["invariant_zones"] >= 10
    f_bug = ns.verify_timed_fischer(bound_a=5, bound_b=2)
    assert f_bug["status"] == "UNSAFE" and f_bug["certified"] is True
    assert f_bug["trace_length"] >= 4
    print(
        f"  [PASS] C ABI v8 Timed-Automata Fischer SAFE (zones={f_safe['invariant_zones']}) "
        f"& UNSAFE (steps={f_bug['trace_length']}, t={f_bug['counterexample_time']:.2f}ms) certified"
    )

    # 7. Backwards-compat spot check on v7 FP64 & v5 SAT symbols
    fp_af = ns.verify_fp_kernel_range(kernel_id=5, mode=1, split_depth=0, num_threads=1)
    assert fp_af["ok"] and fp_af["certified"] is True
    print(f"  [PASS] C ABI v8 backwards-compat v7 FP64 check passed: tightening={fp_af['tightening_ratio']:.2f}x")

    print("All 7 C ABI v8 + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
