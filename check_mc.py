#!/usr/bin/env python3
import argparse
import gzip
import hashlib
import lzma
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

DEFAULT_PATTERN = "benchmarks/mc2024_track1/mc2024-track1-mc_competition/mc2024_track1_{:03d}.cnf.xz"
DEFAULT_BIN = "./program"
AUTO_REFS = ("ganak", "sharpSAT", "sharpsat-td", "d4", "gpmc")


def resolve_target(target: str, pattern: str) -> Path:
    if target.isdigit():
        return Path(pattern.format(int(target)))
    return Path(target)


def read_cnf_bytes(path: Path) -> bytes:
    if not path.exists():
        sys.exit(f"File not found: {path}")
    if path.suffix == ".xz":
        with lzma.open(path, "rb") as f:
            return f.read()
    if path.suffix == ".gz":
        with gzip.open(path, "rb") as f:
            return f.read()
    return path.read_bytes()


def parse_dimacs_header(data: bytes) -> tuple[int, int]:
    for line in data.splitlines():
        if line.startswith(b"p cnf"):
            parts = line.split()
            if len(parts) >= 4:
                return int(parts[2]), int(parts[3])
    return 0, 0


def parse_my_output(stdout: str, stderr: str = "") -> dict[str, str]:
    combined = f"{stdout}\n{stderr}"
    res = {
        "status": "ERROR",
        "count": "",
        "conflicts": "",
        "decisions": "",
        "cache_hits": "",
        "cache_misses": "",
        "compulsory_misses": "",
        "eviction_misses": "",
        "time_s": "",
    }
    if "SATISFIABLE" in stdout:
        res["status"] = "SAT"
    elif "UNSAT" in stdout:
        res["status"] = "UNSAT"

    for key, pat in (
        ("count", r"SAT assignments:\s*(\d+)"),
        ("conflicts", r"Conflicts:\s*(\d+)"),
        ("decisions", r"Decisions:\s*(\d+)"),
        ("cache_hits", r"Cache hits:\s*(\d+)"),
        ("cache_misses", r"Cache misses:\s*(\d+)"),
        ("compulsory_misses", r"Compulsory misses:\s*(\d+)"),
        ("eviction_misses", r"Eviction misses:\s*(\d+)"),
        ("time_s", r"Model Counting Time:\s*([0-9.eE+-]+)"),
    ):
        m = re.search(pat, combined, re.IGNORECASE)
        if m:
            res[key] = m.group(1)
    return res

def parse_ref_output(stdout: str) -> tuple[str, str]:
    status = "UNKNOWN"
    if "UNSATISFIABLE" in stdout:
        status = "UNSAT"
    elif "SATISFIABLE" in stdout:
        status = "SAT"

    # Standard MC Competition output: "c s exact arb int <N>" or "c o exact arb int <N>"
    m = re.search(r"^c\s+[so]\s+exact\s+arb\s+int\s+(\d+)", stdout, re.MULTILINE)
    if m:
        return status, m.group(1)

    # Classic SharpSAT output: "# solutions \n <N>"
    m = re.search(r"#\s*solutions\s*\n\s*(\d+)", stdout, re.IGNORECASE)
    if m:
        return ("SAT" if int(m.group(1)) > 0 else "UNSAT"), m.group(1)

    if status == "UNSAT":
        return "UNSAT", "0"
    return status, ""


def run_mine(binary: str, cnf_bytes: bytes, timeout: float) -> dict[str, str]:
    t0 = time.perf_counter()
    try:
        proc = subprocess.run([binary], input=cnf_bytes, capture_output=True, timeout=timeout)
        wall = time.perf_counter() - t0
    except subprocess.TimeoutExpired:
        return {
            "status": "TIMEOUT",
            "count": "",
            "conflicts": "",
            "decisions": "",
            "cache_hits": "",
            "cache_misses": "",
            "time_s": f"{timeout:.4f}",
            "stderr": "",
        }

    out = proc.stdout.decode("utf-8", errors="replace")
    err = proc.stderr.decode("utf-8", errors="replace").strip()
    if proc.returncode != 0:
        return {
            "status": f"CRASH({proc.returncode})",
            "count": "",
            "conflicts": "",
            "decisions": "",
            "cache_hits": "",
            "cache_misses": "",
            "time_s": f"{wall:.4f}",
            "stderr": err,
        }

    parsed = parse_my_output(out, err)
    if not parsed["time_s"]:
        parsed["time_s"] = f"{wall:.6f}"
    parsed["stderr"] = err
    return parsed


