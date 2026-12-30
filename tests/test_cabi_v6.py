#!/usr/bin/env python3
"""End-to-end verification tests for NorthStar-Verify v6.0.0 C ABI + Python SDK."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "python"))

from northstar_verify import NorthStarVerify


def main() -> int:
    ns = NorthStarVerify()

    # 1. Version & ABI checks (backwards-compatible with ABI >= 6)
    ver = ns.version()
    abi = ns.abi_version()
    major = int(ver.split(".")[0]) if ver else 0
    assert major >= 6, f"Expected version >= 6.0.0, got {ver!r}"
    assert abi >= 6, f"Expected ABI version >= 6, got {abi}"
    print(f"  [PASS] C ABI v6+ version={ver}, abi={abi}")

    # 2. QF_EUF UNSAT (nested congruence closure: f(f(f(a))) == a, f^5(a) == a, f(a) != a)
    euf_unsat = ns.verify_euf_equiv(
        terms=[
            ("a", []),
            ("f", [0]),
            ("f", [1]),
            ("f", [2]),
            ("f", [3]),
            ("f", [4]),
        ],
        equalities=[(3, 0), (5, 0)],
        disequalities=[(1, 0)],
    )
    assert euf_unsat["status"] == "UNSAT" and euf_unsat["certified"] is True
    assert euf_unsat["proof_steps"] > 0
    print(f"  [PASS] C ABI v6 EUF UNSAT certified: proof_steps={euf_unsat['proof_steps']}")

    # 3. QF_EUF SAT (distinct branch paths partition)
    euf_sat = ns.verify_euf_equiv(
        terms=[
            ("a", []),
            ("b", []),
            ("x", []),
            ("y", []),
            ("f", [0, 2]),
            ("f", [1, 3]),
        ],
        equalities=[(0, 1)],
        disequalities=[(2, 3), (4, 5)],
    )
    assert euf_sat["status"] == "SAT" and euf_sat["certified"] is True
    part = euf_sat["partition"]
    assert part is not None and len(part) == 6
    assert part[0] == part[1] and part[2] != part[3] and part[4] != part[5]
    print(f"  [PASS] C ABI v6 EUF SAT certified: partition={part}")

    # 4. QF_LIA SAT (integer knapsack point)
    lia_sat = ns.solve_lia_branch_bound(
        A=[
            [3.0, 4.0, 5.0],
            [-5.0, -7.0, -9.0],
            [1.0, 1.0, 1.0],
            [-1.0, 0.0, 0.0],
            [0.0, -1.0, 0.0],
            [0.0, 0.0, -1.0],
            [1.0, 0.0, 0.0],
            [0.0, 1.0, 0.0],
            [0.0, 0.0, 1.0],
        ],
        b=[14.0, -24.0, 4.0, 0.0, 0.0, 0.0, 3.0, 3.0, 3.0],
    )
    assert lia_sat["status"] == "SAT" and lia_sat["certified"] is True
    x_int = lia_sat["x_int"]
    assert x_int is not None and len(x_int) == 3
    assert 3 * x_int[0] + 4 * x_int[1] + 5 * x_int[2] <= 14
    assert 5 * x_int[0] + 7 * x_int[1] + 9 * x_int[2] >= 24
    print(f"  [PASS] C ABI v6 LIA SAT certified: x_int={x_int}")

    # 5. QF_LIA UNSAT (2D fractional diamond: LP feasible at (0.5, 0.5), zero integers!)
    lia_unsat = ns.solve_lia_branch_bound(
        A=[
            [1.0, 1.0],
            [-1.0, -1.0],
            [1.0, -1.0],
            [-1.0, 1.0],
        ],
        b=[1.5, -0.5, 0.5, 0.5],
    )
    assert lia_unsat["status"] == "UNSAT" and lia_unsat["certified"] is True
    assert lia_unsat["bnb_leaves"] >= 2 and lia_unsat["bnb_nodes"] >= 3
    print(
        f"  [PASS] C ABI v6 LIA UNSAT B&B Farkas-certified: "
        f"leaves={lia_unsat['bnb_leaves']}, nodes={lia_unsat['bnb_nodes']}"
    )

    # 6. Backwards-compat spot check on v5 symbol (DRAT UNSAT)
    drat_res = ns.solve_sat_cnf(2, [[1, 2], [-1, 2], [1, -2], [-1, -2]])
    assert drat_res["status"] == "UNSAT" and drat_res["certified"] is True
    assert drat_res["drat_steps"] > 0
    print(f"  [PASS] C ABI v6 backwards-compat v5 DRAT check passed: steps={drat_res['drat_steps']}")

    print("All 6 C ABI v6 + Python SDK E2E tests passed!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
