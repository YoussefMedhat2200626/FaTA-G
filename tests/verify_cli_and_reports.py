#!/usr/bin/env python3
"""End-to-end verification of fata-g CLI, exit codes, §8.1 regex, §8.3 consistency, §8.4 JSON,
determinism, and ASan/UBSan cleanliness."""

import json
import os
import re
import subprocess
import sys
import tempfile

KEY_VAL_RE = re.compile(r"^\s*([A-Za-z0-9 ()/_-]+?)\s*:\s*(.+)$")


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


def parse_text_report(path):
    kv = {}
    vectors = []
    det_rows = []
    in_det = False
    in_vec = False
    with open(path, "r") as f:
        for raw in f:
            line = raw.rstrip("\n")
            if line.startswith("5. DETECTION TABLE"):
                in_det = True
                in_vec = False
                continue
            if line.startswith("APPENDIX A: TEST VECTORS"):
                in_det = False
                in_vec = True
                continue
            if in_vec:
                if line.strip():
                    parts = line.split()
                    assert len(parts) == 2, f"Bad vector row: {line}"
                    vectors.append((parts[0], parts[1]))
                continue
            if in_det:
                if line.startswith("Fault id"):
                    continue
                if "|" in line:
                    cols = [c.strip() for c in line.split("|")]
                    assert len(cols) == 4, f"Bad detection row: {line}"
                    det_rows.append(tuple(cols))
                continue
            m = KEY_VAL_RE.match(line)
            if m:
                kv[m.group(1).strip()] = m.group(2).strip()
    return kv, det_rows, vectors


def verify_report_pair(txt_path, json_path, expect_no_drop=False):
    kv, det_rows, vecs = parse_text_report(txt_path)
    with open(json_path, "r") as f:
        js = json.load(f)

    # Required top-level JSON keys (§8.4)
    for k in ("circuit", "faults", "atpg", "coverage", "detection_table", "vectors"):
        assert k in js, f"Missing JSON key: {k}"

    # Verify required text keys parsed cleanly by §8.1 regex
    required_keys = [
        "Netlist", "Date",
        "Primary inputs", "Primary outputs", "Gates", "Gate types", "Nets", "Lines", "Levels (max depth)",
        "Uncollapsed faults", "Uncollapsed SA0", "Uncollapsed SA1", "Collapsing method",
        "Collapsed faults", "Collapsed SA0", "Collapsed SA1", "Evaluated list",
        "Algorithm", "Seed", "Backtrack limit", "Time limit (s)",
        "Patterns (before compaction)", "Patterns (after compaction)",
        "Faults detected", "Undetectable", "Aborted", "CPU time (s)",
        "Fault coverage (FC)", "Test coverage (TC)", "ATPG effectiveness (AE)",
        "SA0 fault coverage", "SA1 fault coverage",
        "Coverage by driver type", "Coverage by level",
    ]
    for rk in required_keys:
        assert rk in kv, f"Missing text report key: {rk}"

    # §8.3 consistency checks on parsed text + JSON
    c = js["circuit"]
    fl = js["faults"]
    at = js["atpg"]

    assert int(kv["Primary inputs"]) == c["primary_inputs"]
    assert int(kv["Gates"]) == c["gates"]
    assert sum(c["gate_types"].values()) == c["gates"]
    assert c["nets"] == c["primary_inputs"] + c["gates"]
    assert fl["uncollapsed"] == 2 * c["lines"]
    assert fl["uncollapsed_sa0"] + fl["uncollapsed_sa1"] == fl["uncollapsed"]
    assert fl["collapsed_sa0"] + fl["collapsed_sa1"] == fl["collapsed"]

    eval_total = fl["collapsed"] if fl["evaluated_list"] == "collapsed" else fl["uncollapsed"]
    assert at["detected"] + at["undetectable"] + at["aborted"] == eval_total
    assert len(det_rows) == eval_total
    assert len(js["detection_table"]) == eval_total
    assert len(vecs) == at["patterns_after_compaction"]
    assert len(js["vectors"]) == at["patterns_after_compaction"]

    vec_ids = set()
    for vid, pat in vecs:
        assert len(pat) == c["primary_inputs"], f"Vector {vid} wrong width"
        assert set(pat) <= {"0", "1"}
        vec_ids.add(vid)

    det_count_from_table = 0
    for fid, line, ftype, vstr in det_rows:
        assert "..." not in line and "..." not in vstr
        if vstr not in ("UNDETECTABLE", "ABORTED", "UNDETECTED"):
            det_count_from_table += 1
            vlist = vstr.split(",")
            if not expect_no_drop:
                assert len(vlist) == 1
            for v in vlist:
                assert v in vec_ids, f"Detection table vector {v} not in appendix"
    assert det_count_from_table == at["detected"]