def build_ref_cmd(ref_bin: str, cnf_path: str, tmp_dir: str) -> list[str]:
    name = os.path.basename(ref_bin).lower()
    if "ganak" in name:
        return [ref_bin, "--mode", "0", cnf_path]
    if "sharpsat" in name:
        return [ref_bin, "-decot", "1", "-decow", "100", "-tmpdir", tmp_dir, "-cs", "2000", cnf_path]
    return [ref_bin, cnf_path]


def run_ref_solver(ref_bin: str, cnf_bytes: bytes, timeout: float) -> dict[str, str]:
    with tempfile.TemporaryDirectory() as tmp_dir:
        cnf_file = os.path.join(tmp_dir, "instance.cnf")
        with open(cnf_file, "wb") as f:
            f.write(cnf_bytes)

        cmd = build_ref_cmd(ref_bin, cnf_file, tmp_dir)
        t0 = time.perf_counter()
        try:
            proc = subprocess.run(cmd, capture_output=True, timeout=timeout)
            wall = time.perf_counter() - t0
        except subprocess.TimeoutExpired:
            return {"source": os.path.basename(ref_bin), "status": "TIMEOUT", "count": "", "time_s": f"{timeout:.4f}"}

        out = proc.stdout.decode("utf-8", errors="replace")
        status, count = parse_ref_output(out)
        if proc.returncode != 0 and not count:
            status = f"CRASH({proc.returncode})"
        return {"source": os.path.basename(ref_bin), "status": status, "count": count, "time_s": f"{wall:.6f}"}


def lookup_ref_dir(ref_dir: Path, cnf_bytes: bytes) -> dict[str, str] | None:
    digest = hashlib.sha256(cnf_bytes).hexdigest()
    for p in ref_dir.rglob("*"):
        if not p.is_file():
            continue
        if digest in p.name:
            text = p.read_text(errors="replace")
            status, count = parse_ref_output(text)
            if count:
                return {"source": f"sha256:{digest[:12]}", "status": status, "count": count, "time_s": "N/A"}
        elif p.suffix in {".txt", ".log", ".out", ".csv", ".json"}:
            text = p.read_text(errors="replace")
            if digest in text:
                for line in text.splitlines():
                    if digest in line:
                        m = re.search(r"\b(\d+)\b\s*$", line.strip())
                        if m:
                            return {"source": f"sha256:{digest[:12]}", "status": "SAT", "count": m.group(1), "time_s": "N/A"}
    return None


def run_pysat_enum(cnf_bytes: bytes) -> dict[str, str]:
    try:
        from pysat.formula import CNF
        from pysat.solvers import Solver
    except ImportError:
        sys.exit("python-sat is not installed (run: pip install python-sat)")

    with tempfile.NamedTemporaryFile(suffix=".cnf") as tmp:
        tmp.write(cnf_bytes)
        tmp.flush()
        cnf = CNF(from_file=tmp.name)

    t0 = time.perf_counter()
    count = 0
    with Solver(name="cadical153", bootstrap_with=cnf) as solver:
        for _ in solver.enum_models():
            count += 1
    wall = time.perf_counter() - t0
    return {"source": "pysat(cadical153)", "status": "SAT" if count > 0 else "UNSAT", "count": str(count), "time_s": f"{wall:.6f}"}


def fmt_num(s: str, limit: int = 48) -> str:
    if not s:
        return "-"
    if len(s) <= limit:
        return s
    return f"{s[:22]}...{s[-22:]} ({len(s)} digits)"


