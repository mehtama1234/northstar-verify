"""Zero-dependency Python ctypes SDK for NorthStar-Verify v7.0.0 C ABI."""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
from typing import Dict, List, Optional, Sequence, Tuple

NS_STATUS_UNSAT = 0
NS_STATUS_SAT = 1
NS_STATUS_UNKNOWN = -1

NS_AUFLIA_INT_VAR = 0
NS_AUFLIA_INT_CONST = 1
NS_AUFLIA_ARRAY_VAR = 2
NS_AUFLIA_UF_APP = 3
NS_AUFLIA_STORE = 4
NS_AUFLIA_SELECT = 5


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

        lib.ns_verify_euf_equiv.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_char_p),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_euf_equiv.restype = ctypes.c_int

        lib.ns_verify_lia_branch_bound.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_int64),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_lia_branch_bound.restype = ctypes.c_int

        lib.ns_verify_auflia.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_char_p),
            ctypes.POINTER(ctypes.c_int64),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int),
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int64),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_int64),
            ctypes.POINTER(ctypes.c_int64),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_auflia.restype = ctypes.c_int

        lib.ns_verify_fp_kernel_range.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_fp_kernel_range.restype = ctypes.c_int

        lib.ns_verify_nn_crown_bench.argtypes = [
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_nn_crown_bench.restype = ctypes.c_int

        lib.ns_verify_timed_automaton_bench.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_timed_automaton_bench.restype = ctypes.c_int

        lib.ns_verify_timed_fischer.argtypes = [
            ctypes.c_int64,
            ctypes.c_int64,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_timed_fischer.restype = ctypes.c_int

        lib.ns_verify_sos_lyapunov_bench.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_sos_lyapunov_bench.restype = ctypes.c_int

        lib.ns_verify_dtmc_pctl_bench.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_dtmc_pctl_bench.restype = ctypes.c_int

        lib.ns_verify_ltl_buchi_bench.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
        ]
        lib.ns_verify_ltl_buchi_bench.restype = ctypes.c_int

        lib.ns_verify_hybrid_flowpipe_bench.argtypes = [
            ctypes.c_int,
            ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_uint64),
            ctypes.POINTER(ctypes.c_double),
        ]
        lib.ns_verify_hybrid_flowpipe_bench.restype = ctypes.c_int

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

    def verify_euf_equiv(
        self,
        terms: Sequence[Tuple[str, Sequence[int]]],
        equalities: Sequence[Tuple[int, int]],
        disequalities: Sequence[Tuple[int, int]],
    ) -> Dict[str, object]:
        num_terms = len(terms)
        sym_bytes = [sym.encode("utf-8") for sym, _ in terms]
        sym_arr = (ctypes.c_char_p * max(1, num_terms))(*sym_bytes) if num_terms > 0 else None

        flat_args: List[int] = []
        offsets: List[int] = [0]
        for _, args in terms:
            flat_args.extend(int(a) for a in args)
            offsets.append(len(flat_args))

        args_arr = (ctypes.c_int * max(1, len(flat_args)))(*flat_args) if flat_args else None
        offs_arr = (ctypes.c_int * len(offsets))(*offsets)

        num_eqs = len(equalities)
        eq_lhs = (ctypes.c_int * max(1, num_eqs))(*(int(a) for a, _ in equalities)) if num_eqs > 0 else None
        eq_rhs = (ctypes.c_int * max(1, num_eqs))(*(int(b) for _, b in equalities)) if num_eqs > 0 else None

        num_diseqs = len(disequalities)
        diseq_lhs = (ctypes.c_int * max(1, num_diseqs))(*(int(a) for a, _ in disequalities)) if num_diseqs > 0 else None
        diseq_rhs = (ctypes.c_int * max(1, num_diseqs))(*(int(b) for _, b in disequalities)) if num_diseqs > 0 else None

        part_arr = (ctypes.c_int * max(1, num_terms))()
        certified = ctypes.c_int(0)
        proof_steps = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_euf_equiv(
            num_terms,
            sym_arr,
            args_arr,
            offs_arr,
            num_eqs,
            eq_lhs,
            eq_rhs,
            num_diseqs,
            diseq_lhs,
            diseq_rhs,
            part_arr,
            ctypes.byref(certified),
            ctypes.byref(proof_steps),
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "partition": [int(part_arr[i]) for i in range(num_terms)] if status == "SAT" else None,
            "proof_steps": int(proof_steps.value),
        }

    def solve_lia_branch_bound(
        self,
        A: Sequence[Sequence[float]],
        b: Sequence[float],
    ) -> Dict[str, object]:
        m = len(A)
        n = len(A[0]) if m > 0 else 0
        flat_A: List[float] = []
        for row in A:
            flat_A.extend(float(v) for v in row)
        A_arr = (ctypes.c_double * max(1, len(flat_A)))(*flat_A)
        b_arr = (ctypes.c_double * max(1, m))(*(float(v) for v in b))
        x_int_arr = (ctypes.c_int64 * max(1, n))()
        certified = ctypes.c_int(0)
        bnb_leaves = ctypes.c_uint64(0)
        bnb_nodes = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_lia_branch_bound(
            n,
            m,
            A_arr,
            b_arr,
            x_int_arr,
            ctypes.byref(certified),
            ctypes.byref(bnb_leaves),
            ctypes.byref(bnb_nodes),
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "x_int": [int(x_int_arr[i]) for i in range(n)] if status == "SAT" else None,
            "bnb_leaves": int(bnb_leaves.value),
            "bnb_nodes": int(bnb_nodes.value),
        }

    def verify_auflia(
        self,
        num_int_vars: int,
        terms: Sequence[Tuple[int, str, int, Sequence[int]]],
        equalities: Sequence[Tuple[int, int]] = (),
        disequalities: Sequence[Tuple[int, int]] = (),
        lia_constraints: Sequence[Tuple[Sequence[int], Sequence[int], int]] = (),
    ) -> Dict[str, object]:
        num_terms = len(terms)
        kinds_arr = (ctypes.c_int * max(1, num_terms))(*(int(t[0]) for t in terms))
        sym_bytes = [t[1].encode("utf-8") for t in terms]
        sym_arr = (ctypes.c_char_p * max(1, num_terms))(*sym_bytes)
        voc_arr = (ctypes.c_int64 * max(1, num_terms))(*(int(t[2]) for t in terms))

        flat_args: List[int] = []
        arg_offs: List[int] = [0]
        for _, _, _, args in terms:
            flat_args.extend(int(a) for a in args)
            arg_offs.append(len(flat_args))
        args_arr = (ctypes.c_int * max(1, len(flat_args)))(*flat_args) if flat_args else None
        arg_offs_arr = (ctypes.c_int * len(arg_offs))(*arg_offs)

        num_eqs = len(equalities)
        eq_lhs = (ctypes.c_int * max(1, num_eqs))(*(int(a) for a, _ in equalities)) if num_eqs > 0 else None
        eq_rhs = (ctypes.c_int * max(1, num_eqs))(*(int(b) for _, b in equalities)) if num_eqs > 0 else None

        num_diseqs = len(disequalities)
        dq_lhs = (ctypes.c_int * max(1, num_diseqs))(*(int(a) for a, _ in disequalities)) if num_diseqs > 0 else None
        dq_rhs = (ctypes.c_int * max(1, num_diseqs))(*(int(b) for _, b in disequalities)) if num_diseqs > 0 else None

        num_lia = len(lia_constraints)
        flat_tids: List[int] = []
        flat_coeffs: List[int] = []
        lia_offs: List[int] = [0]
        lia_rhs_list: List[int] = []
        for tids, coeffs, rhs in lia_constraints:
            flat_tids.extend(int(x) for x in tids)
            flat_coeffs.extend(int(c) for c in coeffs)
            lia_offs.append(len(flat_tids))
            lia_rhs_list.append(int(rhs))
        lia_tids_arr = (ctypes.c_int * max(1, len(flat_tids)))(*flat_tids) if flat_tids else None
        lia_coeffs_arr = (ctypes.c_int64 * max(1, len(flat_coeffs)))(*flat_coeffs) if flat_coeffs else None
        lia_offs_arr = (ctypes.c_int * len(lia_offs))(*lia_offs) if num_lia > 0 else None
        lia_rhs_arr = (ctypes.c_int64 * max(1, num_lia))(*lia_rhs_list) if num_lia > 0 else None

        out_vals = (ctypes.c_int64 * max(1, num_terms))()
        certified = ctypes.c_int(0)
        proof_nodes = ctypes.c_uint64(0)
        mccarthy_steps = ctypes.c_uint64(0)
        farkas_leaves = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_auflia(
            int(num_int_vars),
            num_terms,
            kinds_arr,
            sym_arr,
            voc_arr,
            args_arr,
            arg_offs_arr,
            num_eqs,
            eq_lhs,
            eq_rhs,
            num_diseqs,
            dq_lhs,
            dq_rhs,
            num_lia,
            lia_tids_arr,
            lia_coeffs_arr,
            lia_offs_arr,
            lia_rhs_arr,
            out_vals,
            ctypes.byref(certified),
            ctypes.byref(proof_nodes),
            ctypes.byref(mccarthy_steps),
            ctypes.byref(farkas_leaves),
        )
        status = {NS_STATUS_SAT: "SAT", NS_STATUS_UNSAT: "UNSAT"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "term_vals": [int(out_vals[i]) for i in range(num_terms)] if status == "SAT" else None,
            "proof_nodes": int(proof_nodes.value),
            "mccarthy_steps": int(mccarthy_steps.value),
            "farkas_leaves": int(farkas_leaves.value),
        }

    def verify_fp_kernel_range(
        self,
        kernel_id: int,
        mode: int = 1,
        split_depth: int = 0,
        num_threads: int = 1,
    ) -> Dict[str, object]:
        lo = ctypes.c_double(0.0)
        hi = ctypes.c_double(0.0)
        iv_w = ctypes.c_double(0.0)
        certified = ctypes.c_int(0)
        leaves = ctypes.c_uint64(0)
        samples = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_fp_kernel_range(
            int(kernel_id),
            int(mode),
            int(split_depth),
            int(num_threads),
            ctypes.byref(lo),
            ctypes.byref(hi),
            ctypes.byref(iv_w),
            ctypes.byref(certified),
            ctypes.byref(leaves),
            ctypes.byref(samples),
        )
        width = float(hi.value - lo.value)
        tightening = float(iv_w.value / width) if width > 0.0 else 1.0
        return {
            "ok": rc == NS_STATUS_UNSAT,
            "certified": bool(certified.value),
            "lo": float(lo.value),
            "hi": float(hi.value),
            "width": width,
            "interval_width": float(iv_w.value),
            "tightening_ratio": tightening,
            "leaves": int(leaves.value),
            "samples_checked": int(samples.value),
        }

    def verify_nn_crown_bench(
        self,
        bench_id: int,
        max_bnb_leaves: int = 128,
        num_threads: int = 4,
    ) -> Dict[str, object]:
        ibp_w = ctypes.c_double(0.0)
        crown_w = ctypes.c_double(0.0)
        bnb_lo = ctypes.c_double(0.0)
        tight = ctypes.c_double(1.0)
        certified = ctypes.c_int(0)
        leaves = ctypes.c_uint64(0)
        samples = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_nn_crown_bench(
            int(bench_id),
            int(max_bnb_leaves),
            int(num_threads),
            ctypes.byref(ibp_w),
            ctypes.byref(crown_w),
            ctypes.byref(bnb_lo),
            ctypes.byref(tight),
            ctypes.byref(certified),
            ctypes.byref(leaves),
            ctypes.byref(samples),
        )
        status = {NS_STATUS_UNSAT: "SAFE", NS_STATUS_SAT: "UNSAFE"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "ibp_width": float(ibp_w.value),
            "crown_width": float(crown_w.value),
            "bnb_lo": float(bnb_lo.value),
            "tightening_ratio": float(tight.value),
            "leaves": int(leaves.value),
            "samples_checked": int(samples.value),
        }

    def verify_timed_automaton_bench(self, bench_id: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        inv_zones = ctypes.c_uint64(0)
        trans = ctypes.c_uint64(0)
        trace_len = ctypes.c_uint64(0)
        ce_time = ctypes.c_double(0.0)

        rc = self._lib.ns_verify_timed_automaton_bench(
            int(bench_id),
            ctypes.byref(certified),
            ctypes.byref(inv_zones),
            ctypes.byref(trans),
            ctypes.byref(trace_len),
            ctypes.byref(ce_time),
        )
        status = {NS_STATUS_UNSAT: "SAFE", NS_STATUS_SAT: "UNSAFE"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "invariant_zones": int(inv_zones.value),
            "transitions_checked": int(trans.value),
            "trace_length": int(trace_len.value),
            "counterexample_time": float(ce_time.value),
        }

    def verify_timed_fischer(self, bound_a: int, bound_b: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        inv_zones = ctypes.c_uint64(0)
        trans = ctypes.c_uint64(0)
        trace_len = ctypes.c_uint64(0)
        ce_time = ctypes.c_double(0.0)

        rc = self._lib.ns_verify_timed_fischer(
            int(bound_a),
            int(bound_b),
            ctypes.byref(certified),
            ctypes.byref(inv_zones),
            ctypes.byref(trans),
            ctypes.byref(trace_len),
            ctypes.byref(ce_time),
        )
        status = {NS_STATUS_UNSAT: "SAFE", NS_STATUS_SAT: "UNSAFE"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "invariant_zones": int(inv_zones.value),
            "transitions_checked": int(trans.value),
            "trace_length": int(trace_len.value),
            "counterexample_time": float(ce_time.value),
        }

    def verify_sos_lyapunov_bench(self, bench_id: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        min_piv = ctypes.c_double(0.0)
        max_err = ctypes.c_double(0.0)
        unstable_lam = ctypes.c_double(0.0)

        rc = self._lib.ns_verify_sos_lyapunov_bench(
            int(bench_id),
            ctypes.byref(certified),
            ctypes.byref(min_piv),
            ctypes.byref(max_err),
            ctypes.byref(unstable_lam),
        )
        status = {NS_STATUS_UNSAT: "SAFE", NS_STATUS_SAT: "UNSTABLE"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "min_cholesky_pivot": float(min_piv.value),
            "max_identity_err": float(max_err.value),
            "unstable_lambda": float(unstable_lam.value),
        }

    def verify_dtmc_pctl_bench(self, bench_id: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        p_lo = ctypes.c_double(0.0)
        p_hi = ctypes.c_double(0.0)
        mttf_init = ctypes.c_double(0.0)
        max_res = ctypes.c_double(0.0)

        rc = self._lib.ns_verify_dtmc_pctl_bench(
            int(bench_id),
            ctypes.byref(certified),
            ctypes.byref(p_lo),
            ctypes.byref(p_hi),
            ctypes.byref(mttf_init),
            ctypes.byref(max_res),
        )
        verdict = {NS_STATUS_UNSAT: "SATISFIED", NS_STATUS_SAT: "VIOLATED"}.get(rc, "UNKNOWN")
        return {
            "verdict": verdict,
            "certified": bool(certified.value),
            "p_lo": float(p_lo.value),
            "p_hi": float(p_hi.value),
            "availability_pct": float(100.0 * (1.0 - p_hi.value)),
            "mttf_init": float(mttf_init.value),
            "max_linear_residual": float(max_res.value),
        }

    def verify_ltl_buchi_bench(self, bench_id: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        prod_states = ctypes.c_uint64(0)
        trans_checked = ctypes.c_uint64(0)
        scc_count = ctypes.c_uint64(0)
        lasso_prefix = ctypes.c_uint64(0)
        lasso_cycle = ctypes.c_uint64(0)

        rc = self._lib.ns_verify_ltl_buchi_bench(
            int(bench_id),
            ctypes.byref(certified),
            ctypes.byref(prod_states),
            ctypes.byref(trans_checked),
            ctypes.byref(scc_count),
            ctypes.byref(lasso_prefix),
            ctypes.byref(lasso_cycle),
        )
        verdict = {NS_STATUS_UNSAT: "SATISFIED", NS_STATUS_SAT: "VIOLATED"}.get(rc, "UNKNOWN")
        return {
            "verdict": verdict,
            "certified": bool(certified.value),
            "product_states": int(prod_states.value),
            "transitions_checked": int(trans_checked.value),
            "scc_count": int(scc_count.value),
            "lasso_prefix_len": int(lasso_prefix.value),
            "lasso_cycle_len": int(lasso_cycle.value),
        }

    def verify_hybrid_flowpipe_bench(self, bench_id: int) -> Dict[str, object]:
        certified = ctypes.c_int(0)
        segs = ctypes.c_uint64(0)
        switches = ctypes.c_uint64(0)
        rk4_trajs = ctypes.c_uint64(0)
        rk4_unsound = ctypes.c_uint64(0)
        bad_time = ctypes.c_double(0.0)

        rc = self._lib.ns_verify_hybrid_flowpipe_bench(
            int(bench_id),
            ctypes.byref(certified),
            ctypes.byref(segs),
            ctypes.byref(switches),
            ctypes.byref(rk4_trajs),
            ctypes.byref(rk4_unsound),
            ctypes.byref(bad_time),
        )
        status = {NS_STATUS_UNSAT: "SAFE", NS_STATUS_SAT: "UNSAFE"}.get(rc, "UNKNOWN")
        return {
            "status": status,
            "certified": bool(certified.value),
            "segments_checked": int(segs.value),
            "mode_switches": int(switches.value),
            "rk4_trajectories": int(rk4_trajs.value),
            "rk4_unsound": int(rk4_unsound.value),
            "bad_time": float(bad_time.value),
        }


__all__ = [
    "NS_AUFLIA_ARRAY_VAR",
    "NS_AUFLIA_INT_CONST",
    "NS_AUFLIA_INT_VAR",
    "NS_AUFLIA_SELECT",
    "NS_AUFLIA_STORE",
    "NS_AUFLIA_UF_APP",
    "NS_STATUS_SAT",
    "NS_STATUS_UNKNOWN",
    "NS_STATUS_UNSAT",
    "NorthStarVerify",
]
