---
title: FaTA-G Workbench
emoji: ⚡
colorFrom: blue
colorTo: indigo
sdk: docker
app_port: 7860
pinned: false
---

# FaTA-G: Fault Analysis and Test Pattern Generation Tool

**FaTA-G** (`fata-g`) is a modular C++20 EDA tool for combinational gate-level netlists in ISCAS `.bench` format. It parses and validates netlists, performs 2-valued, 3-valued, and 64-bit word-parallel logic simulation, models single stuck-at faults (`SA0`/`SA1`) across stems and fanout branches, applies normative structural equivalence collapsing, runs fast 64-bit Parallel-Pattern Single-Fault Propagation (PPSFP) fault simulation, generates deterministic test patterns with redundancy proofs via SCOAP-guided PODEM, and emits deterministic text and JSON reports.

---

## Build & Test (Single Command)

Requires `g++` (C++20, tested with GCC 13.3) and `make` (no external libraries for CLI/tests). The native desktop GUI additionally requires `qt6-base-dev` and `cmake`.

```bash
# Build optimized release binary (./fata-g)
make

# Build AddressSanitizer + UndefinedBehaviorSanitizer binary (./fata-g-asan)
make asan

# Run all pure C++20 unit, oracle, benchmark, CLI, report, determinism, and ASan/UBSan tests
make test

# Build & launch native Qt 6 C++20 desktop workbench (in-process engine, zero Python)
make gui

# Build only the Qt 6 desktop binary (./build/qt/fata-g-qt)
make qt-gui

# Clean build artifacts
make clean
```

---

## Usage

```bash
./fata-g <netlist.bench> [options]
```

### CLI Options

| Option | Default | Description |
|---|---|---|
| `--mode atpg\|faultsim` | `atpg` | Execution mode (`faultsim` requires `--vectors`) |
| `--vectors <file>` | none | Input vector file (`0`/`1`/`X` per PI, `#` comments allowed) |
| `--out <report.txt>` | `<netlist>.report.txt` | Plain-text report path |
| `--json <report.json>` | `<netlist>.report.json` | JSON companion report path |
| `--collapse equiv\|none` | `equiv` | Structural equivalence collapsing or uncollapsed evaluation |
| `--fill random\|zero` | `random` | X-fill policy for ATPG cubes and `X` bits in vector files |
| `--seed <int>` | `1` | Deterministic PRNG seed |
| `--backtrack-limit <int>` | `1000` | Per-fault PODEM backtrack limit |
| `--time-limit <sec>` | `60` | Total process CPU time budget (user + system seconds) |
| `--no-drop` | off | Disable fault dropping to record all detecting vectors |

### Exit Codes

- `0`: Success (including runs that hit backtrack/time limits; unfinished faults are reported as `Aborted`)
- `1`: CLI usage or file I/O error
- `2`: Netlist syntax error (`E01`, `E02`, `E03`, `E10`)
- `3`: Netlist semantic error (`E04`, `E05`, `E06`, `E07`, `E08`, `E09`)

### Examples

```bash
# Run deterministic ATPG on c17 (writes c17.report.txt and c17.report.json)
./fata-g benchmarks/iscas85/c17.bench --out c17.report.txt --json c17.report.json

# Run ATPG on c499 with custom seed and backtrack limit
./fata-g benchmarks/iscas85/c499.bench --seed 42 --backtrack-limit 2000

# Run uncollapsed fault simulation with full detection table (--no-drop)
./fata-g benchmarks/iscas85/c17.bench --mode faultsim --vectors my.vecs --collapse none --fill zero --no-drop
```

---

## Architecture (FR10)

| Module | Files | Responsibility |
|---|---|---|
| CLI | `include/cli.hpp`, `src/cli.cpp` | Argument parsing, defaults, validation |
| Circuit Graph | `include/circuit.hpp`, `src/circuit.cpp` | Net/Gate/Fanout representation, Kahn levelization, iterative DFS cycle detection (`E07`) |
| Parser | `include/parser.hpp`, `src/parser.cpp` | ISCAS `.bench` parsing, forward references, `E01`–`E10` diagnostics |
| Logic & Simulator | `include/logic.hpp`, `include/simulator.hpp`, `src/simulator.cpp` | 2-valued, 3-valued, 9-valued dual-rail, and 64-bit word-parallel simulation; vector loader |
| Fault Engine | `include/fault.hpp`, `src/fault.cpp` | Stem/branch line enumeration, SA0/SA1 fault list, Union-Find equivalence collapsing |
| Fault Simulator | `include/fault_sim.hpp`, `src/fault_sim.cpp` | 64-bit Parallel-Pattern Single-Fault Propagation (PPSFP) with timestamped event-driven queues |
| ATPG Engine | `include/atpg.hpp`, `src/atpg.cpp` | Random+PPSFP phase, SCOAP metrics, iterative 9-valued PODEM, post-dominator mandatory assignments, X-fill, reverse-order compaction |
| Reporter | `include/reporter.hpp`, `src/reporter.cpp` | Deterministic text report (`§8.1–8.2`), JSON companion (`§8.4`), half-up rounding, `§8.3` consistency verification, `--graph-json` export |
| Native Desktop GUI | `CMakeLists.txt`, `qt/` | Pure C++20 Qt 6 (`Qt6::Widgets`) desktop workbench linking the engine directly in-process: IEEE schematic, orthogonal routing, live 9-valued overlays, KPI charts, fault/vector tables, report viewer |
| Static Web/WASM GUI | `src/wasm_bridge.cpp`, `gui/index.html`, `gui/style.css`, `gui/app.js` | Zero-Python browser workbench powered by the C++20 engine compiled to WebAssembly (GitHub Pages / HF Static Space) |

