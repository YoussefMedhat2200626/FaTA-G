(() => {
  "use strict";

  const SVG_NS = "http://www.w3.org/2000/svg";
  const MAX_AUTO_RENDER_GATES = 260;

  const state = {
    currentName: "c17.bench",
    graph: null,
    reportJson: null,
    reportText: "",
    reportViewMode: "txt",
    selectedNetId: null,
    selectedGateId: null,
    selectedFaultRow: null,
    activeVectorId: null,
    activePiValues: null, // array of '0' | '1' | 'X' matching graph.pi_nets
    activeFault: null,    // { lineObj, stuckVal: '0'|'1', faultId, status }
    simGood: null,        // array of '0'|'1'|'X' per net_id
    simFaulty: null,      // array of '0'|'1'|'X' per net_id
    visibleGateSet: null, // null = auto/all, Set<int> = cone subset
    forceRenderAll: false,
    errorLines: new Set(),
    highlightLine: 0,
    layout: null,
    view: { tx: 24, ty: 24, scale: 1 },
  };

  // DOM helpers
  const $ = (id) => document.getElementById(id);
  const el = {
    benchmarkSelect: $("benchmarkSelect"),
    fileUpload: $("fileUpload"),
    btnParse: $("btnParse"),
    btnRun: $("btnRun"),
    errorBanner: $("errorBanner"),
    errorBadge: $("errorBadge"),
    errorText: $("errorText"),
    errorList: $("errorList"),
    btnDismissError: $("btnDismissError"),
    netlistFilename: $("netlistFilename"),
    lineNumbers: $("lineNumbers"),
    benchEditor: $("benchEditor"),
    optMode: $("optMode"),
    optCollapse: $("optCollapse"),
    optFill: $("optFill"),
    optSeed: $("optSeed"),
    optBacktrack: $("optBacktrack"),
    optTimeLimit: $("optTimeLimit"),
    optNoDrop: $("optNoDrop"),
    vectorsInput: $("vectorsInput"),
    graphStatsBadge: $("graphStatsBadge"),
    nodeSearch: $("nodeSearch"),
    btnFocusCone: $("btnFocusCone"),
    btnShowAll: $("btnShowAll"),
    btnZoomOut: $("btnZoomOut"),
    btnZoomFit: $("btnZoomFit"),
    btnZoomIn: $("btnZoomIn"),
    btnClearOverlay: $("btnClearOverlay"),
    btnExportSvg: $("btnExportSvg"),
    overlayBar: $("overlayBar"),
    overlayDesc: $("overlayDesc"),
    largeCircuitNotice: $("largeCircuitNotice"),
    largeCircuitMsg: $("largeCircuitMsg"),
    btnForceRenderAll: $("btnForceRenderAll"),
    viewport: $("schematicViewport"),
    svg: $("schematicSvg"),
    panZoom: $("svgPanZoom"),
    layerGrid: $("layerGrid"),
    layerWires: $("layerWires"),
    layerJunctions: $("layerJunctions"),
    layerNodes: $("layerNodes"),
    layerBadges: $("layerBadges"),
    kpiFC: $("kpiFC"),
    kpiTC: $("kpiTC"),
    kpiAE: $("kpiAE"),
    kpiDUA: $("kpiDUA"),
    kpiPats: $("kpiPats"),
    kpiCpu: $("kpiCpu"),
    chartGates: $("chartGates"),
    chartDriver: $("chartDriver"),
    chartLevel: $("chartLevel"),
    inspectorDetails: $("inspectorDetails"),
    piToggleBar: $("piToggleBar"),
    btnPiAll0: $("btnPiAll0"),
    btnPiAll1: $("btnPiAll1"),
    btnPiAllX: $("btnPiAllX"),
    faultTabCount: $("faultTabCount"),
    vecTabCount: $("vecTabCount"),
    faultSearch: $("faultSearch"),
    faultStatusFilter: $("faultStatusFilter"),
    faultTypeFilter: $("faultTypeFilter"),
    faultTableBody: $("faultTableBody"),
    vectorList: $("vectorList"),
    btnShowTxtReport: $("btnShowTxtReport"),
    btnShowJsonReport: $("btnShowJsonReport"),
    btnDownloadTxt: $("btnDownloadTxt"),
    btnDownloadJson: $("btnDownloadJson"),
    reportPreview: $("reportPreview"),
  };

  // ---------- Line Numbers & Error Banner ----------

  function updateLineNumbers() {
    const lines = el.benchEditor.value.split("\n").length;
    const parts = [];
    for (let i = 1; i <= lines; i++) {
      if (state.errorLines.has(i)) {
        parts.push(`<div class="ln err-ln">${i}</div>`);
      } else if (i === state.highlightLine) {
        parts.push(`<div class="ln hl-ln">${i}</div>`);
      } else {
        parts.push(`<div class="ln">${i}</div>`);
      }
    }
    el.lineNumbers.innerHTML = parts.join("");
    el.lineNumbers.scrollTop = el.benchEditor.scrollTop;
  }

  function scrollToEditorLine(lineNo) {
    if (!lineNo || lineNo < 1) return;
    state.highlightLine = lineNo;
    updateLineNumbers();
    const targetTop = Math.max(0, (lineNo - 4) * 18);
    el.benchEditor.scrollTop = targetTop;
    el.lineNumbers.scrollTop = targetTop;
  }

  function showError(code, line, exitCode, message) {
    showErrors([{ code, line: line || 0, exit_code: exitCode || 0, message }]);
  }

  function showErrors(errors) {
    const list = (errors || []).slice().sort((a, b) => (a.line || 0) - (b.line || 0));
    state.errorLines = new Set(list.map((e) => e.line || 0).filter((ln) => ln > 0));
    updateLineNumbers();

    const firstLine = list.map((e) => e.line || 0).find((ln) => ln > 0) || 0;
    if (firstLine > 0) {
      el.benchEditor.scrollTop = Math.max(0, (firstLine - 4) * 18);
      el.lineNumbers.scrollTop = el.benchEditor.scrollTop;
    }

    if (list.length <= 1) {
      const e = list[0] || { code: "ERR", line: 0, exit_code: 0, message: "Unknown error" };
      el.errorBadge.textContent = e.exit_code ? `${e.code} (exit ${e.exit_code})` : e.code;
      el.errorText.textContent = e.line > 0 ? `line ${e.line}: ${e.message}` : e.message;
      if (el.errorList) {
        el.errorList.innerHTML = "";
        el.errorList.classList.add("hidden");
      }
    } else {
      el.errorBadge.textContent = `${list.length} ERRORS`;
      el.errorText.textContent = `Found ${list.length} errors — click any error below to jump to its line:`;
      if (el.errorList) {
        el.errorList.innerHTML = list.map((e) => {
          const ln = e.line || 0;
          const prefix = ln > 0 ? `[${escapeHtml(e.code)}] line ${ln}: ` : `[${escapeHtml(e.code)}] `;
          return `<li data-line="${ln}">${prefix}${escapeHtml(e.message)}</li>`;
        }).join("");
        el.errorList.querySelectorAll("li").forEach((li) => {
          li.addEventListener("click", () => {
            const ln = Number(li.dataset.line || 0);
            if (ln > 0) scrollToEditorLine(ln);
          });
        });
        el.errorList.classList.remove("hidden");
      }
    }
    el.errorBanner.classList.remove("hidden");
  }

  function clearError() {
    state.errorLines.clear();
    updateLineNumbers();
    if (el.errorList) {
      el.errorList.innerHTML = "";
      el.errorList.classList.add("hidden");
    }
    el.errorBanner.classList.add("hidden");
  }

  // ---------- 3-Valued & 9-Valued Live Logic Evaluation (using parser's topo_gates) ----------

  function not3(v) {
    if (v === "0") return "1";
    if (v === "1") return "0";
    return "X";
  }

  function evalGate3(type, vals) {
    if (type === "AND" || type === "NAND") {
      let hasX = false;
      for (const v of vals) {
        if (v === "0") return type === "AND" ? "0" : "1";
        if (v === "X") hasX = true;
      }
      if (hasX) return "X";
      return type === "AND" ? "1" : "0";
    }
    if (type === "OR" || type === "NOR") {
      let hasX = false;
      for (const v of vals) {
        if (v === "1") return type === "OR" ? "1" : "0";
        if (v === "X") hasX = true;
      }
      if (hasX) return "X";
      return type === "OR" ? "0" : "1";
    }
    if (type === "NOT") return not3(vals[0]);
    if (type === "BUFF") return vals[0];
    if (type === "XOR" || type === "XNOR") {
      let p = 0;
      for (const v of vals) {
        if (v === "X") return "X";
        if (v === "1") p ^= 1;
      }
      if (type === "XNOR") p ^= 1;
      return p ? "1" : "0";
    }
    return "X";
  }

  function recomputeLiveSimulation() {
    const g = state.graph;
    if (!g || !state.activePiValues) {
      state.simGood = null;
      state.simFaulty = null;
      updateOverlayBar();
      return;
    }

    const nNets = g.nets.length;
    const good = new Array(nNets).fill("X");
    for (let i = 0; i < g.pi_nets.length; i++) {
      good[g.pi_nets[i]] = state.activePiValues[i] || "X";
    }
    for (const gid of g.topo_gates) {
      const gate = g.gates[gid];
      const ins = gate.input_nets.map((nid) => good[nid]);
      good[gate.output_net] = evalGate3(gate.type, ins);
    }
    state.simGood = good;

    if (!state.activeFault) {
      state.simFaulty = null;
    } else {
      const line = state.activeFault.lineObj;
      const sa = state.activeFault.stuckVal;
      const faulty = new Array(nNets).fill("X");
      for (let i = 0; i < g.pi_nets.length; i++) {
        faulty[g.pi_nets[i]] = state.activePiValues[i] || "X";
      }
      if (!line.is_branch && g.nets[line.net_id].is_pi) {
        faulty[line.net_id] = sa;
      }
      for (const gid of g.topo_gates) {
        const gate = g.gates[gid];
        const ins = gate.input_nets.map((nid, idx) => {
          if (line.is_branch && !line.is_po_tap && line.sink_gate === gid && line.sink_input_idx === idx) {
            return sa;
          }
          return faulty[nid];
        });
        let out = evalGate3(gate.type, ins);
        if (!line.is_branch && gate.output_net === line.net_id) {
          out = sa;
        }
        faulty[gate.output_net] = out;
      }
      state.simFaulty = faulty;
    }

    updateOverlayBar();
  }

  function formatDualSymbol(gv, fv) {
    if (!fv || gv === fv) return gv;
    if (gv === "1" && fv === "0") return "D";
    if (gv === "0" && fv === "1") return "D\u0304";
    return `${gv}/${fv}`;
  }

  function wireClassForVal(gv, fv) {
    if (!gv) return "";
    if (fv && ((gv === "1" && fv === "0") || (gv === "0" && fv === "1"))) return "wire-val-d";
    if (gv === "0") return "wire-val-0";
    if (gv === "1") return "wire-val-1";
    return "wire-val-x";
  }

  function updateOverlayBar() {
    const hasOverlay = Boolean(state.activePiValues || state.activeFault);
    el.overlayBar.classList.toggle("hidden", !hasOverlay);
    el.btnClearOverlay.classList.toggle("hidden", !hasOverlay);
    if (!hasOverlay) return;

    const parts = [];
    if (state.activeFault) {
      const f = state.activeFault;
      parts.push(`Fault ${f.faultId}: ${f.lineObj.name} SA${f.stuckVal} [${f.status}]`);
    }
    if (state.activeVectorId && state.activePiValues) {
      const bits = state.activePiValues.join("");
      const preview = bits.length > 36 ? bits.slice(0, 36) + "..." : bits;
      parts.push(`Vector ${state.activeVectorId} (${preview})`);
    } else if (state.activePiValues) {
      parts.push("Custom Interactive PI Vector");
    }
    el.overlayDesc.textContent = parts.join("   |   ");
  }

  // ---------- Cone-of-Influence Filtering ----------

  function computeConeGates(netId) {
    const g = state.graph;
    const gateSet = new Set();
    if (!g || netId == null || netId < 0 || netId >= g.nets.length) return gateSet;

    // Fanin BFS
    const seenIn = new Set([netId]);
    const qIn = [netId];
    while (qIn.length) {
      const u = qIn.shift();
      const drv = g.nets[u].driver_gate;
      if (drv >= 0) {
        gateSet.add(drv);
        for (const inp of g.gates[drv].input_nets) {
          if (!seenIn.has(inp)) {
            seenIn.add(inp);
            qIn.push(inp);
          }
        }
      }
    }

    // Fanout BFS
    const seenOut = new Set([netId]);
    const qOut = [netId];
    while (qOut.length) {
      const u = qOut.shift();
      for (const fo of g.nets[u].fanouts) {
        if (fo.gate_id >= 0) {
          gateSet.add(fo.gate_id);
          const out = g.gates[fo.gate_id].output_net;
          if (!seenOut.has(out)) {
            seenOut.add(out);
            qOut.push(out);
          }
        }
      }
    }
    return gateSet;
  }

  // ---------- IEEE Logic Gate SVG Builders ----------

  function svgEl(tag, attrs = {}) {
    const node = document.createElementNS(SVG_NS, tag);
    for (const [k, v] of Object.entries(attrs)) {
      node.setAttribute(k, String(v));
    }
    return node;
  }

  function buildGateSymbol(type, w, h) {
    const g = svgEl("g");
    const cy = h / 2;
    const hasBubble = type === "NAND" || type === "NOR" || type === "XNOR" || type === "NOT";
    const bodyW = hasBubble ? w - 10 : w - 2;
    const r = Math.min(h / 2, bodyW * 0.48);

    if (type === "AND" || type === "NAND") {
      const straightX = bodyW - r;
      const d = `M 0,0 L ${straightX},0 A ${r},${cy} 0 0 1 ${straightX},${h} L 0,${h} Z`;
      g.appendChild(svgEl("path", { d, class: "gate-body" }));
    } else if (type === "OR" || type === "NOR" || type === "XOR" || type === "XNOR") {
      const isXor = type === "XOR" || type === "XNOR";
      const x0 = isXor ? 7 : 0;
      const curveIn = x0 + 13;
      const midX = x0 + (bodyW - x0) * 0.48;
      const d = `M ${x0},0 Q ${curveIn},${cy} ${x0},${h} L ${midX},${h} Q ${bodyW - 6},${h - 2} ${bodyW},${cy} Q ${bodyW - 6},2 ${midX},0 Z`;
      g.appendChild(svgEl("path", { d, class: "gate-body" }));
      if (isXor) {
        const arc = `M 0,0 Q 13,${cy} 0,${h}`;
        g.appendChild(svgEl("path", { d: arc, fill: "none", stroke: "#60a5fa", "stroke-width": 2.1 }));
      }
    } else {
      // NOT / BUFF triangle
      const d = `M 2,3 L ${bodyW},${cy} L 2,${h - 3} Z`;
      g.appendChild(svgEl("path", { d, class: "gate-body" }));
    }

    if (hasBubble) {
      g.appendChild(svgEl("circle", { cx: bodyW + 5, cy, r: 4.5, class: "gate-body" }));
    }

    const labelX = (type === "NOT" || type === "BUFF") ? bodyW * 0.36 : bodyW * 0.45;
    const lbl = svgEl("text", { x: labelX, y: cy + 3.5, class: "gate-type-label" });
    lbl.textContent = type;
    g.appendChild(lbl);

    return g;
  }

  // ---------- Levelized Sugiyama-Style Layout & Rendering ----------

  function computeLayout() {
    const g = state.graph;
    if (!g) return null;

    let subsetMode = false;
    let allowedGates = null;
    if (state.visibleGateSet) {
      allowedGates = state.visibleGateSet;
      subsetMode = true;
    } else if (!state.forceRenderAll && g.gates.length > MAX_AUTO_RENDER_GATES) {
      allowedGates = new Set(g.topo_gates.slice(0, 220));
      subsetMode = true;
      el.largeCircuitMsg.textContent =
        `Large circuit (${g.gates.length} gates): showing first 220 topological gates for smooth pan/zoom. Use Search + "Cone" to inspect any net, or render all gates.`;
      el.largeCircuitNotice.classList.remove("hidden");
    } else {
      el.largeCircuitNotice.classList.add("hidden");
    }

    const renderedGates = allowedGates
      ? g.topo_gates.filter((gid) => allowedGates.has(gid))
      : g.topo_gates.slice();

    // Determine visible PIs and POs
    const usedNetSet = new Set();
    for (const gid of renderedGates) {
      const gate = g.gates[gid];
      usedNetSet.add(gate.output_net);
      for (const inN of gate.input_nets) usedNetSet.add(inN);
    }

    const renderedPis = subsetMode
      ? g.pi_nets.filter((nid) => usedNetSet.has(nid) || (g.nets[nid].is_po && g.gates.length === 0))
      : g.pi_nets.slice();
    const renderedPos = subsetMode
      ? g.po_nets.filter((nid) => usedNetSet.has(nid) || renderedPis.includes(nid))
      : g.po_nets.slice();

    // Group rendered gates by parser level (1..maxLvl)
    let maxLvl = 0;
    for (const gid of renderedGates) {
      if (g.gates[gid].level > maxLvl) maxLvl = g.gates[gid].level;
    }

    // 1. Build real nodes per column (0 = PIs, 1..maxLvl = Gates, maxLvl+1 = POs)
    const columns = [];
    for (let c = 0; c <= maxLvl + 1; c++) columns.push([]);

    const realNodeByKey = new Map();
    const addNode = (colIdx, node) => {
      node.col = colIdx;
      node.key = `${node.kind}:${node.id}`;
      columns[colIdx].push(node);
      realNodeByKey.set(node.key, node);
      return node;
    };

    for (const pi of renderedPis) {
      addNode(0, { kind: "PI", id: pi, netId: pi, w: 74, h: 28 });
    }
    for (const gid of renderedGates) {
      const gate = g.gates[gid];
      const nIn = gate.input_nets.length;
      const h = Math.max(40, nIn * 14 + 12);
      const w = 68;
      addNode(gate.level, { kind: "GATE", id: gid, netId: gate.output_net, w, h });
    }
    for (const po of renderedPos) {
      addNode(maxLvl + 1, { kind: "PO", id: po, netId: po, w: 74, h: 28 });
    }

    // 2. Build edges & insert Sugiyama DUMMY pass-through lane nodes for every skipped column
    // so NO wire ever crosses over a gate body!
    const edges = []; // { netId, fo, srcNode, dstNode, chain: [srcNode, dummy..., dstNode] }
    const preds = new Map(); // nodeKey -> [prevNodeKey, ...]
    const succs = new Map(); // nodeKey -> [nextNodeKey, ...]
    const linkAdj = (aKey, bKey) => {
      if (!succs.has(aKey)) succs.set(aKey, []);
      if (!preds.has(bKey)) preds.set(bKey, []);
      succs.get(aKey).push(bKey);
      preds.get(bKey).push(aKey);
    };

    let dummySeq = 0;
    for (const net of g.nets) {
      const srcKey = net.is_pi ? `PI:${net.id}` : `GATE:${net.driver_gate}`;
      const srcNode = realNodeByKey.get(srcKey);
      if (!srcNode) continue;

      for (const fo of net.fanouts) {
        const dstKey = fo.gate_id < 0 ? `PO:${net.id}` : `GATE:${fo.gate_id}`;
        const dstNode = realNodeByKey.get(dstKey);
        if (!dstNode) continue;

        const chain = [srcNode];
        if (dstNode.col > srcNode.col + 1) {
          for (let c = srcNode.col + 1; c < dstNode.col; c++) {
            const dNode = addNode(c, {
              kind: "DUMMY",
              id: dummySeq++,
              netId: net.id,
              w: 68,
              h: 10,
            });
            chain.push(dNode);
          }
        }
        chain.push(dstNode);

        for (let i = 0; i + 1 < chain.length; i++) {
          linkAdj(chain[i].key, chain[i + 1].key);
        }
        edges.push({ netId: net.id, fo, srcNode, dstNode, chain });
      }
    }

    // 3. Barycenter crossing minimization (4 forward/backward sweeps including DUMMY lanes!)
    const colOrderMap = new Map();
    const refreshOrderMap = () => {
      colOrderMap.clear();
      for (const col of columns) {
        col.forEach((node, idx) => colOrderMap.set(node.key, idx));
      }
    };
    refreshOrderMap();

    for (let sweep = 0; sweep < 4; sweep++) {
      for (let c = 1; c <= maxLvl + 1; c++) {
        columns[c].sort((a, b) => {
          const score = (node) => {
            const ps = preds.get(node.key);
            if (!ps || !ps.length) return colOrderMap.get(node.key);
            let sum = 0;
            for (const pk of ps) sum += colOrderMap.get(pk) ?? 0;
            return sum / ps.length;
          };
          return score(a) - score(b);
        });
        refreshOrderMap();
      }
      for (let c = maxLvl; c >= 0; c--) {
        columns[c].sort((a, b) => {
          const score = (node) => {
            const ss = succs.get(node.key);
            if (!ss || !ss.length) return colOrderMap.get(node.key);
            let sum = 0;
            for (const sk of ss) sum += colOrderMap.get(sk) ?? 0;
            return sum / ss.length;
          };
          return score(a) - score(b);
        });
        refreshOrderMap();
      }
    }

    // 4. Assign (x, y) coordinates with clean vertical gaps (gates + dummy lanes never overlap)
    const colGapX = 190;
    const gateGapY = 24;
    const dummyGapY = 14;
    const padX = 48;
    const padY = 56;

    const gapAfter = (a, b) => (a.kind === "DUMMY" && b.kind === "DUMMY") ? dummyGapY : gateGapY;

    const colHeights = columns.map((col) => {
      if (!col.length) return 0;
      let total = col[0].h;
      for (let i = 1; i < col.length; i++) {
        total += gapAfter(col[i - 1], col[i]) + col[i].h;
      }
      return total;
    });
    const maxColH = Math.max(220, ...colHeights);

    const nodeMap = new Map();
    const colMeta = [];

    for (let c = 0; c < columns.length; c++) {
      const col = columns[c];
      const x = padX + c * colGapX;
      let y = padY + (maxColH - colHeights[c]) / 2;
      colMeta.push({ col: c, x, w: 84, label: c === 0 ? "L0 (PIs)" : (c === maxLvl + 1 ? "POs" : `L${c}`) });

      for (let i = 0; i < col.length; i++) {
        const node = col[i];
        node.x = x;
        node.y = y;
        node.outX = x + node.w;
        node.outY = y + node.h / 2;
        if (node.kind === "GATE") {
          const ins = g.gates[node.id].input_nets;
          node.inPins = ins.map((_, idx) => {
            const frac = (idx + 1) / (ins.length + 1);
            const inset = (g.gates[node.id].type === "OR" || g.gates[node.id].type === "NOR") ? 6 : 0;
            return { x: x + inset, y: y + node.h * frac };
          });
        } else if (node.kind === "PO" || node.kind === "DUMMY") {
          node.inPins = [{ x, y: y + node.h / 2 }];
        } else {
          node.inPins = [];
        }
        nodeMap.set(node.key, node);
        if (i + 1 < col.length) {
          y += node.h + gapAfter(node, col[i + 1]);
        }
      }
    }

    const totalW = padX * 2 + columns.length * colGapX;
    const totalH = padY * 2 + maxColH;

    return { columns, colMeta, nodeMap, edges, colGapX, padX, totalW, totalH, maxLvl, renderedGates };
  }

  // Builds a smooth rounded-corner orthogonal (Manhattan) SVG path through a channel
  function buildOrthogonalPath(points) {
    if (points.length < 2) return "";
    // Remove collinear / duplicate consecutive points
    const pts = [points[0]];
    for (let i = 1; i < points.length; i++) {
      const prev = pts[pts.length - 1];
      const cur = points[i];
      if (Math.hypot(cur[0] - prev[0], cur[1] - prev[1]) < 0.5) continue;
      if (pts.length >= 2) {
        const pp = pts[pts.length - 2];
        const sameX = Math.abs(pp[0] - prev[0]) < 0.5 && Math.abs(prev[0] - cur[0]) < 0.5;
        const sameY = Math.abs(pp[1] - prev[1]) < 0.5 && Math.abs(prev[1] - cur[1]) < 0.5;
        if (sameX || sameY) {
          pts[pts.length - 1] = cur;
          continue;
        }
      }
      pts.push(cur);
    }
    if (pts.length < 2) return "";

    const cornerR = 6;
    let d = `M ${pts[0][0].toFixed(1)},${pts[0][1].toFixed(1)}`;
    for (let i = 1; i < pts.length - 1; i++) {
      const p0 = pts[i - 1];
      const p1 = pts[i];
      const p2 = pts[i + 1];
      const d1 = Math.hypot(p1[0] - p0[0], p1[1] - p0[1]);
      const d2 = Math.hypot(p2[0] - p1[0], p2[1] - p1[1]);
      const r = Math.min(cornerR, d1 * 0.45, d2 * 0.45);
      const ax = p1[0] - ((p1[0] - p0[0]) / d1) * r;
      const ay = p1[1] - ((p1[1] - p0[1]) / d1) * r;
      const bx = p1[0] + ((p2[0] - p1[0]) / d2) * r;
      const by = p1[1] + ((p2[1] - p1[1]) / d2) * r;
      d += ` L ${ax.toFixed(1)},${ay.toFixed(1)} Q ${p1[0].toFixed(1)},${p1[1].toFixed(1)} ${bx.toFixed(1)},${by.toFixed(1)}`;
    }
    const last = pts[pts.length - 1];
    d += ` L ${last[0].toFixed(1)},${last[1].toFixed(1)}`;
    return d;
  }

  function renderSchematic(autoFit = false) {
    el.layerGrid.innerHTML = "";
    el.layerWires.innerHTML = "";
    el.layerJunctions.innerHTML = "";
    el.layerNodes.innerHTML = "";
    el.layerBadges.innerHTML = "";

    const g = state.graph;
    if (!g) return;

    const layout = computeLayout();
    state.layout = layout;
    if (!layout) return;

    // 1. Level background columns & headers
    for (const cm of layout.colMeta) {
      el.layerGrid.appendChild(svgEl("rect", {
        x: cm.x - 16,
        y: 16,
        width: cm.w + 20,
        height: layout.totalH - 28,
        rx: 8,
        class: "level-band",
      }));
      const txt = svgEl("text", { x: cm.x + cm.w / 2 - 6, y: 34, class: "level-header" });
      txt.textContent = cm.label;
      el.layerGrid.appendChild(txt);
    }

    const af = state.activeFault;

    // 2. Group edges by net so multi-fanout stems get a clean trunk + solder dot
    const edgesByNet = new Map();
    for (const edge of layout.edges) {
      if (!edgesByNet.has(edge.netId)) edgesByNet.set(edge.netId, []);
      edgesByNet.get(edge.netId).push(edge);
    }

    // Assign non-overlapping vertical tracks inside each inter-column channel c (between col c and c+1)
    const numChannels = layout.columns.length - 1;
    const channelSegments = Array.from({ length: Math.max(0, numChannels) }, () => []);
    const segTrackKey = new Map(); // `${edgeIdx}:${stepIdx}` -> { chan, yMin, yMax }

    // Precompute stem splitX for multi-fanout nets
    const stemSplitX = new Map();
    for (const [netId, netEdges] of edgesByNet.entries()) {
      const net = g.nets[netId];
      const src = netEdges[0].srcNode;
      if (net.has_branches) {
        stemSplitX.set(netId, src.outX + 24);
      }
    }

    layout.edges.forEach((edge, edgeIdx) => {
      const net = g.nets[edge.netId];
      const chain = edge.chain;
      for (let step = 0; step + 1 < chain.length; step++) {
        const a = chain[step];
        const b = chain[step + 1];
        const y1 = a.outY;
        const pin = (b.kind === "GATE") ? b.inPins[edge.fo.input_idx] : b.inPins[0];
        const y2 = pin.y;
        const chan = a.col;
        if (Math.abs(y1 - y2) > 1.5) {
          const item = {
            key: `${edgeIdx}:${step}`,
            netId: edge.netId,
            chan,
            yMin: Math.min(y1, y2) - 4,
            yMax: Math.max(y1, y2) + 4,
            y1,
            y2,
            track: 0,
            isFirstBranchSeg: step === 0 && net.has_branches,
          };
          channelSegments[chan].push(item);
          segTrackKey.set(item.key, item);
        }
      }
    });

    // Greedy interval packing per channel so parallel vertical drops never overlap
    const channelTrackCounts = new Array(Math.max(0, numChannels)).fill(1);
    for (let c = 0; c < numChannels; c++) {
      const segs = channelSegments[c];
      segs.sort((a, b) => a.yMin - b.yMin || a.yMax - b.yMax);
      const trackEnds = []; // trackIdx -> max yMax currently placed
      for (const s of segs) {
        let assigned = -1;
        for (let t = 0; t < trackEnds.length; t++) {
          if (trackEnds[t] <= s.yMin) {
            assigned = t;
            trackEnds[t] = s.yMax;
            break;
          }
        }
        if (assigned < 0) {
          assigned = trackEnds.length;
          trackEnds.push(s.yMax);
        }
        s.track = assigned;
      }
      channelTrackCounts[c] = Math.max(1, trackEnds.length);
    }

    const getTrackX = (chan, trackIdx) => {
      const colLeft = layout.padX + chan * layout.colGapX;
      const nextColLeft = layout.padX + (chan + 1) * layout.colGapX;
      const chanStart = colLeft + 104; // leave space after gate output + net label + stem dot
      const chanEnd = nextColLeft - 14;
      const count = channelTrackCounts[chan];
      if (count <= 1) return (chanStart + chanEnd) / 2;
      const frac = (trackIdx + 0.5) / count;
      return chanStart + frac * Math.max(12, chanEnd - chanStart);
    };

    // 3. Draw Stems (trunk + solder dot) for multi-fanout nets
    for (const [netId, netEdges] of edgesByNet.entries()) {
      const net = g.nets[netId];
      if (!net.has_branches) continue;
      const src = netEdges[0].srcNode;
      const splitX = stemSplitX.get(netId);
      const gv = state.simGood ? state.simGood[net.id] : null;
      const fv = state.simFaulty ? state.simFaulty[net.id] : null;
      const isStemFault = af && !af.lineObj.is_branch && af.lineObj.net_id === net.id;
      const baseClass = wireClassForVal(gv, fv);

      const stemCls = ["wire-path", baseClass];
      if (state.selectedNetId === net.id) stemCls.push("wire-selected");
      if (isStemFault) stemCls.push("wire-fault-site");

      const stemPath = svgEl("path", {
        d: `M ${src.outX},${src.outY} L ${splitX},${src.outY}`,
        class: stemCls.join(" "),
      });
      stemPath.addEventListener("click", (e) => {
        e.stopPropagation();
        selectNet(net.id);
      });
      el.layerWires.appendChild(stemPath);

      el.layerJunctions.appendChild(svgEl("circle", {
        cx: splitX,
        cy: src.outY,
        r: isStemFault ? 5 : 3.6,
        class: "junction-dot",
        style: isStemFault ? "fill:#ef4444" : "",
      }));

      if (isStemFault) {
        drawFaultBadge(splitX, src.outY - 14, `SA${af.stuckVal}`);
      }
    }

    // 4. Draw Every Routed Wire Chain (Guaranteed Gate-Overlap-Free!)
    const stemBadgePlaced = new Set();
    layout.edges.forEach((edge, edgeIdx) => {
      const net = g.nets[edge.netId];
      const chain = edge.chain;
      const gv = state.simGood ? state.simGood[net.id] : null;
      const fv = state.simFaulty ? state.simFaulty[net.id] : null;
      const isStemFault = af && !af.lineObj.is_branch && af.lineObj.net_id === net.id;
      const isThisBranchFault = af && af.lineObj.is_branch && (
        (af.lineObj.is_po_tap && edge.fo.gate_id < 0 && af.lineObj.net_id === net.id) ||
        (!af.lineObj.is_po_tap && edge.fo.gate_id === af.lineObj.sink_gate && edge.fo.input_idx === af.lineObj.sink_input_idx)
      );

      let branchClass = wireClassForVal(gv, fv);
      if (isThisBranchFault && gv) {
        branchClass = wireClassForVal(gv, af.stuckVal);
      }

      const cls = ["wire-path", branchClass];
      if (state.selectedNetId === net.id) cls.push("wire-selected");
      if (isThisBranchFault || (!net.has_branches && isStemFault)) cls.push("wire-fault-site");

      const points = [];
      const startX = net.has_branches ? stemSplitX.get(net.id) : chain[0].outX;
      points.push([startX, chain[0].outY]);

      let badgeAnchor = null;

      for (let step = 0; step + 1 < chain.length; step++) {
        const a = chain[step];
        const b = chain[step + 1];
        const pin = (b.kind === "GATE") ? b.inPins[edge.fo.input_idx] : b.inPins[0];
        const y1 = a.outY;
        const y2 = pin.y;
        const segInfo = segTrackKey.get(`${edgeIdx}:${step}`);

        if (segInfo) {
          const vx = getTrackX(a.col, segInfo.track);
          points.push([vx, y1]);
          points.push([vx, y2]);
          if (step === chain.length - 2) {
            badgeAnchor = [(vx + pin.x) / 2, y2 - 12];
          }
        } else if (step === chain.length - 2) {
          badgeAnchor = [(points[points.length - 1][0] + pin.x) / 2, y2 - 12];
        }

        points.push([pin.x, pin.y]);
        // Pass straight horizontally across DUMMY lane (guaranteed clear of all gates in b.col!)
        if (b.kind === "DUMMY") {
          points.push([b.outX, b.outY]);
        }
      }

      const path = svgEl("path", {
        d: buildOrthogonalPath(points),
        class: cls.join(" "),
      });
      path.addEventListener("click", (e) => {
        e.stopPropagation();
        selectNet(net.id);
      });
      el.layerWires.appendChild(path);

      if (isThisBranchFault && badgeAnchor) {
        drawFaultBadge(badgeAnchor[0], badgeAnchor[1], `SA${af.stuckVal}`);
      } else if (!net.has_branches && isStemFault && !stemBadgePlaced.has(net.id) && badgeAnchor) {
        stemBadgePlaced.add(net.id);
        drawFaultBadge(badgeAnchor[0], badgeAnchor[1], `SA${af.stuckVal}`);
      }
    });

    // 5. Render Nodes (PIs, Gates, POs — skip invisible DUMMY wire lanes)
    for (const col of layout.columns) {
      for (const node of col) {
        if (node.kind === "DUMMY") continue;
        const grp = svgEl("g", {
          transform: `translate(${node.x}, ${node.y})`,
          class: "gate-group",
        });

        const net = g.nets[node.netId];
        const gv = state.simGood ? state.simGood[net.id] : null;
        const fv = state.simFaulty ? state.simFaulty[net.id] : null;

        if (node.kind === "PI") {
          if (state.selectedNetId === node.netId) grp.classList.add("selected");
          const p = `M 0,3 L ${node.w - 12},3 L ${node.w},${node.h / 2} L ${node.w - 12},${node.h - 3} L 0,${node.h - 3} Z`;
          grp.appendChild(svgEl("path", { d: p, class: "pi-shape" }));
          const t = svgEl("text", { x: 8, y: node.h / 2 + 4, class: "net-label" });
          t.textContent = net.name.length > 8 ? net.name.slice(0, 7) + "…" : net.name;
          grp.appendChild(t);

          if (gv) drawValPill(grp, node.w - 16, -9, gv, fv);

          grp.addEventListener("click", (e) => {
            e.stopPropagation();
            selectNet(node.netId);
          });
        } else if (node.kind === "GATE") {
          const gate = g.gates[node.id];
          if (state.selectedGateId === node.id || state.selectedNetId === node.netId) {
            grp.classList.add("selected");
          }
          grp.appendChild(buildGateSymbol(gate.type, node.w, node.h));

          // Output net label right above output pin
          const lbl = svgEl("text", { x: node.w + 4, y: node.h / 2 - 7, class: "net-label" });
          lbl.textContent = net.name;
          grp.appendChild(lbl);

          if (gv) drawValPill(grp, node.w + 14, node.h / 2 + 12, gv, fv);

          grp.addEventListener("click", (e) => {
            e.stopPropagation();
            selectGate(node.id);
          });
        } else if (node.kind === "PO") {
          if (state.selectedNetId === node.netId) grp.classList.add("selected");
          const p = `M 0,${node.h / 2} L 12,3 L ${node.w},3 L ${node.w},${node.h - 3} L 12,${node.h - 3} Z`;
          grp.appendChild(svgEl("path", { d: p, class: "po-shape" }));
          const t = svgEl("text", { x: 16, y: node.h / 2 + 4, class: "net-label" });
          t.textContent = net.name.length > 8 ? net.name.slice(0, 7) + "…" : net.name;
          grp.appendChild(t);

          // Check PO-tap branch fault explicitly
          let effFv = fv;
          if (af && af.lineObj.is_po_tap && af.lineObj.net_id === net.id) {
            effFv = af.stuckVal;
          }
          if (gv) drawValPill(grp, node.w - 12, -9, gv, effFv);

          grp.addEventListener("click", (e) => {
            e.stopPropagation();
            selectNet(node.netId);
          });
        }

        el.layerNodes.appendChild(grp);
      }
    }

    if (autoFit) {
      fitToViewport();
    } else {
      applyTransform();
    }
  }

  function drawValPill(parent, cx, cy, gv, fv) {
    const sym = formatDualSymbol(gv, fv);
    const isDiff = fv && ((gv === "1" && fv === "0") || (gv === "0" && fv === "1"));
    const bg = isDiff ? "#f97316" : (gv === "1" ? "#10b981" : (gv === "0" ? "#38bdf8" : "#94a3b8"));
    const w = sym.length > 2 ? 26 : 18;
    const h = 15;
    parent.appendChild(svgEl("rect", {
      x: cx - w / 2,
      y: cy - h / 2,
      width: w,
      height: h,
      fill: bg,
      class: "val-pill-bg",
    }));
    const t = svgEl("text", { x: cx, y: cy, class: "val-pill-text" });
    t.textContent = sym;
    parent.appendChild(t);
  }

  function drawFaultBadge(cx, cy, text) {
    const g = svgEl("g");
    g.appendChild(svgEl("rect", {
      x: cx - 16,
      y: cy - 8,
      width: 32,
      height: 16,
      rx: 4,
      class: "fault-badge-bg",
    }));
    const t = svgEl("text", { x: cx, y: cy, class: "fault-badge-text" });
    t.textContent = text;
    g.appendChild(t);
    el.layerBadges.appendChild(g);
  }

  // ---------- Pan & Zoom ----------

  function applyTransform() {
    el.panZoom.setAttribute(
      "transform",
      `translate(${state.view.tx.toFixed(1)}, ${state.view.ty.toFixed(1)}) scale(${state.view.scale.toFixed(3)})`
    );
  }

  function fitToViewport() {
    if (!state.layout) return;
    const rect = el.viewport.getBoundingClientRect();
    const vw = Math.max(200, rect.width);
    const vh = Math.max(150, rect.height);
    const sx = (vw - 24) / state.layout.totalW;
    const sy = (vh - 24) / state.layout.totalH;
    const scale = Math.max(0.15, Math.min(1.35, Math.min(sx, sy)));
    state.view.scale = scale;
    state.view.tx = (vw - state.layout.totalW * scale) / 2;
    state.view.ty = (vh - state.layout.totalH * scale) / 2;
    applyTransform();
  }

  function initPanZoom() {
    let dragging = false;
    let startX = 0, startY = 0;

    el.viewport.addEventListener("mousedown", (e) => {
      if (e.button !== 0) return;
      dragging = true;
      startX = e.clientX - state.view.tx;
      startY = e.clientY - state.view.ty;
    });
    window.addEventListener("mousemove", (e) => {
      if (!dragging) return;
      state.view.tx = e.clientX - startX;
      state.view.ty = e.clientY - startY;
      applyTransform();
    });
    window.addEventListener("mouseup", () => { dragging = false; });

    el.viewport.addEventListener("wheel", (e) => {
      e.preventDefault();
      const rect = el.viewport.getBoundingClientRect();
      const mx = e.clientX - rect.left;
      const my = e.clientY - rect.top;
      const factor = e.deltaY < 0 ? 1.15 : 1 / 1.15;
      const nextScale = Math.max(0.08, Math.min(4.0, state.view.scale * factor));
      const ratio = nextScale / state.view.scale;
      state.view.tx = mx - (mx - state.view.tx) * ratio;
      state.view.ty = my - (my - state.view.ty) * ratio;
      state.view.scale = nextScale;
      applyTransform();
    }, { passive: false });

    el.btnZoomIn.addEventListener("click", () => {
      state.view.scale = Math.min(4.0, state.view.scale * 1.25);
      applyTransform();
    });
    el.btnZoomOut.addEventListener("click", () => {
      state.view.scale = Math.max(0.08, state.view.scale / 1.25);
      applyTransform();
    });
    el.btnZoomFit.addEventListener("click", fitToViewport);
  }

  // ---------- Inspector & Live PI Toggles ----------

  function selectNet(netId) {
    state.selectedNetId = netId;
    const net = state.graph.nets[netId];
    state.selectedGateId = net.driver_gate >= 0 ? net.driver_gate : null;
    scrollToEditorLine(net.source_line);
    renderInspector();
    renderSchematic(false);
  }

  function selectGate(gateId) {
    const gate = state.graph.gates[gateId];
    state.selectedGateId = gateId;
    state.selectedNetId = gate.output_net;
    scrollToEditorLine(gate.source_line);
    renderInspector();
    renderSchematic(false);
  }

  function renderInspector() {
    const g = state.graph;
    if (!g || state.selectedNetId == null) {
      el.inspectorDetails.innerHTML = `<p class="muted">Click any PI, Gate, PO, or wire in the schematic to inspect its parser fields.</p>`;
      return;
    }

    const net = g.nets[state.selectedNetId];
    const gate = net.driver_gate >= 0 ? g.gates[net.driver_gate] : null;
    const relatedLines = g.lines.filter((l) => l.net_id === net.id);

    const rows = [
      ["Net Name", net.name],
      ["Internal Net ID", net.id],
      ["Role", `${net.is_pi ? "PI " : ""}${net.is_po ? "PO " : ""}${!net.is_pi && !net.is_po ? "Internal" : ""}`.trim()],
      ["Topological Level", `L${net.level}`],
      ["Driver Gate", gate ? `#${gate.id} ${gate.type}(${gate.input_nets.map((i) => g.nets[i].name).join(", ")})` : "-1 (Primary Input)"],
      ["Source Line", `Line ${net.source_line}`],
      ["Fanout Count", `${net.fanout_count} (${net.has_branches ? "Stem + " + net.fanout_count + " branches" : "Stem only"})`],
      ["Fault Lines", relatedLines.map((l) => l.name).join(", ")],
    ];

    if (state.simGood) {
      const gv = state.simGood[net.id];
      const fv = state.simFaulty ? state.simFaulty[net.id] : null;
      rows.push(["Live Logic Value", formatDualSymbol(gv, fv)]);
    }

    el.inspectorDetails.innerHTML = `<table class="kv-table">${rows
      .map(([k, v]) => `<tr><td>${escapeHtml(k)}</td><td>${escapeHtml(String(v))}</td></tr>`)
      .join("")}</table>`;
  }

  function renderPiToggleBar() {
    const g = state.graph;
    if (!g) { el.piToggleBar.innerHTML = ""; return; }
    const vals = state.activePiValues || g.pi_nets.map(() => "X");
    const limit = Math.min(g.pi_nets.length, 64);

    let html = "";
    for (let i = 0; i < limit; i++) {
      const net = g.nets[g.pi_nets[i]];
      const v = vals[i];
      const cls = v === "0" ? "v0" : (v === "1" ? "v1" : "vx");
      html += `<button class="pi-chip" data-pi-idx="${i}"><span>${escapeHtml(net.name)}</span><span class="pi-chip-val ${cls}">${v}</span></button>`;
    }
    if (g.pi_nets.length > limit) {
      html += `<span class="muted small">(showing first ${limit} of ${g.pi_nets.length} PIs)</span>`;
    }
    el.piToggleBar.innerHTML = html;

    el.piToggleBar.querySelectorAll(".pi-chip").forEach((btn) => {
      btn.addEventListener("click", () => {
        const idx = Number(btn.dataset.piIdx);
        if (!state.activePiValues) {
          state.activePiValues = state.graph.pi_nets.map(() => "0");
        }
        const cur = state.activePiValues[idx];
        state.activePiValues[idx] = cur === "0" ? "1" : (cur === "1" ? "X" : "0");
        state.activeVectorId = null;
        recomputeLiveSimulation();
        renderPiToggleBar();
        renderInspector();
        renderSchematic(false);
      });
    });
  }

  // ---------- Overview, Charts, Fault Table, Vectors, Reports ----------

  function renderBarChart(container, entries, colorClass = "", suffix = "") {
    if (!entries.length) {
      container.innerHTML = `<p class="muted small">No data yet.</p>`;
      return;
    }
    const maxVal = Math.max(1, ...entries.map((e) => e.val));
    container.innerHTML = entries
      .map((e) => {
        const pct = suffix === "%" ? Math.min(100, Math.max(0, e.val)) : (e.val / maxVal) * 100;
        const txt = suffix === "%" ? `${e.val.toFixed(1)}%` : String(e.val);
        return `
          <div class="bar-row">
            <span>${escapeHtml(e.label)}</span>
            <div class="bar-track"><div class="bar-fill ${colorClass}" style="width:${pct.toFixed(1)}%"></div></div>
            <span style="text-align:right">${txt}</span>
          </div>`;
      })
      .join("");
  }

  function renderGraphStats() {
    const g = state.graph;
    if (!g) return;
    el.graphStatsBadge.textContent =
      `PIs:${g.pi_nets.length}  POs:${g.po_nets.length}  Gates:${g.gates.length}  Nets:${g.nets.length}  Lines:${g.num_lines}  Depth:L${g.max_level}`;

    const gateEntries = Object.entries(g.gate_types)
      .filter(([, cnt]) => cnt > 0)
      .map(([label, val]) => ({ label, val }));
    renderBarChart(el.chartGates, gateEntries, "");
  }

  function renderReportData() {
    const rj = state.reportJson;
    if (!rj) {
      el.kpiFC.textContent = "—";
      el.kpiTC.textContent = "—";
      el.kpiAE.textContent = "—";
      el.kpiDUA.textContent = "—";
      el.kpiPats.textContent = "—";
      el.kpiCpu.textContent = "—";
      el.chartDriver.innerHTML = `<p class="muted small">Click "Run FaTA-G" to compute coverage.</p>`;
      el.chartLevel.innerHTML = `<p class="muted small">Click "Run FaTA-G" to compute coverage.</p>`;
      el.faultTabCount.textContent = "0";
      el.vecTabCount.textContent = "0";
      el.faultTableBody.innerHTML = "";
      el.vectorList.innerHTML = "";
      el.reportPreview.textContent = "Click 'Run FaTA-G' to generate text and JSON reports.";
      return;
    }

    const cov = rj.coverage;
    const at = rj.atpg;
    const fmtPct = (v) => (v == null ? "N/A" : `${Number(v).toFixed(2)}%`);

    el.kpiFC.textContent = fmtPct(cov.fault_coverage);
    el.kpiTC.textContent = fmtPct(cov.test_coverage);
    el.kpiAE.textContent = fmtPct(cov.atpg_effectiveness);
    el.kpiDUA.textContent = `${at.detected} / ${at.undetectable} / ${at.aborted}`;
    el.kpiPats.textContent = `${at.patterns_before_compaction} → ${at.patterns_after_compaction}`;
    el.kpiCpu.textContent = `${Number(at.cpu_time_s).toFixed(2)} s`;

    const drvEntries = Object.entries(cov.by_driver_type || {}).map(([label, val]) => ({ label, val: Number(val) }));
    const lvlEntries = Object.entries(cov.by_level || {}).map(([label, val]) => ({ label, val: Number(val) }));
    renderBarChart(el.chartDriver, drvEntries, "green", "%");
    renderBarChart(el.chartLevel, lvlEntries, "purple", "%");

    el.faultTabCount.textContent = String((rj.detection_table || []).length);
    el.vecTabCount.textContent = String((rj.vectors || []).length);

    renderFaultTable();
    renderVectorList();
    updateReportPreview();
  }

  function renderFaultTable() {
    const rj = state.reportJson;
    if (!rj) { el.faultTableBody.innerHTML = ""; return; }
    const q = el.faultSearch.value.trim().toLowerCase();
    const stFilter = el.faultStatusFilter.value;
    const tyFilter = el.faultTypeFilter.value;

    const rows = (rj.detection_table || []).filter((row) => {
      if (stFilter !== "ALL" && row.status !== stFilter) return false;
      if (tyFilter !== "ALL" && row.type !== tyFilter) return false;
      if (q) {
        const hay = `${row.fault_id} ${row.line} ${row.type} ${row.status} ${(row.detecting_vectors || []).join(",")}`.toLowerCase();
        if (!hay.includes(q)) return false;
      }
      return true;
    });

    const capped = rows.slice(0, 500);
    el.faultTableBody.innerHTML = capped.map((row) => {
      const vecs = (row.detecting_vectors || []).length ? row.detecting_vectors.join(", ") : "—";
      const active = state.selectedFaultRow === row.fault_id ? "active-row" : "";
      return `
        <tr data-fid="${escapeHtml(row.fault_id)}" class="${active}">
          <td>${escapeHtml(row.fault_id)}</td>
          <td>${escapeHtml(row.line)}</td>
          <td>${escapeHtml(row.type)}</td>
          <td><span class="status-badge st-${escapeHtml(row.status)}">${escapeHtml(row.status)}</span></td>
          <td>${escapeHtml(vecs)}</td>
        </tr>`;
    }).join("") + (rows.length > 500 ? `<tr><td colspan="5" class="muted">Showing first 500 of ${rows.length} matching faults — use the filter box to narrow down.</td></tr>` : "");

    el.faultTableBody.querySelectorAll("tr[data-fid]").forEach((tr) => {
      tr.addEventListener("click", () => {
        const fid = tr.dataset.fid;
        const row = (rj.detection_table || []).find((x) => x.fault_id === fid);
        if (!row) return;
        activateFaultRow(row);
      });
    });
  }

  function activateFaultRow(row) {
    const g = state.graph;
    if (!g) return;
    const lineObj = g.lines.find((l) => l.name === row.line);
    if (!lineObj) return;

    state.selectedFaultRow = row.fault_id;
    state.activeFault = {
      faultId: row.fault_id,
      lineObj,
      stuckVal: row.type === "SA1" ? "1" : "0",
      status: row.status,
    };

    // If detected, automatically load its first detecting vector to animate the sensitized path!
    if (row.detecting_vectors && row.detecting_vectors.length > 0 && state.reportJson) {
      const vid = row.detecting_vectors[0];
      const vObj = (state.reportJson.vectors || []).find((v) => v.id === vid);
      if (vObj) {
        state.activeVectorId = vid;
        state.activePiValues = vObj.pattern.split("");
      }
    }

    // For large circuits, automatically focus on the fault's cone so the fault site is always visible!
    if (g.gates.length > MAX_AUTO_RENDER_GATES && !state.forceRenderAll) {
      state.visibleGateSet = computeConeGates(lineObj.net_id);
    }

    state.selectedNetId = lineObj.net_id;
    state.selectedGateId = lineObj.is_branch && !lineObj.is_po_tap
      ? lineObj.sink_gate
      : (g.nets[lineObj.net_id].driver_gate >= 0 ? g.nets[lineObj.net_id].driver_gate : null);

    recomputeLiveSimulation();
    renderPiToggleBar();
    renderInspector();
    renderFaultTable();
    renderVectorList();
    renderSchematic(Boolean(state.visibleGateSet));
  }

  function renderVectorList() {
    const rj = state.reportJson;
    if (!rj) { el.vectorList.innerHTML = ""; return; }
    const vecs = rj.vectors || [];
    el.vectorList.innerHTML = vecs.map((v) => {
      const active = state.activeVectorId === v.id ? "active" : "";
      const patPreview = v.pattern.length > 44 ? v.pattern.slice(0, 44) + "…" : v.pattern;
      return `<button class="vec-chip ${active}" data-vid="${escapeHtml(v.id)}" title="${escapeHtml(v.pattern)}"><span class="vec-id">${escapeHtml(v.id)}</span><span>${escapeHtml(patPreview)}</span></button>`;
    }).join("");

    el.vectorList.querySelectorAll(".vec-chip").forEach((btn) => {
      btn.addEventListener("click", () => {
        const vid = btn.dataset.vid;
        const vObj = vecs.find((v) => v.id === vid);
        if (!vObj) return;
        state.activeVectorId = vid;
        state.activePiValues = vObj.pattern.split("");
        state.activeFault = null;
        state.selectedFaultRow = null;
        recomputeLiveSimulation();
        renderPiToggleBar();
        renderInspector();
        renderFaultTable();
        renderVectorList();
        renderSchematic(false);
      });
    });
  }

  function updateReportPreview() {
    if (!state.reportJson) return;
    if (state.reportViewMode === "txt") {
      el.reportPreview.textContent = state.reportText;
      el.btnShowTxtReport.className = "btn btn-xs btn-primary";
      el.btnShowJsonReport.className = "btn btn-xs btn-secondary";
    } else {
      el.reportPreview.textContent = JSON.stringify(state.reportJson, null, 2);
      el.btnShowTxtReport.className = "btn btn-xs btn-secondary";
      el.btnShowJsonReport.className = "btn btn-xs btn-primary";
    }
  }

  function downloadFile(filename, content, mime) {
    const blob = new Blob([content], { type: mime });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    URL.revokeObjectURL(url);
  }

  function escapeHtml(s) {
    return String(s)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  // ---------- Backend API / WebAssembly Adapter ----------

  let wasmModule = null;
  const STATIC_BENCHMARKS = [
    "c17.bench", "c432.bench", "c499.bench", "c880.bench",
    "c1355.bench", "c1908.bench", "c2670.bench", "c3540.bench",
    "c5315.bench", "c6288.bench", "c7552.bench",
  ];

  async function initWasmIfPresent() {
    if (typeof window.createFatagModule === "function") {
      el.graphStatsBadge.textContent = "Loading C++ WebAssembly engine...";
      const opts = {};
      if (typeof window.FATAG_WASM_B64 === "string" && window.FATAG_WASM_B64.length > 0) {
        const binStr = atob(window.FATAG_WASM_B64);
        const bytes = new Uint8Array(binStr.length);
        for (let i = 0; i < binStr.length; i++) bytes[i] = binStr.charCodeAt(i);
        opts.wasmBinary = bytes;
      }
      wasmModule = await window.createFatagModule(opts);
    }
  }

  async function apiJson(url, options = {}) {
    const resp = await fetch(url, options);
    return resp.json();
  }

  async function loadBenchmarkList() {
    let benchmarks = [];
    if (wasmModule) {
      benchmarks = STATIC_BENCHMARKS.map((name) => ({ name }));
    } else {
      const data = await apiJson("/api/benchmarks");
      if (!data.ok) return;
      benchmarks = data.benchmarks;
    }
    el.benchmarkSelect.innerHTML = benchmarks
      .map((b) => `<option value="${escapeHtml(b.name)}">${escapeHtml(b.name)}</option>`)
      .join("");
    if (benchmarks.some((b) => b.name === "c17.bench")) {
      el.benchmarkSelect.value = "c17.bench";
    }
    if (el.benchmarkSelect.value) {
      await loadBenchmark(el.benchmarkSelect.value);
    }
  }

  async function loadBenchmark(name) {
    let text = "";
    if (wasmModule) {
      const resp = await fetch(`benchmarks/iscas85/${encodeURIComponent(name)}`);
      if (!resp.ok) {
        showError("IO", 0, 1, `Failed to load benchmark '${name}'`);
        return;
      }
      text = await resp.text();
    } else {
      const data = await apiJson(`/api/benchmark/${encodeURIComponent(name)}`);
      if (!data.ok) {
        showError("IO", 0, 1, data.error_message || "Failed to load benchmark");
        return;
      }
      text = data.text;
    }
    state.currentName = name;
    el.netlistFilename.textContent = name;
    el.benchEditor.value = text;
    state.highlightLine = 0;
    state.errorLines.clear();
    state.visibleGateSet = null;
    state.forceRenderAll = false;
    state.reportJson = null;
    state.reportText = "";
    clearOverlay();
    updateLineNumbers();
    await parseAndDraw();
  }

  function clearOverlay() {
    state.activeVectorId = null;
    state.activePiValues = null;
    state.activeFault = null;
    state.selectedFaultRow = null;
    state.simGood = null;
    state.simFaulty = null;
    updateOverlayBar();
  }

  async function parseAndDraw() {
    clearError();
    el.btnParse.disabled = true;
    try {
      let data;
      if (wasmModule) {
        data = JSON.parse(wasmModule.parseBench(
          state.currentName,
          el.benchEditor.value,
          el.optCollapse.value
        ));
      } else {
        data = await apiJson("/api/parse", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({
            name: state.currentName,
            bench_text: el.benchEditor.value,
            collapse: el.optCollapse.value,
          }),
        });
      }
      if (!data.ok) {
        if (Array.isArray(data.errors) && data.errors.length > 0) {
          showErrors(data.errors);
        } else {
          showError(data.error_code || "ERR", data.error_line || 0, data.exit_code, data.error_message);
        }
        return false;
      }
      state.graph = data.graph;
      state.selectedNetId = null;
      state.selectedGateId = null;
      state.visibleGateSet = null;
      state.forceRenderAll = false;
      clearOverlay();
      renderGraphStats();
      renderPiToggleBar();
      renderInspector();
      renderReportData();
      renderSchematic(true);
      return true;
    } catch (err) {
      showError("NET", 0, 1, String(err));
      return false;
    } finally {
      el.btnParse.disabled = false;
    }
  }

  async function runEngine() {
    clearError();
    el.btnRun.disabled = true;
    el.btnRun.textContent = "Running...";
    // Yield one frame so "Running..." paints before synchronous WASM execution.
    await new Promise((r) => setTimeout(r, 10));
    try {
      let data;
      if (wasmModule) {
        data = JSON.parse(wasmModule.runEngine(
          state.currentName,
          el.benchEditor.value,
          el.optMode.value,
          el.vectorsInput.value,
          el.optCollapse.value,
          el.optFill.value,
          Number(el.optSeed.value),
          Number(el.optBacktrack.value),
          Number(el.optTimeLimit.value),
          Boolean(el.optNoDrop.checked)
        ));
      } else {
        data = await apiJson("/api/run", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({
            name: state.currentName,
            bench_text: el.benchEditor.value,
            mode: el.optMode.value,
            collapse: el.optCollapse.value,
            fill: el.optFill.value,
            seed: Number(el.optSeed.value),
            backtrack_limit: Number(el.optBacktrack.value),
            time_limit: Number(el.optTimeLimit.value),
            no_drop: el.optNoDrop.checked,
            vectors_text: el.vectorsInput.value,
          }),
        });
      }
      if (!data.ok) {
        if (Array.isArray(data.errors) && data.errors.length > 0) {
          showErrors(data.errors);
        } else {
          showError(data.error_code || "ERR", data.error_line || 0, data.exit_code, data.error_message);
        }
        return;
      }
      state.graph = data.graph;
      state.reportJson = data.report_json;
      state.reportText = data.report_text;
      state.visibleGateSet = null;
      state.forceRenderAll = false;
      clearOverlay();
      renderGraphStats();
      renderPiToggleBar();
      renderInspector();
      renderReportData();
      renderSchematic(true);
    } catch (err) {
      showError("NET", 0, 1, String(err));
    } finally {
      el.btnRun.disabled = false;
      el.btnRun.textContent = "Run FaTA-G";
    }
  }

  // ---------- Event Wiring ----------

  function initEvents() {
    el.benchEditor.addEventListener("input", () => {
      state.errorLines.clear();
      updateLineNumbers();
    });
    el.benchEditor.addEventListener("scroll", () => {
      el.lineNumbers.scrollTop = el.benchEditor.scrollTop;
    });

    el.benchmarkSelect.addEventListener("change", () => {
      loadBenchmark(el.benchmarkSelect.value);
    });

    el.fileUpload.addEventListener("change", async (e) => {
      const file = e.target.files[0];
      if (!file) return;
      state.currentName = file.name;
      el.netlistFilename.textContent = file.name;
      el.benchEditor.value = await file.text();
      updateLineNumbers();
      await parseAndDraw();
      e.target.value = "";
    });

    el.btnParse.addEventListener("click", parseAndDraw);
    el.btnRun.addEventListener("click", runEngine);
    el.btnDismissError.addEventListener("click", clearError);

    // Tabs
    document.querySelectorAll(".tab-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        document.querySelectorAll(".tab-btn").forEach((b) => b.classList.remove("active"));
        document.querySelectorAll(".tab-pane").forEach((p) => p.classList.remove("active"));
        btn.classList.add("active");
        $(btn.dataset.tab).classList.add("active");
      });
    });

    // Search & Cone focus
    const findNetByQuery = () => {
      const q = el.nodeSearch.value.trim();
      if (!q || !state.graph) return null;
      const exact = state.graph.nets.find((n) => n.name === q);
      if (exact) return exact.id;
      const partial = state.graph.nets.find((n) => n.name.toLowerCase().includes(q.toLowerCase()));
      return partial ? partial.id : null;
    };

    el.nodeSearch.addEventListener("keydown", (e) => {
      if (e.key === "Enter") {
        const nid = findNetByQuery();
        if (nid != null) selectNet(nid);
      }
    });

    el.btnFocusCone.addEventListener("click", () => {
      const nid = findNetByQuery() ?? state.selectedNetId;
      if (nid == null) return;
      state.visibleGateSet = computeConeGates(nid);
      state.selectedNetId = nid;
      renderInspector();
      renderSchematic(true);
    });

    el.btnShowAll.addEventListener("click", () => {
      state.visibleGateSet = null;
      state.forceRenderAll = false;
      renderSchematic(true);
    });

    el.btnForceRenderAll.addEventListener("click", () => {
      state.visibleGateSet = null;
      state.forceRenderAll = true;
      renderSchematic(true);
    });

    el.btnClearOverlay.addEventListener("click", () => {
      clearOverlay();
      renderPiToggleBar();
      renderInspector();
      renderFaultTable();
      renderVectorList();
      renderSchematic(false);
    });

    // Live PI all 0 / 1 / X
    const setAllPis = (val) => {
      if (!state.graph) return;
      state.activePiValues = state.graph.pi_nets.map(() => val);
      state.activeVectorId = null;
      recomputeLiveSimulation();
      renderPiToggleBar();
      renderInspector();
      renderSchematic(false);
    };
    el.btnPiAll0.addEventListener("click", () => setAllPis("0"));
    el.btnPiAll1.addEventListener("click", () => setAllPis("1"));
    el.btnPiAllX.addEventListener("click", () => setAllPis("X"));

    // Fault table filters
    el.faultSearch.addEventListener("input", renderFaultTable);
    el.faultStatusFilter.addEventListener("change", renderFaultTable);
    el.faultTypeFilter.addEventListener("change", renderFaultTable);

    // Report preview & downloads
    el.btnShowTxtReport.addEventListener("click", () => {
      state.reportViewMode = "txt";
      updateReportPreview();
    });
    el.btnShowJsonReport.addEventListener("click", () => {
      state.reportViewMode = "json";
      updateReportPreview();
    });
    el.btnDownloadTxt.addEventListener("click", () => {
      if (!state.reportText) return;
      const base = state.currentName.replace(/\.bench$/i, "");
      downloadFile(`${base}.report.txt`, state.reportText, "text/plain");
    });
    el.btnDownloadJson.addEventListener("click", () => {
      if (!state.reportJson) return;
      const base = state.currentName.replace(/\.bench$/i, "");
      downloadFile(`${base}.report.json`, JSON.stringify(state.reportJson, null, 2), "application/json");
    });
    el.btnExportSvg.addEventListener("click", () => {
      if (!state.layout) return;
      const clone = el.svg.cloneNode(true);
      clone.setAttribute("width", String(state.layout.totalW));
      clone.setAttribute("height", String(state.layout.totalH));
      clone.setAttribute("viewBox", `0 0 ${state.layout.totalW} ${state.layout.totalH}`);
      clone.querySelector("#svgPanZoom").setAttribute("transform", "translate(0,0) scale(1)");
      const styleTag = document.createElementNS(SVG_NS, "style");
      styleTag.textContent = `
        svg { background: #070c17; font-family: monospace; }
        .level-band { fill: rgba(30,41,59,0.25); stroke: rgba(51,65,85,0.35); stroke-dasharray: 4 4; }
        .level-header { fill: #64748b; font-size: 11px; font-weight: 700; text-anchor: middle; }
        .wire-path { fill: none; stroke: #64748b; stroke-width: 1.8; }
        .wire-val-0 { stroke: #38bdf8; stroke-width: 2.1; }
        .wire-val-1 { stroke: #10b981; stroke-width: 2.3; }
        .wire-val-d { stroke: #f97316; stroke-width: 3.2; }
        .wire-fault-site { stroke: #ef4444; stroke-width: 3.6; }
        .junction-dot { fill: #94a3b8; }
        .gate-body { fill: #17233a; stroke: #60a5fa; stroke-width: 2; }
        .pi-shape { fill: #0f2942; stroke: #38bdf8; stroke-width: 1.8; }
        .po-shape { fill: #112b26; stroke: #10b981; stroke-width: 1.8; }
        .gate-type-label { fill: #cbd5e1; font-size: 9.5px; font-weight: 700; text-anchor: middle; }
        .net-label { fill: #e2e8f0; font-size: 10.5px; font-weight: 600; }
        .val-pill-text { font-size: 9.5px; font-weight: 700; text-anchor: middle; dominant-baseline: central; fill: #0b1120; }
        .fault-badge-bg { fill: #ef4444; stroke: #fef2f2; stroke-width: 1.2; }
        .fault-badge-text { fill: #fff; font-size: 9.5px; font-weight: 700; text-anchor: middle; dominant-baseline: central; }
      `;
      clone.insertBefore(styleTag, clone.firstChild);
      const base = state.currentName.replace(/\.bench$/i, "");
      downloadFile(`${base}.schematic.svg`, new XMLSerializer().serializeToString(clone), "image/svg+xml");
    });

    // Clear selection on empty viewport click
    el.svg.addEventListener("click", () => {
      state.selectedNetId = null;
      state.selectedGateId = null;
      renderInspector();
      renderSchematic(false);
    });
  }

  // ---------- Boot ----------
  initPanZoom();
  initEvents();
  initWasmIfPresent().then(() => loadBenchmarkList());
})();