def main() -> None:
    ap = argparse.ArgumentParser(description="Verify & benchmark a single #SAT testcase.")
    ap.add_argument("target", help="Testcase index (e.g. 28) or path to .cnf / .cnf.xz file")
    ap.add_argument("-t", "--timeout", type=float, default=30.0, help="Timeout in seconds (default: 30)")
    ap.add_argument("--bin", default=DEFAULT_BIN, help="Your solver binary (default: ./program)")
    ap.add_argument("--pattern", default=DEFAULT_PATTERN, help="Path template when passing an index")
    ap.add_argument("--ref", default="", help="Reference solver binary (e.g. ganak, sharpSAT, d4)")
    ap.add_argument("--ref-dir", type=Path, default=None, help="Directory of precomputed SHA-256 reference outputs")
    ap.add_argument("--pysat", action="store_true", help="Enumerate exact count with PySAT (only for small formulas)")
    args = ap.parse_args()

    path = resolve_target(args.target, args.pattern)
    cnf_bytes = read_cnf_bytes(path)
    n_vars, n_clauses = parse_dimacs_header(cnf_bytes)
    sha = hashlib.sha256(cnf_bytes).hexdigest()

    print(f"Instance : {path}")
    print(f"Header   : vars={n_vars}, clauses={n_clauses} | sha256={sha[:16]}...")
    print("-" * 72)

    mine = run_mine(args.bin, cnf_bytes, args.timeout)
    cache_str = "-"
    if mine["cache_hits"] or mine["cache_misses"]:
        hits = int(mine["cache_hits"] or 0)
        misses = int(mine["cache_misses"] or 0)
        total = hits + misses
        hit_pct = f" ({100.0 * hits / total:.1f}%)" if total > 0 else ""
        cache_str = f"hits={hits}, misses={misses}{hit_pct}"
        if mine["compulsory_misses"] or mine["eviction_misses"]:
            comp_m = int(mine["compulsory_misses"] or 0)
            evict_m = int(mine["eviction_misses"] or 0)
            evict_pct = f" ({100.0 * evict_m / misses:.1f}% of misses)" if misses > 0 else ""
            cache_str += f" [compulsory={comp_m}, evicted={evict_m}{evict_pct}]"
    print(
        f"[MINE] status={mine['status']} | time={mine['time_s']}s | "
        f"decisions={mine['decisions'] or '-'} | conflicts={mine['conflicts'] or '-'} | cache={cache_str}"
    )
    print(f"       count={fmt_num(mine['count'])}")
    if mine["stderr"]:
        print(f"       stderr: {mine['stderr']}")

    ref = None
    if args.ref_dir:
        ref = lookup_ref_dir(args.ref_dir, cnf_bytes)
    if ref is None and args.pysat:
        ref = run_pysat_enum(cnf_bytes)
    if ref is None:
        ref_bin = args.ref or next((shutil.which(s) for s in AUTO_REFS if shutil.which(s)), "")
        if ref_bin:
            ref = run_ref_solver(ref_bin, cnf_bytes, args.timeout)

    if ref is None:
        print("-" * 72)
        print("[REF]  No reference solver found on PATH (pass --ref /path/to/ganak, --ref-dir <dir>, or --pysat).")
        return

    print(f"[REF ] ({ref['source']}) status={ref['status']} | time={ref['time_s']}s")
    print(f"       count={fmt_num(ref['count'])}")
    print("-" * 72)

    if mine["count"] and ref["count"]:
        ok = int(mine["count"]) == int(ref["count"])
        print(f"VERDICT: {'PASS (exact match)' if ok else 'FAIL (MISMATCH!)'}")
        if ref["time_s"] != "N/A" and float(ref["time_s"]) > 0:
            ratio = float(mine["time_s"]) / float(ref["time_s"])
            print(f"SPEED  : {mine['time_s']}s vs {ref['time_s']}s ({ratio:.2f}x of {ref['source']})")
        if not ok:
            sys.exit(1)
    else:
        print(f"VERDICT: INCOMPLETE (mine={mine['status']}, ref={ref['status']})")


if __name__ == "__main__":
    main()