#!/usr/bin/env python3
"""End-to-end verification tests for NorthStar-Verify v7.0.0 C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import (
    NS_AUFLIA_ARRAY_VAR,
    NS_AUFLIA_INT_CONST,
    NS_AUFLIA_INT_VAR,
    NS_AUFLIA_SELECT,
    NS_AUFLIA_STORE,
    NS_AUFLIA_UF_APP,
    NorthStarVerify,
)


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI checks (backwards-compatible with ABI >= 7)
    ver = ns.version()
    abi = ns.abi_version()
    major = int(ver.split(".")[0]) if ver else 0
    assert major >= 7, f"Expected version >= 7.0.0, got {ver!r}"
    assert abi >= 7, f"Expected ABI version >= 7, got {abi}"
    print(f"  [PASS] C ABI v7+ version={ver}, abi={abi}")

    # 2. QF_AUFLIA UNSAT (Store/Load + UF Hash Congruence + LIA: k1==k2 => select(store(M0, h(k1), 42), h(k2)) == 42)
    auflia_unsat = ns.verify_auflia(
        num_int_vars=2,
        terms=[
            (NS_AUFLIA_ARRAY_VAR, "M0", 0, []),
            (NS_AUFLIA_INT_VAR, "k1", 0, []),
            (NS_AUFLIA_INT_VAR, "k2", 1, []),
            (NS_AUFLIA_INT_CONST, "42", 42, []),
            (NS_AUFLIA_UF_APP, "h", 0, [1]),
            (NS_AUFLIA_UF_APP, "h", 0, [2]),
            (NS_AUFLIA_STORE, "", 0, [0, 4, 3]),
            (NS_AUFLIA_SELECT, "", 0, [6, 5]),
        ],
        equalities=[],
        disequalities=[(7, 3)],
        lia_constraints=[
            ([1, 2], [1, -1], 0),
            ([2, 1], [1, -1], 0),
            ([1], [-1], 0),
            ([1], [1], 64),
        ],
    )
    assert auflia_unsat["status"] == "UNSAT" and auflia_unsat["certified"] is True
    assert auflia_unsat["proof_nodes"] >= 1 and auflia_unsat["mccarthy_steps"] >= 1
    print(
        f"  [PASS] C ABI v7 AUFLIA UNSAT certified: nodes={auflia_unsat['proof_nodes']}, "
        f"mccarthy={auflia_unsat['mccarthy_steps']}, farkas={auflia_unsat['farkas_leaves']}"
    )

    # 3. QF_AUFLIA SAT (Memory Aliasing Counterexample)
    auflia_sat = ns.verify_auflia(
        num_int_vars=2,
        terms=[
            (NS_AUFLIA_ARRAY_VAR, "M0", 0, []),
            (NS_AUFLIA_INT_VAR, "p", 0, []),
            (NS_AUFLIA_INT_VAR, "q", 1, []),
            (NS_AUFLIA_INT_CONST, "999", 999, []),
            (NS_AUFLIA_STORE, "", 0, [0, 2, 3]),
            (NS_AUFLIA_SELECT, "", 0, [0, 1]),
            (NS_AUFLIA_SELECT, "", 0, [4, 1]),
        ],
        lia_constraints=[
            ([1], [-1], 0), ([1], [1], 4),
            ([2], [-1], 0), ([2], [1], 4),
            ([1, 2], [1, -1], 0),
            ([5], [1], 5), ([5], [-1], -5),
            ([6], [-1], -500),
        ],
    )
    assert auflia_sat["status"] == "SAT" and auflia_sat["certified"] is True
    vals = auflia_sat["term_vals"]
    assert vals is not None and vals[1] == vals[2] and vals[6] == 999
    print(f"  [PASS] C ABI v7 AUFLIA SAT certified: p={vals[1]}, q={vals[2]}, select(M1,p)={vals[6]}")

    # 4. IEEE-754 Directed-Rounding Affine vs Interval on Battery SoC kernel (kernel 5)
    fp_iv = ns.verify_fp_kernel_range(kernel_id=5, mode=0, split_depth=0, num_threads=1)
    fp_af = ns.verify_fp_kernel_range(kernel_id=5, mode=1, split_depth=0, num_threads=1)
    assert fp_iv["ok"] and fp_iv["certified"] is True
    assert fp_af["ok"] and fp_af["certified"] is True
    assert fp_af["tightening_ratio"] >= 10.0
    print(
        f"  [PASS] C ABI v7 FP64 Battery SoC Affine certified: "
        f"IV_w={fp_iv['width']:.4f}, AF_w={fp_af['width']:.4f}, "
        f"tightening={fp_af['tightening_ratio']:.2f}x, samples={fp_af['samples_checked']}"
    )

    # 5. IEEE-754 Directed-Rounding 4-Thread OpenMP B&B on Polynomial Approx Error (kernel 3)
    fp_bnb = ns.verify_fp_kernel_range(kernel_id=3, mode=1, split_depth=8, num_threads=4)
    assert fp_bnb["ok"] and fp_bnb["certified"] is True
    assert fp_bnb["leaves"] == 256 and fp_bnb["tightening_ratio"] >= 100.0
    print(
        f"  [PASS] C ABI v7 FP64 4T OpenMP B&B certified: leaves={fp_bnb['leaves']}, "
        f"width={fp_bnb['width']:.6f}, tightening={fp_bnb['tightening_ratio']:.1f}x"
    )

    # 6. Backwards-compat spot check on v6 EUF & v5 DRAT symbols
    euf_res = ns.verify_euf_equiv(
        terms=[("a", []), ("b", []), ("f", [0]), ("f", [1])],
        equalities=[(0, 1)],
        disequalities=[(2, 3)],
    )
    assert euf_res["status"] == "UNSAT" and euf_res["certified"] is True
    print(f"  [PASS] C ABI v7 backwards-compat v6 EUF check passed: proof_steps={euf_res['proof_steps']}")

    print("All 6 C ABI v7 + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
