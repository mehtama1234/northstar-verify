"""Zero-dependency Python ctypes SDK for NorthStar-Verify v5.0.0 C ABI."""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

NS_STATUS_UNSAT = 0
NS_STATUS_SAT = 1
NS_STATUS_UNKNOWN = -1


def _default_lib_path() -> Path:
    env_path = os.environ.get("NORTHSTAR_VERIFY_LIB")
    if env_path:
        return Path(env_path)
    repo_root = Path(__file__).resolve().parent.parent.parent
    return repo_root / "lib" / "libnorthstar_verify.so"


class NorthStarVerify:
    """Thin ctypes wrapper around libnorthstar_verify.so."""

    def __init__(self, lib_path: Optional[str | Path] = None) -> None:
        path = Path(lib_path) if lib_path is not None else _default_lib_path()
        if not path.exists():
            raise FileNotFoundError(f"Shared library not found: {path}")
        self._lib = ctypes.CDLL(str(path))
        self._configure_signatures()

    def _configure_signatures(self) -> None:
        lib = self._lib

        lib.ns_verify_version.argtypes = []
        lib.ns_verify_version.restype = ctypes.c_char_p

        lib.ns_verify_abi_version.argtypes = []
        lib.ns_verify_abi_version.restype = ctypes.c_int

        lib.ns_verify_sat_cnf.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_sat_cnf.restype = ctypes.c_int

        lib.ns_verify_lra_feasibility.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_int),
        ]
        lib.ns_verify_lra_feasibility.restype = ctypes.c_int

        lib.ns_verify_nra_lyapunov_safe.argtypes = [
            ctypes.c_double,
            ctypes.c_double,
            ctypes.c_double,
            ctypes.c_double,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_nra_lyapunov_safe.restype = ctypes.c_int

        lib.ns_verify_railway_kinduction.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_railway_kinduction.restype = ctypes.c_int

    def version(self) -> str:
        raw = self._lib.ns_verify_version()
        return raw.decode("utf-8") if raw else ""

    def abi_version(self) -> int:
        return int(self._lib.ns_verify_abi_version())

    def solve_sat_cnf(self, num_vars: int, clauses: Sequence[Sequence[int]]) -> Dict[str, object]:
        flat_lits: List[int] = []
        offsets: List[int] = [0]
        for cl in clauses:
            flat_lits.extend(int(lit) for lit in cl)
            offsets.append(len(flat_lits))

        lits_arr = (ctypes.c_int * max(1, len(flat_lits)))(*flat_lits) if flat_lits else None
        offs_arr = (ctypes.c_int * len(offsets))(*offsets)
        model_arr = (ctypes.c_int * max(1, num_vars))()
        certified = ctypes.c_int(0)
        drat_steps = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_sat_cnf(
            int(num_vars),
            len(clauses),
            lits_arr,
            offs_arr,
            model_arr,
            ctypes.byref(certified),
            ctypes.byref(drat_steps),
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "model": [int(model_arr[i]) for i in range(num_vars)] if status == "SAT" else None,
            "drat_steps": int(drat_steps.value),
        }

    def solve_lra_feasibility(
        self,
        A: Sequence[Sequence[float]],
        b: Sequence[float],
    ) -> Dict[str, object]:
        m = len(A)
        n = len(A[0]) if m > 0 else 0
        flat_A: List[float] = []
        for row in A:
            flat_A.extend(float(v) for v in row)
        A_arr = (ctypes.c_double * len(flat_A))(*flat_A)
        b_arr = (ctypes.c_double * m)(*(float(v) for v in b))
        x_arr = (ctypes.c_double * max(1, n))()
        y_arr = (ctypes.c_double * max(1, m))()
        certified = ctypes.c_int(0)

        rc = self._lib.ns_verify_lra_feasibility(
            n, m, A_arr, b_arr, x_arr, y_arr, ctypes.byref(certified)
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "x": [float(x_arr[i]) for i in range(n)] if status == "SAT" else None,
            "farkas_y": [float(y_arr[i]) for i in range(m)] if status == "UNSAT" else None,
        }

    def verify_nra_lyapunov_safe(
        self,
        x_range: Tuple[float, float],
        y_range: Tuple[float, float],
    ) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        leaf_count = ctypes.c_uint64(0)
        max_sup = ctypes.c_double(0.0)
        witness = (ctypes.c_double * 2)()

        rc = self._lib.ns_verify_nra_lyapunov_safe(
            float(x_range[0]),
            float(x_range[1]),
            float(y_range[0]),
            float(y_range[1]),
            ctypes.byref(certified),
            ctypes.byref(leaf_count),
            ctypes.byref(max_sup),
            witness,
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "leaf_count": int(leaf_count.value),
            "max_sup": float(max_sup.value),
            "witness": (float(witness[0]), float(witness[1])) if status == "SAT" else None,
        }

    def verify_railway_kinduction(self, k: int = 2) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        base_steps = ctypes.c_uint64(0)
        step_steps = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_railway_kinduction(
            int(k),
            ctypes.byref(certified),
            ctypes.byref(base_steps),
            ctypes.byref(step_steps),
        )
        status = "UNSAT" if rc == NS_STATUS_UNSAT else "UNKNOWN"
        return {
            "status": status,
            "certified": bool(certified.value),
            "k": int(k),
            "base_drat_steps": int(base_steps.value),
            "step_drat_steps": int(step_steps.value),
        }


__all__ = [
    "NS_STATUS_SAT",
    "NS_STATUS_UNKNOWN",
    "NS_STATUS_UNSAT",
    "NorthStarVerify",
]