---

## Algorithms Implemented

1. **Netlist Parsing & Levelization**: Two-pass resolution supporting forward references, case-insensitive keywords/gates (`AND`, `OR`, `NAND`, `NOR`, `XOR`, `XNOR`, `NOT`, `BUFF`/`BUF`), case-sensitive net identifiers, and strict `E01`–`E10` diagnostics. Kahn's topological sort assigns PI level `0` and gate level `1 + max(input levels)`; remaining unvisited gates trigger an iterative 3-color DFS to locate a combinational loop (`E07`) without recursion depth limits.
2. **Fault Modeling & Structural Equivalence Collapsing**: Every net is a stem, and every fanout connection (including PO taps) of a net with fanout `> 1` is an additional branch (`lines = nets + branches`, `uncollapsed = 2 × lines`). Union-Find in topological order collapses structural equivalences (`AND/NAND` input `SA0`, `OR/NOR` input `SA1`, `NOT`/`BUFF` input/output pairs; none for `XOR`/`XNOR`), deterministically retaining the input-side representative (first input in netlist order on ties).
3. **Fault Simulation (PPSFP)**: Batches up to 64 vectors into `uint64_t` bit-parallel words, runs one good-machine pass, and propagates each activated fault strictly within its active difference cone using levelized buckets and per-fault timestamps (avoiding full-circuit array copies).
4. **Deterministic ATPG (PODEM + SCOAP + Mandatory Assignments)**:
   - **Phase 1–2**: Simulates optional seed vectors followed by deterministic random 64-vector batches (seeded via `xoshiro256**`) to drop easy-to-test faults rapidly.
   - **Phase 3 (PODEM)**: Uses an iterative (stack-safe) 9-valued dual-rail `(good, faulty)` PODEM engine with incremental trail-based implication/unwinding. Before branching on a fault, computes structural post-dominators and iterates SOCRATES-style mandatory forward/backward implications and blocked-cone X-path checks—proving many reconvergent redundancies in 0 backtracks. During search, uses SCOAP (`CC0`, `CC1`, `CO`) for minimum-observability D-frontier selection, fail-first side-input/mandatory ordering, and controllability-guided backtracing. Exhausting the search tree without hitting `--backtrack-limit` or `--time-limit` formally proves the fault `Undetectable`.
   - **Phase 4–5**: Applies `--fill random|zero` to PODEM cubes with immediate collateral fault dropping, compacts patterns via reverse-order fault simulation, and runs a final verification pass for the detection table.

---

## ISCAS'85 Benchmark Results (Default Settings: `--seed 1 --backtrack-limit 1000 --time-limit 60`)

| Circuit | PIs | POs | Gates | Lines | Uncollapsed | Collapsed | D | U | A | FC (%) | TC (%) | AE (%) | Patterns (Before→After) | CPU (s) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `c17` | 5 | 2 | 6 | 17 | 34 | 22 | 22 | 0 | 0 | 100.00 | 100.00 | 100.00 | 8→6 | 0.00 |
| `c432` | 36 | 7 | 160 | 432 | 864 | 524 | 520 | 1 | 3 | 99.24 | 99.43 | 99.43 | 79→56 | 0.01 |
| `c499` | 41 | 32 | 202 | 499 | 998 | 758 | 750 | 8 | 0 | 98.94 | 100.00 | 100.00 | 76→55 | 0.00 |
| `c880` | 60 | 26 | 383 | 880 | 1760 | 942 | 942 | 0 | 0 | 100.00 | 100.00 | 100.00 | 110→69 | 0.00 |
| `c1355` | 41 | 32 | 546 | 1355 | 2710 | 1574 | 1566 | 8 | 0 | 99.49 | 100.00 | 100.00 | 112→87 | 0.01 |
| `c1908` | 33 | 25 | 880 | 1908 | 3816 | 1879 | 1870 | 7 | 2 | 99.52 | 99.89 | 99.89 | 183→123 | 0.02 |
| `c2670` | 233 | 140 | 1193 | 2670 | 5340 | 2747 | 2630 | 86 | 31 | 95.74 | 98.84 | 98.87 | 184→118 | 0.11 |
| `c3540` | 50 | 22 | 1669 | 3540 | 7080 | 3428 | 3291 | 131 | 6 | 96.00 | 99.82 | 99.82 | 270→173 | 0.07 |
| `c5315` | 178 | 123 | 2307 | 5315 | 10630 | 5350 | 5291 | 59 | 0 | 98.90 | 100.00 | 100.00 | 226→145 | 0.02 |
| `c6288` | 32 | 32 | 2416 | 6288 | 12576 | 7744 | 7710 | 34 | 0 | 99.56 | 100.00 | 100.00 | 52→40 | 0.09 |
| `c7552` | 207 | 108 | 3512 | 7552 | 15104 | 7550 | 7415 | 77 | 58 | 98.21 | 99.22 | 99.23 | 347→224 | 0.32 |
