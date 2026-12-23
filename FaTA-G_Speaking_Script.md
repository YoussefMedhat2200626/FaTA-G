# FaTA-G Presentation Speaking Script (12 Slides · ~11 Minutes)

Modeled on the 5-member modular ownership structure of **FaTA-G** (`github.com/YoussefMedhat2200626/FaTA-G`).

---

## Slide 1 — Cover (`FaTA-G Workbench`) · ~0:30 · Member 1
> Welcome everyone. Today we are presenting **FaTA-G** — our Fault Analysis and Test Pattern Generation tool built completely in **pure C++20** for combinational ISCAS `.bench` netlists. We divided the project cleanly across five modules, from parsing and fault collapsing to PPSFP fault simulation, PODEM ATPG, and dual native Qt 6 / WebAssembly GUIs.

## Slide 2 — End-to-End Pure C++20 Pipeline · ~0:55 · Member 1
> Here is the full pipeline. Every stage passes clean in-memory C++ structs directly to the next—zero Python files remain in the repository. The exact same 8 core source files power our CLI binary, our 1.8 MB native Qt 6 desktop app, and our browser-based WebAssembly release. Using C++20 and 64-bit word-parallelism lets us solve all 11 ISCAS'85 benchmarks in just **0.65 seconds** of total CPU time, verified clean under AddressSanitizer and UndefinedBehaviorSanitizer.

## Slide 3 — Types of Parsers & Why FaTA-G Chose Two-Pass · ~1:15 · Member 1
> Before diving into the code, let's look at parser types. Full programming languages and nested HDLs need **LL(1) recursive descent** or **LR/Bison** shift-reduce parsers because expressions nest arbitrarily. However, ISCAS `.bench` is a strictly **flat** format—each line is either `INPUT(net)`, `OUTPUT(net)`, or `out = GATE(in1, in2, ...)`, and nested gate calls are illegal. That makes it a **regular, non-nested grammar** (technically LL(2) as written, LL(1) after left-factoring).
>
> So instead of building an unnecessary parse tree or AST, we wrote a **hand-written, two-pass, line-oriented deterministic parser** in C++20. Why two passes? Because `.bench` files allow **forward references**—a gate can reference a net defined on a later line. Pass 1 sweeps every line to validate syntax and collect declarations; Pass 2 resolves every net name to an integer ID and builds the circuit DAG.

## Slide 4 — Two-Pass `.bench` Parser & `E01–E10` Diagnostics · ~0:50 · Member 1
> Our parser supports case-insensitive gate keywords (including `BUF`), case-sensitive net names, and `#` comments. It enforces all ten error codes `E01` through `E10` with strict exit codes `0` through `3`, and never writes partial report files on failure. As you can see in the live Qt 6 screenshot, introducing a typo like `10 = and((1, 3)` immediately triggers the red `E02 (exit 2)` banner and highlights line 10 in the editor gutter.

## Slide 5 — Circuit DAG, Levelization & Cycle Detection · ~0:55 · Member 1
> Next, `circuit.cpp` turns raw declarations into a validated **DAG**—a Directed Acyclic Graph. Combinational circuits cannot contain cycles because feedback oscillates or creates latches, making levelized evaluation impossible. We run **Kahn's topological sort** to assign level 0 to primary inputs and `1 + max(input levels)` to each gate. If any gates remain unvisited, an iterative 3-color DFS locates the loop (`E07`) without risking stack overflow. On `c17.bench`, this produces 5 PIs, 2 POs, 6 NAND gates, 11 stems, and 6 fanout branches—**17 total fault lines**, which is why the circuit is named `c17`.