def main():
    with tempfile.TemporaryDirectory() as tmp:
        # 1. Test exit codes 1, 2, 3 and ensure NO partial report is written on failure (§5.3)
        out_fail = os.path.join(tmp, "should_not_exist.txt")
        json_fail = os.path.join(tmp, "should_not_exist.json")

        # Exit 1: CLI usage error
        r = run(["./fata-g", "--mode", "faultsim", "benchmarks/iscas85/c17.bench", "--out", out_fail, "--json", json_fail])
        assert r.returncode == 1 and r.stderr.startswith("ERROR ")
        assert not os.path.exists(out_fail) and not os.path.exists(json_fail)

        # Exit 2: Syntax error E01
        bad_syn = os.path.join(tmp, "bad_syn.bench")
        with open(bad_syn, "w") as f:
            f.write("INPUT(a)\nINPUT(b)\nOUTPUT(y)\ny = BOGUS(a, b)\n")
        r = run(["./fata-g", bad_syn, "--out", out_fail, "--json", json_fail])
        assert r.returncode == 2 and "ERROR E01 line 4:" in r.stderr
        assert not os.path.exists(out_fail) and not os.path.exists(json_fail)

        # Exit 3: Semantic error E07 (loop)
        bad_sem = os.path.join(tmp, "bad_sem.bench")
        with open(bad_sem, "w") as f:
            f.write("INPUT(a)\nOUTPUT(y)\ny = AND(a, y)\n")
        r = run(["./fata-g", bad_sem, "--out", out_fail, "--json", json_fail])
        assert r.returncode == 3 and "ERROR E07 line 3:" in r.stderr
        assert not os.path.exists(out_fail) and not os.path.exists(json_fail)

        # 2. Determinism check on c17 & c432 (ignoring Date and CPU time lines)
        for name in ("c17", "c432"):
            t1, j1 = os.path.join(tmp, f"{name}_1.txt"), os.path.join(tmp, f"{name}_1.json")
            t2, j2 = os.path.join(tmp, f"{name}_2.txt"), os.path.join(tmp, f"{name}_2.json")
            for t, j in ((t1, j1), (t2, j2)):
                r = run(["./fata-g", f"benchmarks/iscas85/{name}.bench", "--seed", "7", "--out", t, "--json", j])
                assert r.returncode == 0, r.stderr
                verify_report_pair(t, j)

            def norm(p):
                return [l for l in open(p) if not l.startswith("Date") and not l.startswith("CPU time")]

            assert norm(t1) == norm(t2), f"Non-deterministic text report on {name}"

        # 3. Test --mode faultsim, --vectors with X bits, --fill zero, --collapse none, --no-drop
        vec_path = os.path.join(tmp, "c17.vecs")
        with open(vec_path, "w") as f:
            f.write("# test vectors\n00000\n11111\n10X01\n01010\n")
        tf, jf = os.path.join(tmp, "fs.txt"), os.path.join(tmp, "fs.json")
        r = run([
            "./fata-g", "benchmarks/iscas85/c17.bench",
            "--mode", "faultsim", "--vectors", vec_path,
            "--collapse", "none", "--fill", "zero", "--no-drop",
            "--out", tf, "--json", jf
        ])
        assert r.returncode == 0, r.stderr
        verify_report_pair(tf, jf, expect_no_drop=True)

        # 4. Run ASan/UBSan binary end-to-end on c17, c432, c499, c880, c1908 (FR8)
        for name in ("c17", "c432", "c499", "c880", "c1908"):
            ta, ja = os.path.join(tmp, f"{name}_asan.txt"), os.path.join(tmp, f"{name}_asan.json")
            r = run(["./fata-g-asan", f"benchmarks/iscas85/{name}.bench", "--out", ta, "--json", ja])
            assert r.returncode == 0, f"ASan failed on {name}: {r.stderr}"
            verify_report_pair(ta, ja)

    print("End-to-end CLI, §8.1/§8.3/§8.4 report, determinism, and ASan tests passed!")


if __name__ == "__main__":
    main()
