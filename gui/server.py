#!/usr/bin/env python3
"""Zero-dependency HTTP backend for the FaTA-G interactive Web GUI.

Invokes the compiled C++ `./fata-g` binary directly so all parsing, E01-E10 diagnostics,
levelization, fault collapsing, PPSFP fault simulation, and PODEM ATPG come straight
from the authoritative C++ engine.
"""

import argparse
import json
import mimetypes
import os
import re
import subprocess
import tempfile
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import unquote, urlparse

ROOT_DIR = Path(__file__).resolve().parent.parent
GUI_DIR = Path(__file__).resolve().parent
BENCH_DIR = ROOT_DIR / "benchmarks" / "iscas85"
BINARY_PATH = ROOT_DIR / "fata-g"

ERROR_RE = re.compile(r"^ERROR\s+(\S+)\s+line\s+(\d+):\s*(.*)$")


def natural_bench_key(name: str):
    m = re.match(r"^([a-zA-Z]+)(\d+)", name)
    if m:
        return (m.group(1), int(m.group(2)), name)
    return (name, 0, name)


def sanitize_filename(name: str, default: str = "circuit.bench") -> str:
    base = Path(name or default).name
    cleaned = re.sub(r"[^A-Za-z0-9_.\-]", "_", base)
    if not cleaned:
        cleaned = default
    if not cleaned.endswith(".bench"):
        cleaned += ".bench"
    return cleaned


def parse_error_output(exit_code: int, stderr_text: str):
    raw = (stderr_text or "").strip()
    first_line = raw.splitlines()[0] if raw else "Unknown error"
    m = ERROR_RE.match(first_line)
    if m:
        return {
            "ok": False,
            "exit_code": exit_code,
            "error_code": m.group(1),
            "error_line": int(m.group(2)),
            "error_message": m.group(3),
            "raw_stderr": raw,
        }
    return {
        "ok": False,
        "exit_code": exit_code,
        "error_code": "ERR",
        "error_line": 0,
        "error_message": first_line,
        "raw_stderr": raw,
    }


def ensure_binary() -> bool:
    return BINARY_PATH.is_file() and os.access(BINARY_PATH, os.X_OK)


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True


class FatagHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        # Keep console output clean and concise.
        print(f"[FaTA-G GUI] {self.address_string()} - {fmt % args}")

    def send_json(self, payload: dict, status: int = HTTPStatus.OK):
        body = json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def send_static_file(self, rel_path: str):
        target = (GUI_DIR / rel_path).resolve()
        if not str(target).startswith(str(GUI_DIR.resolve())) or not target.is_file():
            self.send_error(HTTPStatus.NOT_FOUND, "Not found")
            return
        ctype, _ = mimetypes.guess_type(str(target))
        if not ctype:
            ctype = "application/octet-stream"
        data = target.read_bytes()
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", f"{ctype}; charset=utf-8" if ctype.startswith("text/") or "javascript" in ctype else ctype)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def read_json_body(self):
        length = int(self.headers.get("Content-Length", "0"))
        if length <= 0 or length > 20 * 1024 * 1024:
            return None
        raw = self.rfile.read(length)
        return json.loads(raw.decode("utf-8"))

    def do_GET(self):
        parsed = urlparse(self.path)
        path = unquote(parsed.path)

        if path == "/" or path == "/index.html":
            self.send_static_file("index.html")
            return
        if path in ("/style.css", "/app.js"):
            self.send_static_file(path.lstrip("/"))
            return
        if path in ("/fata-g.js", "/fata-g-wasm-b64.js"):
            # In local server mode, return a no-op script so app.js uses the native C++ HTTP backend cleanly.
            body = b"// Local server mode (native ./fata-g binary)\n"
            self.send_response(HTTPStatus.OK)
            self.send_header("Content-Type", "application/javascript; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)
            return

        if path == "/api/benchmarks":
            items = []
            if BENCH_DIR.is_dir():
                for p in sorted(BENCH_DIR.glob("*.bench"), key=lambda x: natural_bench_key(x.name)):
                    items.append({"name": p.name, "size_bytes": p.stat().st_size})
            self.send_json({"ok": True, "benchmarks": items, "binary_ready": ensure_binary()})
            return

        if path.startswith("/api/benchmark/"):
            name = Path(path[len("/api/benchmark/"):]).name
            target = (BENCH_DIR / name).resolve()
            if not str(target).startswith(str(BENCH_DIR.resolve())) or not target.is_file():
                self.send_json({"ok": False, "error_message": f"Benchmark '{name}' not found"}, HTTPStatus.NOT_FOUND)
                return
            self.send_json({"ok": True, "name": target.name, "text": target.read_text(encoding="utf-8", errors="replace")})
            return

        self.send_error(HTTPStatus.NOT_FOUND, "Not found")

    def do_POST(self):
        parsed = urlparse(self.path)
        path = unquote(parsed.path)

        if not ensure_binary():
            self.send_json(
                {"ok": False, "error_code": "BUILD", "error_line": 0, "error_message": "C++ binary ./fata-g not found. Run `make` first."},
                HTTPStatus.INTERNAL_SERVER_ERROR,
            )
            return

        try:
            payload = self.read_json_body()
        except Exception as exc:
            self.send_json({"ok": False, "error_message": f"Invalid JSON request: {exc}"}, HTTPStatus.BAD_REQUEST)
            return
        if not isinstance(payload, dict):
            self.send_json({"ok": False, "error_message": "Empty or invalid request body"}, HTTPStatus.BAD_REQUEST)
            return

        if path == "/api/parse":
            self.handle_parse(payload)
            return
        if path == "/api/run":
            self.handle_run(payload)
            return

        self.send_error(HTTPStatus.NOT_FOUND, "Not found")

    def handle_parse(self, payload: dict):
        bench_text = payload.get("bench_text", "")
        fname = sanitize_filename(payload.get("name", "circuit.bench"))
        collapse = "none" if payload.get("collapse") == "none" else "equiv"

        with tempfile.TemporaryDirectory(prefix="fatag_gui_") as tmp:
            bench_path = Path(tmp) / fname
            graph_path = Path(tmp) / "graph.json"
            bench_path.write_text(bench_text, encoding="utf-8")

            cmd = [
                str(BINARY_PATH),
                str(bench_path),
                "--collapse", collapse,
                "--parse-only",
                "--graph-json", str(graph_path),
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
            if proc.returncode != 0:
                self.send_json(parse_error_output(proc.returncode, proc.stderr))
                return

            graph = json.loads(graph_path.read_text(encoding="utf-8"))
            self.send_json({"ok": True, "graph": graph})

    def handle_run(self, payload: dict):
        bench_text = payload.get("bench_text", "")
        fname = sanitize_filename(payload.get("name", "circuit.bench"))
        mode = "faultsim" if payload.get("mode") == "faultsim" else "atpg"
        collapse = "none" if payload.get("collapse") == "none" else "equiv"
        fill = "zero" if payload.get("fill") == "zero" else "random"
        no_drop = bool(payload.get("no_drop", False))
        vectors_text = payload.get("vectors_text", "") or ""

        try:
            seed = int(payload.get("seed", 1))
            backtrack_limit = int(payload.get("backtrack_limit", 1000))
            time_limit = float(payload.get("time_limit", 60.0))
        except (TypeError, ValueError):
            self.send_json({"ok": False, "error_code": "CLI", "error_line": 0, "error_message": "Invalid numeric option"}, HTTPStatus.BAD_REQUEST)
            return

        with tempfile.TemporaryDirectory(prefix="fatag_gui_") as tmp:
            bench_path = Path(tmp) / fname
            out_path = Path(tmp) / "report.txt"
            json_path = Path(tmp) / "report.json"
            graph_path = Path(tmp) / "graph.json"
            bench_path.write_text(bench_text, encoding="utf-8")

            cmd = [
                str(BINARY_PATH),
                str(bench_path),
                "--mode", mode,
                "--collapse", collapse,
                "--fill", fill,
                "--seed", str(seed),
                "--backtrack-limit", str(backtrack_limit),
                "--time-limit", str(time_limit),
                "--out", str(out_path),
                "--json", str(json_path),
                "--graph-json", str(graph_path),
            ]
            if no_drop:
                cmd.append("--no-drop")
            if vectors_text.strip() or mode == "faultsim":
                vec_path = Path(tmp) / "vectors.txt"
                vec_path.write_text(vectors_text, encoding="utf-8")
                cmd.extend(["--vectors", str(vec_path)])

            timeout_sec = max(15.0, min(180.0, time_limit + 15.0))
            try:
                proc = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout_sec)
            except subprocess.TimeoutExpired:
                self.send_json({"ok": False, "error_code": "TIMEOUT", "error_line": 0, "error_message": "Subprocess wall-clock timeout exceeded"})
                return

            if proc.returncode != 0:
                self.send_json(parse_error_output(proc.returncode, proc.stderr))
                return

            graph = json.loads(graph_path.read_text(encoding="utf-8"))
            report_json = json.loads(json_path.read_text(encoding="utf-8"))
            report_text = out_path.read_text(encoding="utf-8")
            self.send_json({
                "ok": True,
                "graph": graph,
                "report_json": report_json,
                "report_text": report_text,
            })


def main():
    parser = argparse.ArgumentParser(description="FaTA-G Interactive Web GUI Server")
    parser.add_argument("--host", default=os.environ.get("HOST", "127.0.0.1"), help="Bind host (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=int(os.environ.get("PORT", "8080")), help="Bind port (default: 8080)")
    args = parser.parse_args()

    server = ReusableThreadingHTTPServer((args.host, args.port), FatagHandler)
    print(f"FaTA-G GUI running at http://{args.host}:{args.port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nShutting down FaTA-G GUI server.")
        server.server_close()


if __name__ == "__main__":
    main()