## Slide 6 — Multi-Valued Simulation & Equivalence Collapsing · ~1:00 · Member 2
> Stage 2 handles both logic simulation and fault list generation. We implement 2-valued, 3-valued (`0/1/X`), 9-valued dual-rail `(good, faulty)`, and 64-bit word-parallel evaluators, alongside a deterministic `xoshiro256**` PRNG for reproducible X-filling.
>
> For fault modeling, we enumerate both `SA0` and `SA1` on every stem and branch (`2 × lines`), then apply **Union-Find structural equivalence collapsing** in topological order. On all six published ISCAS'85 reference circuits—from `c17` (22) up to `c6288` (7,744)—our collapsed counts match with **0.00% difference**.

## Slide 7 — 64-Bit PPSFP Fault Simulator · ~0:55 · Member 3
> Stage 3 is our **Parallel-Pattern Single-Fault Propagation (PPSFP)** fault simulator. We pack 64 test patterns into each `uint64_t` word, simulate the good circuit once, then inject one fault at a time across all 64 patterns simultaneously. Two optimizations make it fast: **levelized event buckets** evaluate each gate inside the difference cone at most once, and a monotonic **timestamp counter** (`cur_stamp_`) resets faulty state in **O(1)** time. Checking detection is just a bitwise XOR across the primary outputs.

## Slide 8 — PODEM ATPG, SCOAP & Redundancy Proofs · ~1:05 · Member 4
> Stage 4 generates deterministic test patterns for every remaining fault. First, seed and random PPSFP batches drop roughly 95% of easy faults. For the hard ones, we compute **SCOAP** controllability and observability (`CC0`, `CC1`, `CO`), run **structural post-dominator & SOCRATES-style mandatory implications** (which prove all 8 redundancies in `c499` and `c1355` in zero backtracks), and run an **iterative 9-valued PODEM** search with an explicit undo trail. Finally, we X-fill and apply reverse-order compaction.
>
> In the Qt 6 screenshot, clicking fault **`F007: 3->10 SA1`** highlights the red fault injection branch, loads detecting vector `v001 (10011)`, and illuminates the glowing orange `D` to `D̄` path straight to primary output `22`.

## Slide 9 — Parser Inspector, SCOAP Metrics & Live PI Toggles · ~0:45 · Member 5
> Clicking any gate, input, output, or wire opens the **Parser Inspector**, highlights the exact source line, and distinguishes the **Driver Gate** from the **Fault Sink Gate** when inspecting branch faults. You can also see live SCOAP metrics and toggle any primary input (`X → 0 → 1 → X`) to re-simulate the schematic immediately. Our Sugiyama dummy-lane layout and interval-packed orthogonal channels ensure zero wires ever cross over gate bodies.

## Slide 10 — Full ISCAS'85 Coverage & Runtime Results · ~0:50 · Member 4
> Across all 11 ISCAS'85 benchmarks under default settings (`--seed 1 --backtrack-limit 1000 --time-limit 60`), **6 of 11 circuits reach 100.00% Test Coverage** with zero aborted faults, and total CPU time across the entire suite is just **0.65 seconds**. On the right you can see `c432.bench` rendered in Qt 6—all 160 gates, 17 levels, `99.24% FC`, `99.43% TC`, and scrollable per-level coverage charts.

## Slide 11 — Pure C++20 Desktop App & Zero-Python Web Release · ~0:40 · Member 5
> FaTA-G ships with two zero-Python frontends sharing the same visual design: our native **Qt 6 desktop workbench** (`make gui`, linking the engine directly in-process), and our static **WebAssembly web release** hosted free on Hugging Face Space and GitHub Pages. Both support deterministic TXT, JSON, PNG, and vector SVG exports.

## Slide 12 — Self-Audit, Pure C++20 Tests & Live Links · ~0:45 · Member 5
> Finally, our reporter formats every percentage using exact **integer half-up rounding** to avoid floating-point drift, and runs a built-in **§8.3 consistency audit** (`D + U + A == total`, `FC ≤ TC ≤ AE`, vector width checks) before writing any report. All **7 pure C++20 test suites**—including our end-to-end CLI and ASan/UBSan test—pass with zero warnings. Thank you for listening—we're happy to take questions or run a live demo.
