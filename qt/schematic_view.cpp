#include "schematic_view.hpp"

#include <QFile>
#include <QFontDatabase>
#include <QGraphicsEllipseItem>
#include <QGraphicsItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTextStream>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <queue>

namespace {

constexpr size_t kMaxAutoRenderGates = 220;
constexpr int kItemKindKey = 0;
constexpr int kItemIdKey = 1;
constexpr int kKindGate = 1;
constexpr int kKindNet = 2;

bool isXorFamily(fatag::GateType t) {
    return t == fatag::GateType::XOR || t == fatag::GateType::XNOR;
}

bool hasOutputBubble(fatag::GateType t) {
    return t == fatag::GateType::NAND || t == fatag::GateType::NOR ||
           t == fatag::GateType::XNOR || t == fatag::GateType::NOT;
}

QPainterPath buildGateBodyPath(fatag::GateType type, double w, double h,
                               double& bubbleX, bool& hasBubble) {
    QPainterPath path;
    hasBubble = hasOutputBubble(type);
    const double bodyW = hasBubble ? (w - 10.0) : (w - 2.0);
    const double cy = h * 0.5;
    bubbleX = bodyW + 5.0;

    if (type == fatag::GateType::AND || type == fatag::GateType::NAND) {
        const double r = std::min(cy, bodyW * 0.48);
        const double straightX = bodyW - r;
        path.moveTo(0.0, 0.0);
        path.lineTo(straightX, 0.0);
        path.arcTo(QRectF(straightX - r, 0.0, 2.0 * r, h), 90.0, -180.0);
        path.lineTo(0.0, h);
        path.closeSubpath();
    } else if (type == fatag::GateType::OR || type == fatag::GateType::NOR ||
               type == fatag::GateType::XOR || type == fatag::GateType::XNOR) {
        const bool isXor = isXorFamily(type);
        const double x0 = isXor ? 7.0 : 0.0;
        const double curveIn = x0 + 13.0;
        const double midX = x0 + (bodyW - x0) * 0.48;
        path.moveTo(x0, 0.0);
        path.quadTo(curveIn, cy, x0, h);
        path.lineTo(midX, h);
        path.quadTo(bodyW - 6.0, h - 2.0, bodyW, cy);
        path.quadTo(bodyW - 6.0, 2.0, midX, 0.0);
        path.closeSubpath();
    } else {
        path.moveTo(2.0, 3.0);
        path.lineTo(bodyW, cy);
        path.lineTo(2.0, h - 3.0);
        path.closeSubpath();
    }
    return path;
}

struct ChanSeg {
    size_t edgeIdx = 0;
    size_t stepIdx = 0;
    int netId = -1;
    int chan = 0;
    double yMin = 0.0;
    double yMax = 0.0;
    int track = 0;
};

} // namespace

SchematicView::SchematicView(QWidget* parent)
    : QGraphicsView(parent), scene_(new QGraphicsScene(this)) {
    setScene(scene_);
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    setDragMode(QGraphicsView::ScrollHandDrag);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    clearCircuit();
}

void SchematicView::drawBackground(QPainter* painter, const QRectF& rect) {
    painter->fillRect(rect, QColor(0x07, 0x0c, 0x17));

    // Subtle 20px dotted grid matching HTML release radial-gradient
    constexpr double kGrid = 20.0;
    const double left = std::floor(rect.left() / kGrid) * kGrid;
    const double top = std::floor(rect.top() / kGrid) * kGrid;

    // Avoid flooding millions of points when zoomed far out
    if ((rect.width() / kGrid) * (rect.height() / kGrid) > 12000.0) {
        return;
    }

    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor(148, 163, 184, 34));
    for (double x = left; x < rect.right(); x += kGrid) {
        for (double y = top; y < rect.bottom(); y += kGrid) {
            painter->drawEllipse(QPointF(x, y), 1.0, 1.0);
        }
    }
}

void SchematicView::showEvent(QShowEvent* event) {
    QGraphicsView::showEvent(event);
    if (needsInitialFit_ && hasCircuit_) {
        fitCircuit();
        needsInitialFit_ = false;
    }
}

void SchematicView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (hasCircuit_ && !userTransformed_) {
        fitCircuit();
    }
}

void SchematicView::clearCircuit() {
    hasCircuit_ = false;
    forceRenderAll_ = false;
    cappedLarge_ = false;
    coneActive_ = false;
    visibleGateSet_.clear();
    renderedGates_.clear();
    ckt_ = fatag::Circuit{};
    fs_ = fatag::FaultSet{};
    piVals_.clear();
    netVals_.clear();
    gatePinVals_.clear();
    poVals_.clear();
    nodes_.clear();
    colBands_.clear();
    edges_.clear();
    stemSplitX_.clear();
    netEdges_.clear();
    renderedWires_.clear();
    renderedDots_.clear();
    renderedBadges_.clear();
    overlayActive_ = false;
    activeFaultId_ = -1;
    selectedGateId_ = -1;
    selectedNetId_ = -1;
    userTransformed_ = false;
    needsInitialFit_ = false;

    scene_->clear();
    auto* txt = scene_->addSimpleText(QStringLiteral("Load a .bench netlist and click \"Parse & Draw\""));
    txt->setBrush(QColor(0x64, 0x74, 0x8b));
    QFont f = txt->font();
    f.setPixelSize(13);
    txt->setFont(f);
    txt->setPos(-txt->boundingRect().width() * 0.5, -10.0);
    sceneBounds_ = QRectF(-260, -140, 520, 280);
    scene_->setSceneRect(sceneBounds_);
    emit layoutNoticeChanged(false, QString());
}

void SchematicView::loadCircuit(const fatag::Circuit& ckt, const fatag::FaultSet& fs) {
    ckt_ = ckt;
    fs_ = fs;
    hasCircuit_ = true;
    forceRenderAll_ = false;
    coneActive_ = false;
    visibleGateSet_.clear();
    activeFaultId_ = -1;
    selectedGateId_ = -1;
    selectedNetId_ = -1;
    overlayActive_ = false;
    userTransformed_ = false;
    piVals_.assign(ckt_.pi_nets.size(), fatag::Logic3::X);

    computeLayout();
    evaluateLogic();
    rebuildScene();
    if (isVisible() && viewport()->width() > 80 && viewport()->height() > 80) {
        fitCircuit();
        needsInitialFit_ = false;
    } else {
        needsInitialFit_ = true;
    }
}

void SchematicView::setPiValues(const std::vector<fatag::Logic3>& piVals, bool overlayActive) {
    if (!hasCircuit_) return;
    piVals_ = piVals;
    piVals_.resize(ckt_.pi_nets.size(), fatag::Logic3::X);
    overlayActive_ = overlayActive;
    evaluateLogic();
    rebuildScene();
}

void SchematicView::setActiveFault(int uncollapsedFaultId) {
    if (!hasCircuit_) return;
    activeFaultId_ = uncollapsedFaultId;
    if (uncollapsedFaultId >= 0 &&
        static_cast<size_t>(uncollapsedFaultId) < fs_.uncollapsed.size()) {
        const auto& line = fs_.lines[fs_.uncollapsed[uncollapsedFaultId].line_id];
        selectedNetId_ = line.net_id;
        selectedGateId_ = (line.is_branch && !line.is_po_tap)
                              ? line.sink_gate
                              : ckt_.nets[line.net_id].driver_gate;

        if (ckt_.gates.size() > kMaxAutoRenderGates && !forceRenderAll_) {
            visibleGateSet_ = computeConeGates(line.net_id);
            coneActive_ = true;
            computeLayout();
            userTransformed_ = false;
        }
    }
    evaluateLogic();
    rebuildScene();
    if (coneActive_ && !userTransformed_) {
        fitCircuit();
    }
}

void SchematicView::clearOverlay() {
    if (!hasCircuit_) return;
    activeFaultId_ = -1;
    overlayActive_ = false;
    selectedGateId_ = -1;
    selectedNetId_ = -1;
    piVals_.assign(ckt_.pi_nets.size(), fatag::Logic3::X);
    evaluateLogic();
    rebuildScene();
}

void SchematicView::setSelectedEntity(int gateId, int netId) {
    selectedGateId_ = gateId;
    selectedNetId_ = netId;
    if (hasCircuit_) {
        rebuildScene();
    }
}

int SchematicView::findNetByQuery(const QString& query) const {
    const QString q = query.trimmed();
    if (q.isEmpty() || !hasCircuit_) return -1;
    const int exact = ckt_.find_net(q.toStdString());
    if (exact >= 0) return exact;
    const QString ql = q.toLower();
    for (const auto& n : ckt_.nets) {
        if (QString::fromStdString(n.name).toLower().contains(ql)) {
            return n.id;
        }
    }
    return -1;
}

std::unordered_set<int> SchematicView::computeConeGates(int netId) const {
    std::unordered_set<int> gateSet;
    if (!hasCircuit_ || netId < 0 || static_cast<size_t>(netId) >= ckt_.nets.size()) {
        return gateSet;
    }

    // Fanin BFS
    std::unordered_set<int> seenIn{netId};
    std::queue<int> qIn;
    qIn.push(netId);
    while (!qIn.empty()) {
        int u = qIn.front();
        qIn.pop();
        int drv = ckt_.nets[u].driver_gate;
        if (drv >= 0) {
            gateSet.insert(drv);
            for (int inp : ckt_.gates[drv].input_nets) {
                if (seenIn.insert(inp).second) qIn.push(inp);
            }
        }
    }

    // Fanout BFS
    std::unordered_set<int> seenOut{netId};
    std::queue<int> qOut;
    qOut.push(netId);
    while (!qOut.empty()) {
        int u = qOut.front();
        qOut.pop();
        for (const auto& fo : ckt_.nets[u].fanouts) {
            if (!fo.is_po_tap()) {
                gateSet.insert(fo.gate_id);
                int out = ckt_.gates[fo.gate_id].output_net;
                if (seenOut.insert(out).second) qOut.push(out);
            }
        }
    }
    return gateSet;
}

bool SchematicView::focusConeOnNet(int netId) {
    if (!hasCircuit_ || netId < 0 || static_cast<size_t>(netId) >= ckt_.nets.size()) return false;
    visibleGateSet_ = computeConeGates(netId);
    coneActive_ = true;
    selectedNetId_ = netId;
    selectedGateId_ = ckt_.nets[netId].driver_gate;
    userTransformed_ = false;
    computeLayout();
    evaluateLogic();
    rebuildScene();
    fitCircuit();
    return true;
}

void SchematicView::showFullCircuit() {
    if (!hasCircuit_) return;
    coneActive_ = false;
    visibleGateSet_.clear();
    userTransformed_ = false;
    computeLayout();
    evaluateLogic();
    rebuildScene();
    fitCircuit();
}

void SchematicView::setForceRenderAll(bool force) {
    if (!hasCircuit_) return;
    forceRenderAll_ = force;
    coneActive_ = false;
    visibleGateSet_.clear();
    userTransformed_ = false;
    computeLayout();
    evaluateLogic();
    rebuildScene();
    fitCircuit();
}

fatag::Logic9 SchematicView::netValue(int netId) const {
    if (netId < 0 || static_cast<size_t>(netId) >= netVals_.size()) {
        return fatag::kL9_X;
    }
    return netVals_[netId];
}

void SchematicView::zoomInView() {
    userTransformed_ = true;
    scale(1.22, 1.22);
}

void SchematicView::zoomOutView() {
    userTransformed_ = true;
    scale(1.0 / 1.22, 1.0 / 1.22);
}

void SchematicView::fitCircuit() {
    if (sceneBounds_.isEmpty()) return;
    const double vw = std::max(120.0, static_cast<double>(viewport()->width()));
    const double vh = std::max(100.0, static_cast<double>(viewport()->height()));
    const double sx = (vw - 24.0) / sceneBounds_.width();
    const double sy = (vh - 24.0) / sceneBounds_.height();
    const double s = std::clamp(std::min(sx, sy), 0.15, 1.35);

    resetTransform();
    scale(s, s);
    centerOn(sceneBounds_.center());
}

void SchematicView::wheelEvent(QWheelEvent* event) {
    userTransformed_ = true;
    const double factor = (event->angleDelta().y() > 0) ? 1.15 : (1.0 / 1.15);
    scale(factor, factor);
    event->accept();
}

void SchematicView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        pressPos_ = event->pos();
        leftPressed_ = true;
    }
    QGraphicsView::mousePressEvent(event);
}

void SchematicView::mouseMoveEvent(QMouseEvent* event) {
    if (leftPressed_ && (event->pos() - pressPos_).manhattanLength() > 4) {
        userTransformed_ = true;
    }
    QGraphicsView::mouseMoveEvent(event);
}

void SchematicView::mouseReleaseEvent(QMouseEvent* event) {
    QGraphicsView::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && leftPressed_) {
        leftPressed_ = false;
        if ((event->pos() - pressPos_).manhattanLength() <= 4 && hasCircuit_) {
            QGraphicsItem* item = itemAt(event->pos());
            while (item) {
                QVariant kind = item->data(kItemKindKey);
                if (kind.isValid()) {
                    const int id = item->data(kItemIdKey).toInt();
                    if (kind.toInt() == kKindGate) {
                        selectedGateId_ = id;
                        selectedNetId_ = ckt_.gates[id].output_net;
                        rebuildScene();
                        emit gateClicked(id);
                        return;
                    }
                    if (kind.toInt() == kKindNet) {
                        selectedNetId_ = id;
                        selectedGateId_ = ckt_.nets[id].driver_gate;
                        rebuildScene();
                        emit netClicked(id);
                        return;
                    }
                }
                item = item->parentItem();
            }
            selectedGateId_ = -1;
            selectedNetId_ = -1;
            rebuildScene();
            emit backgroundClicked();
        }
    }
}

void SchematicView::computeLayout() {
    nodes_.clear();
    colBands_.clear();
    edges_.clear();
    stemSplitX_.clear();
    netEdges_.clear();
    renderedGates_.clear();
    cappedLarge_ = false;

    bool subsetMode = false;
    std::unordered_set<int> allowed;
    if (coneActive_) {
        allowed = visibleGateSet_;
        subsetMode = true;
        emit layoutNoticeChanged(false, QString());
    } else if (!forceRenderAll_ && ckt_.gates.size() > kMaxAutoRenderGates) {
        cappedLarge_ = true;
        subsetMode = true;
        const size_t limit = std::min<size_t>(kMaxAutoRenderGates, ckt_.topo_gates.size());
        for (size_t i = 0; i < limit; ++i) allowed.insert(ckt_.topo_gates[i]);
        emit layoutNoticeChanged(
            true,
            QStringLiteral("Large circuit (%1 gates): showing first %2 topological gates for smooth pan/zoom. Use Search + \"Cone\" to inspect any net, or render all gates.")
                .arg(ckt_.gates.size())
                .arg(limit));
    } else {
        emit layoutNoticeChanged(false, QString());
    }

    for (int gid : ckt_.topo_gates) {
        if (!subsetMode || allowed.count(gid)) {
            renderedGates_.push_back(gid);
        }
    }

    std::unordered_set<int> usedNets;
    for (int gid : renderedGates_) {
        const auto& g = ckt_.gates[gid];
        usedNets.insert(g.output_net);
        for (int inN : g.input_nets) usedNets.insert(inN);
    }

    std::vector<int> renderedPis;
    for (int nid : ckt_.pi_nets) {
        if (!subsetMode || usedNets.count(nid) || (ckt_.nets[nid].is_po && ckt_.gates.empty())) {
            renderedPis.push_back(nid);
        }
    }
    std::vector<int> renderedPos;
    for (int nid : ckt_.po_nets) {
        if (!subsetMode || usedNets.count(nid)) {
            renderedPos.push_back(nid);
        }
    }

    int maxLvl = 0;
    for (int gid : renderedGates_) {
        maxLvl = std::max(maxLvl, ckt_.gates[gid].level);
    }

    const int numCols = maxLvl + 2;
    std::vector<std::vector<int>> columns(static_cast<size_t>(numCols));
    std::unordered_map<int, int> piNodeByNet;
    std::unordered_map<int, int> poNodeByNet;
    std::unordered_map<int, int> gateNodeById;

    for (int nid : renderedPis) {
        LayoutNode n;
        n.id = static_cast<int>(nodes_.size());
        n.kind = NodeKind::PI;
        n.col = 0;
        n.entityId = nid;
        n.netId = nid;
        n.w = 74.0;
        n.h = 28.0;
        n.label = QString::fromStdString(ckt_.nets[nid].name);
        piNodeByNet[nid] = n.id;
        columns[0].push_back(n.id);
        nodes_.push_back(std::move(n));
    }

    for (int gid : renderedGates_) {
        const auto& g = ckt_.gates[gid];
        LayoutNode n;
        n.id = static_cast<int>(nodes_.size());
        n.kind = NodeKind::Gate;
        n.col = g.level;
        n.entityId = gid;
        n.netId = g.output_net;
        n.numInputs = static_cast<int>(g.input_nets.size());
        n.gateType = g.type;
        n.w = 68.0;
        n.h = std::max(40.0, static_cast<double>(std::max(1, n.numInputs)) * 14.0 + 12.0);
        n.label = QString::fromStdString(ckt_.nets[g.output_net].name);
        gateNodeById[gid] = n.id;
        columns[g.level].push_back(n.id);
        nodes_.push_back(std::move(n));
    }

    for (int nid : renderedPos) {
        LayoutNode n;
        n.id = static_cast<int>(nodes_.size());
        n.kind = NodeKind::PO;
        n.col = maxLvl + 1;
        n.entityId = nid;
        n.netId = nid;
        n.numInputs = 1;
        n.w = 74.0;
        n.h = 28.0;
        n.label = QString::fromStdString(ckt_.nets[nid].name);
        poNodeByNet[nid] = n.id;
        columns[maxLvl + 1].push_back(n.id);
        nodes_.push_back(std::move(n));
    }

    // Build edges + Sugiyama dummy pass-through lanes
    for (const auto& net : ckt_.nets) {
        int srcIdx = -1;
        if (net.is_pi) {
            auto it = piNodeByNet.find(net.id);
            if (it != piNodeByNet.end()) srcIdx = it->second;
        } else {
            auto it = gateNodeById.find(net.driver_gate);
            if (it != gateNodeById.end()) srcIdx = it->second;
        }
        if (srcIdx < 0) continue;

        for (const auto& fo : net.fanouts) {
            int dstIdx = -1;
            if (fo.is_po_tap()) {
                auto it = poNodeByNet.find(net.id);
                if (it != poNodeByNet.end()) dstIdx = it->second;
            } else {
                auto it = gateNodeById.find(fo.gate_id);
                if (it != gateNodeById.end()) dstIdx = it->second;
            }
            if (dstIdx < 0) continue;

            LayoutEdge e;
            e.netId = net.id;
            e.srcNode = srcIdx;
            e.dstNode = dstIdx;
            e.inputIdx = fo.input_idx;
            e.isPoTap = fo.is_po_tap();
            e.chain.push_back(srcIdx);

            const int srcCol = nodes_[srcIdx].col;
            const int dstCol = nodes_[dstIdx].col;
            if (dstCol > srcCol + 1) {
                for (int c = srcCol + 1; c < dstCol; ++c) {
                    LayoutNode d;
                    d.id = static_cast<int>(nodes_.size());
                    d.kind = NodeKind::Dummy;
                    d.col = c;
                    d.entityId = net.id;
                    d.netId = net.id;
                    d.w = 68.0;
                    d.h = 10.0;
                    columns[c].push_back(d.id);
                    e.chain.push_back(d.id);
                    nodes_.push_back(std::move(d));
                }
            }
            e.chain.push_back(dstIdx);

            const int edgeIdx = static_cast<int>(edges_.size());
            netEdges_[net.id].push_back(edgeIdx);
            edges_.push_back(std::move(e));
        }
    }

    // Adjacency for 4-sweep barycenter ordering
    std::vector<std::vector<int>> preds(nodes_.size());
    std::vector<std::vector<int>> succs(nodes_.size());
    for (const auto& e : edges_) {
        for (size_t i = 0; i + 1 < e.chain.size(); ++i) {
            succs[e.chain[i]].push_back(e.chain[i + 1]);
            preds[e.chain[i + 1]].push_back(e.chain[i]);
        }
    }

    auto refreshRows = [&](int c) {
        for (size_t r = 0; r < columns[c].size(); ++r) {
            nodes_[columns[c][r]].row = static_cast<int>(r);
        }
    };
    for (int c = 0; c < numCols; ++c) refreshRows(c);

    for (int sweep = 0; sweep < 4; ++sweep) {
        for (int c = 1; c < numCols; ++c) {
            std::vector<std::pair<double, int>> sc;
            sc.reserve(columns[c].size());
            for (int id : columns[c]) {
                if (preds[id].empty()) {
                    sc.push_back({static_cast<double>(nodes_[id].row), id});
                } else {
                    double sum = 0.0;
                    for (int p : preds[id]) sum += static_cast<double>(nodes_[p].row);
                    sc.push_back({sum / static_cast<double>(preds[id].size()), id});
                }
            }
            std::stable_sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            });
            for (size_t i = 0; i < sc.size(); ++i) columns[c][i] = sc[i].second;
            refreshRows(c);
        }
        for (int c = numCols - 2; c >= 0; --c) {
            std::vector<std::pair<double, int>> sc;
            sc.reserve(columns[c].size());
            for (int id : columns[c]) {
                if (succs[id].empty()) {
                    sc.push_back({static_cast<double>(nodes_[id].row), id});
                } else {
                    double sum = 0.0;
                    for (int s : succs[id]) sum += static_cast<double>(nodes_[s].row);
                    sc.push_back({sum / static_cast<double>(succs[id].size()), id});
                }
            }
            std::stable_sort(sc.begin(), sc.end(), [](const auto& a, const auto& b) {
                return a.first < b.first;
            });
            for (size_t i = 0; i < sc.size(); ++i) columns[c][i] = sc[i].second;
            refreshRows(c);
        }
    }

    // Assign exact coordinates matching HTML release
    constexpr double kColGapX = 190.0;
    constexpr double kGateGapY = 24.0;
    constexpr double kDummyGapY = 14.0;
    constexpr double kPadX = 48.0;
    constexpr double kPadY = 56.0;

    auto gapAfter = [&](int aId, int bId) {
        return (nodes_[aId].kind == NodeKind::Dummy && nodes_[bId].kind == NodeKind::Dummy)
                   ? kDummyGapY
                   : kGateGapY;
    };

    std::vector<double> colHeights(static_cast<size_t>(numCols), 0.0);
    double maxColH = 220.0;
    for (int c = 0; c < numCols; ++c) {
        if (columns[c].empty()) continue;
        double hSum = nodes_[columns[c][0]].h;
        for (size_t r = 1; r < columns[c].size(); ++r) {
            hSum += gapAfter(columns[c][r - 1], columns[c][r]) + nodes_[columns[c][r]].h;
        }
        colHeights[c] = hSum;
        maxColH = std::max(maxColH, hSum);
    }

    colBands_.reserve(static_cast<size_t>(numCols));
    for (int c = 0; c < numCols; ++c) {
        const double x = kPadX + static_cast<double>(c) * kColGapX;
        double y = kPadY + (maxColH - colHeights[c]) * 0.5;
        QString label = (c == 0) ? QStringLiteral("L0 (PIs)")
                                 : (c == maxLvl + 1 ? QStringLiteral("POs")
                                                    : QStringLiteral("L%1").arg(c));
        colBands_.push_back(ColBand{x, 84.0, label});

        for (size_t r = 0; r < columns[c].size(); ++r) {
            auto& nd = nodes_[columns[c][r]];
            nd.x = x;
            nd.y = y;
            nd.outX = x + nd.w;
            nd.outY = y + nd.h * 0.5;
            nd.inPins.clear();
            if (nd.kind == NodeKind::Gate) {
                const int k = std::max(1, nd.numInputs);
                const double inset = (nd.gateType == fatag::GateType::OR ||
                                      nd.gateType == fatag::GateType::NOR)
                                         ? 6.0
                                         : 0.0;
                for (int idx = 0; idx < k; ++idx) {
                    const double frac = static_cast<double>(idx + 1) / static_cast<double>(k + 1);
                    nd.inPins.push_back(QPointF(x + inset, y + nd.h * frac));
                }
            } else if (nd.kind == NodeKind::PO || nd.kind == NodeKind::Dummy) {
                nd.inPins.push_back(QPointF(x, y + nd.h * 0.5));
            }
            if (r + 1 < columns[c].size()) {
                y += nd.h + gapAfter(columns[c][r], columns[c][r + 1]);
            }
        }
    }

    for (const auto& [netId, eIds] : netEdges_) {
        if (eIds.empty() || !ckt_.nets[netId].has_branches()) continue;
        const auto& src = nodes_[edges_[eIds[0]].srcNode];
        stemSplitX_[netId] = src.outX + 24.0;
    }

    const double totalW = kPadX * 2.0 + static_cast<double>(numCols) * kColGapX - 70.0;
    const double totalH = kPadY * 2.0 + maxColH;
    sceneBounds_ = QRectF(0.0, 0.0, std::max(380.0, totalW), std::max(260.0, totalH));
}

void SchematicView::evaluateLogic() {
    netVals_.assign(ckt_.nets.size(), fatag::kL9_X);
    gatePinVals_.resize(ckt_.gates.size());
    for (size_t g = 0; g < ckt_.gates.size(); ++g) {
        gatePinVals_[g].assign(ckt_.gates[g].input_nets.size(), fatag::kL9_X);
    }
    poVals_.assign(ckt_.po_nets.size(), fatag::kL9_X);

    bool hasFault = (activeFaultId_ >= 0 &&
                     static_cast<size_t>(activeFaultId_) < fs_.uncollapsed.size());
    fatag::Fault activeFault;
    fatag::FaultLine faultLine;
    fatag::Logic3 stuckL3 = fatag::Logic3::ZERO;
    if (hasFault) {
        activeFault = fs_.uncollapsed[activeFaultId_];
        faultLine = fs_.lines[activeFault.line_id];
        stuckL3 = activeFault.stuck_val ? fatag::Logic3::ONE : fatag::Logic3::ZERO;
    }

    for (size_t i = 0; i < ckt_.pi_nets.size(); ++i) {
        int nid = ckt_.pi_nets[i];
        fatag::Logic3 gv = (i < piVals_.size()) ? piVals_[i] : fatag::Logic3::X;
        fatag::Logic3 fv = gv;
        if (hasFault && !faultLine.is_branch && faultLine.net_id == nid) {
            fv = stuckL3;
        }
        netVals_[nid] = fatag::Logic9{gv, fv};
    }

    std::vector<fatag::Logic9> scratch;
    for (int gid : ckt_.topo_gates) {
        const auto& g = ckt_.gates[gid];
        scratch.resize(g.input_nets.size());
        for (size_t idx = 0; idx < g.input_nets.size(); ++idx) {
            fatag::Logic9 pv = netVals_[g.input_nets[idx]];
            if (hasFault && faultLine.is_branch && !faultLine.is_po_tap &&
                faultLine.sink_gate == gid &&
                faultLine.sink_input_idx == static_cast<int>(idx)) {
                pv.faulty = stuckL3;
            }
            scratch[idx] = pv;
            gatePinVals_[gid][idx] = pv;
        }
        fatag::Logic9 outV = fatag::eval_gate9_from_vals(g.type, scratch.data(), scratch.size());
        if (hasFault && !faultLine.is_branch && faultLine.net_id == g.output_net) {
            outV.faulty = stuckL3;
        }
        netVals_[g.output_net] = outV;
    }

    for (size_t i = 0; i < ckt_.po_nets.size(); ++i) {
        int nid = ckt_.po_nets[i];
        fatag::Logic9 pv = netVals_[nid];
        if (hasFault && faultLine.is_branch && faultLine.is_po_tap && faultLine.net_id == nid) {
            pv.faulty = stuckL3;
        }
        poVals_[i] = pv;
    }
}

std::vector<QPointF> SchematicView::simplifyPoints(const std::vector<QPointF>& raw) {
    std::vector<QPointF> pts;
    if (raw.empty()) return pts;
    pts.push_back(raw[0]);
    for (size_t i = 1; i < raw.size(); ++i) {
        const QPointF& prev = pts.back();
        const QPointF& cur = raw[i];
        if (std::hypot(cur.x() - prev.x(), cur.y() - prev.y()) < 0.5) continue;
        if (pts.size() >= 2) {
            const QPointF& pp = pts[pts.size() - 2];
            const bool sameX = std::abs(pp.x() - prev.x()) < 0.5 && std::abs(prev.x() - cur.x()) < 0.5;
            const bool sameY = std::abs(pp.y() - prev.y()) < 0.5 && std::abs(prev.y() - cur.y()) < 0.5;
            if (sameX || sameY) {
                pts.back() = cur;
                continue;
            }
        }
        pts.push_back(cur);
    }
    return pts;
}

QPainterPath SchematicView::buildRoundedOrthogonalPath(const std::vector<QPointF>& raw) {
    const auto pts = simplifyPoints(raw);
    QPainterPath path;
    if (pts.size() < 2) return path;

    constexpr double kCornerR = 6.0;
    path.moveTo(pts[0]);
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const QPointF& p0 = pts[i - 1];
        const QPointF& p1 = pts[i];
        const QPointF& p2 = pts[i + 1];
        const double d1 = std::hypot(p1.x() - p0.x(), p1.y() - p0.y());
        const double d2 = std::hypot(p2.x() - p1.x(), p2.y() - p1.y());
        const double r = std::min({kCornerR, d1 * 0.45, d2 * 0.45});
        if (r < 0.25 || d1 < 0.1 || d2 < 0.1) {
            path.lineTo(p1);
            continue;
        }
        const QPointF a(p1.x() - ((p1.x() - p0.x()) / d1) * r,
                        p1.y() - ((p1.y() - p0.y()) / d1) * r);
        const QPointF b(p1.x() + ((p2.x() - p1.x()) / d2) * r,
                        p1.y() + ((p2.y() - p1.y()) / d2) * r);
        path.lineTo(a);
        path.quadTo(p1, b);
    }
    path.lineTo(pts.back());
    return path;
}

QString SchematicView::buildRoundedOrthogonalSvg(const std::vector<QPointF>& raw) {
    const auto pts = simplifyPoints(raw);
    if (pts.size() < 2) return QString();

    constexpr double kCornerR = 6.0;
    QString d = QStringLiteral("M %1,%2").arg(pts[0].x(), 0, 'f', 1).arg(pts[0].y(), 0, 'f', 1);
    for (size_t i = 1; i + 1 < pts.size(); ++i) {
        const QPointF& p0 = pts[i - 1];
        const QPointF& p1 = pts[i];
        const QPointF& p2 = pts[i + 1];
        const double d1 = std::hypot(p1.x() - p0.x(), p1.y() - p0.y());
        const double d2 = std::hypot(p2.x() - p1.x(), p2.y() - p1.y());
        const double r = std::min({kCornerR, d1 * 0.45, d2 * 0.45});
        if (r < 0.25 || d1 < 0.1 || d2 < 0.1) {
            d += QStringLiteral(" L %1,%2").arg(p1.x(), 0, 'f', 1).arg(p1.y(), 0, 'f', 1);
            continue;
        }
        const double ax = p1.x() - ((p1.x() - p0.x()) / d1) * r;
        const double ay = p1.y() - ((p1.y() - p0.y()) / d1) * r;
        const double bx = p1.x() + ((p2.x() - p1.x()) / d2) * r;
        const double by = p1.y() + ((p2.y() - p1.y()) / d2) * r;
        d += QStringLiteral(" L %1,%2 Q %3,%4 %5,%6")
                 .arg(ax, 0, 'f', 1).arg(ay, 0, 'f', 1)
                 .arg(p1.x(), 0, 'f', 1).arg(p1.y(), 0, 'f', 1)
                 .arg(bx, 0, 'f', 1).arg(by, 0, 'f', 1);
    }
    d += QStringLiteral(" L %1,%2").arg(pts.back().x(), 0, 'f', 1).arg(pts.back().y(), 0, 'f', 1);
    return d;
}

QColor SchematicView::colorForWire(const fatag::Logic9& v, bool hasOvl, bool isFaulted,
                                   bool isSelected, double& widthOut, bool& dashedOut, bool& glowOut) {
    dashedOut = false;
    glowOut = false;
    if (isFaulted) {
        widthOut = 3.6;
        glowOut = true;
        return QColor(0xef, 0x44, 0x44);
    }
    if (isSelected) {
        widthOut = 3.2;
        return QColor(0xfa, 0xcc, 0x15);
    }
    if (!hasOvl) {
        widthOut = 1.8;
        return QColor(0x47, 0x55, 0x69);
    }
    if (v.is_d_or_dbar()) {
        widthOut = 3.2;
        glowOut = true;
        return QColor(0xf9, 0x73, 0x16);
    }
    if (v.good == fatag::Logic3::ONE && v.faulty == fatag::Logic3::ONE) {
        widthOut = 2.3;
        return QColor(0x10, 0xb9, 0x81);
    }
    if (v.good == fatag::Logic3::ZERO && v.faulty == fatag::Logic3::ZERO) {
        widthOut = 2.1;
        return QColor(0x38, 0xbd, 0xf8);
    }
    widthOut = 1.7;
    dashedOut = true;
    return QColor(0x64, 0x74, 0x8b);
}

QString SchematicView::formatDualSymbol(const fatag::Logic9& v) {
    if (v.is_d()) return QStringLiteral("D");
    if (v.is_dbar()) return QStringLiteral("D\u0304");
    if (v.good == fatag::Logic3::ONE && v.faulty == fatag::Logic3::ONE) return QStringLiteral("1");
    if (v.good == fatag::Logic3::ZERO && v.faulty == fatag::Logic3::ZERO) return QStringLiteral("0");
    if (v.good == fatag::Logic3::X && v.faulty == fatag::Logic3::X) return QStringLiteral("X");
    return QString(QLatin1Char(fatag::logic3_char(v.good))) +
           QLatin1Char('/') +
           QLatin1Char(fatag::logic3_char(v.faulty));
}

void SchematicView::rebuildScene() {
    scene_->clear();
    renderedWires_.clear();
    renderedDots_.clear();
    renderedBadges_.clear();

    const bool hasOvl = hasOverlay();
    const bool hasFault = (activeFaultId_ >= 0 &&
                           static_cast<size_t>(activeFaultId_) < fs_.uncollapsed.size());
    fatag::Fault activeFault;
    fatag::FaultLine faultLine;
    if (hasFault) {
        activeFault = fs_.uncollapsed[activeFaultId_];
        faultLine = fs_.lines[activeFault.line_id];
    }

    QFont monoBold = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    monoBold.setBold(true);

    // 1. Level background columns & headers
    QFont hdrFont = monoBold;
    hdrFont.setPixelSize(11);
    for (const auto& cm : colBands_) {
        QPen bandPen(QColor(51, 65, 85, 95), 1.0, Qt::DashLine);
        bandPen.setDashPattern({4.0, 4.0});
        QPainterPath bandPath;
        bandPath.addRoundedRect(QRectF(cm.x - 16.0, 16.0, cm.w + 20.0, sceneBounds_.height() - 28.0),
                                8.0, 8.0);
        auto* band = scene_->addPath(bandPath, bandPen, QBrush(QColor(30, 41, 59, 64)));
        band->setZValue(-10.0);

        auto* hTxt = scene_->addSimpleText(cm.label, hdrFont);
        hTxt->setBrush(QColor(0x64, 0x74, 0x8b));
        hTxt->setPos(cm.x + cm.w * 0.5 - 6.0 - hTxt->boundingRect().width() * 0.5, 24.0);
        hTxt->setZValue(-9.0);
    }

    // 2. Assign non-overlapping vertical tracks in each inter-column channel (matching HTML interval packing)
    const int numChannels = std::max(0, static_cast<int>(colBands_.size()) - 1);
    std::vector<std::vector<ChanSeg>> channelSegs(static_cast<size_t>(numChannels));
    std::unordered_map<uint64_t, std::pair<int, int>> segTrack; // (edgeIdx<<32 | stepIdx) -> (chan, track)

    for (size_t eIdx = 0; eIdx < edges_.size(); ++eIdx) {
        const auto& edge = edges_[eIdx];
        for (size_t step = 0; step + 1 < edge.chain.size(); ++step) {
            const auto& a = nodes_[edge.chain[step]];
            const auto& b = nodes_[edge.chain[step + 1]];
            const double y1 = a.outY;
            const QPointF pin = (b.kind == NodeKind::Gate)
                                    ? b.inPins[std::clamp(edge.inputIdx, 0,
                                                          static_cast<int>(b.inPins.size()) - 1)]
                                    : b.inPins[0];
            const double y2 = pin.y();
            if (std::abs(y1 - y2) > 1.5 && a.col < numChannels) {
                channelSegs[a.col].push_back(ChanSeg{
                    eIdx, step, edge.netId, a.col,
                    std::min(y1, y2) - 4.0, std::max(y1, y2) + 4.0, 0
                });
            }
        }
    }

    std::vector<int> chanTrackCounts(static_cast<size_t>(numChannels), 1);
    for (int c = 0; c < numChannels; ++c) {
        auto& segs = channelSegs[c];
        std::sort(segs.begin(), segs.end(), [](const ChanSeg& a, const ChanSeg& b) {
            if (a.yMin != b.yMin) return a.yMin < b.yMin;
            return a.yMax < b.yMax;
        });
        std::vector<double> trackEnds;
        for (auto& s : segs) {
            int assigned = -1;
            for (size_t t = 0; t < trackEnds.size(); ++t) {
                if (trackEnds[t] <= s.yMin) {
                    assigned = static_cast<int>(t);
                    trackEnds[t] = s.yMax;
                    break;
                }
            }
            if (assigned < 0) {
                assigned = static_cast<int>(trackEnds.size());
                trackEnds.push_back(s.yMax);
            }
            s.track = assigned;
            uint64_t key = (static_cast<uint64_t>(s.edgeIdx) << 32) | static_cast<uint64_t>(s.stepIdx);
            segTrack[key] = {c, s.track};
        }
        chanTrackCounts[c] = std::max(1, static_cast<int>(trackEnds.size()));
    }

    constexpr double kPadX = 48.0;
    constexpr double kColGapX = 190.0;
    auto getTrackX = [&](int chan, int trackIdx) -> double {
        const double colLeft = kPadX + static_cast<double>(chan) * kColGapX;
        const double nextColLeft = kPadX + static_cast<double>(chan + 1) * kColGapX;
        const double chanStart = colLeft + 104.0;
        const double chanEnd = nextColLeft - 14.0;
        const int count = chanTrackCounts[chan];
        if (count <= 1) return (chanStart + chanEnd) * 0.5;
        const double frac = (static_cast<double>(trackIdx) + 0.5) / static_cast<double>(count);
        return chanStart + frac * std::max(12.0, chanEnd - chanStart);
    };

    auto isStemFault = [&](int netId) {
        return hasFault && !faultLine.is_branch && faultLine.net_id == netId;
    };

    // 3. Multi-fanout stems + solder junction dots
    for (const auto& [netId, eIds] : netEdges_) {
        if (eIds.empty() || !ckt_.nets[netId].has_branches()) continue;
        const auto& src = nodes_[edges_[eIds[0]].srcNode];
        const double splitX = stemSplitX_[netId];
        const bool sf = isStemFault(netId);
        const bool sel = (selectedNetId_ == netId);
        const fatag::Logic9 sv = netVals_[netId];

        WireSegment ws;
        ws.netId = netId;
        ws.pts = {QPointF(src.outX, src.outY), QPointF(splitX, src.outY)};
        ws.value = sv;
        ws.isFaulted = sf;
        ws.isSelected = sel;
        ws.isDiff = hasOvl && sv.is_d_or_dbar();
        renderedWires_.push_back(std::move(ws));

        renderedDots_.push_back(JunctionDot{QPointF(splitX, src.outY), netId, sf});
        if (sf) {
            renderedBadges_.push_back(FaultBadge{
                QPointF(splitX, src.outY - 14.0),
                QStringLiteral("SA%1").arg(activeFault.stuck_val)
            });
        }
    }

    // 4. Routed branch wires
    std::unordered_set<int> stemBadgePlaced;
    for (size_t eIdx = 0; eIdx < edges_.size(); ++eIdx) {
        const auto& edge = edges_[eIdx];
        const auto& net = ckt_.nets[edge.netId];
        const bool sf = isStemFault(edge.netId);
        const bool bf = hasFault && faultLine.is_branch && (
            (faultLine.is_po_tap && edge.isPoTap && faultLine.net_id == edge.netId) ||
            (!faultLine.is_po_tap && !edge.isPoTap &&
             nodes_[edge.dstNode].entityId == faultLine.sink_gate &&
             edge.inputIdx == faultLine.sink_input_idx));

        fatag::Logic9 ev = netVals_[edge.netId];
        if (bf) {
            ev.faulty = activeFault.stuck_val ? fatag::Logic3::ONE : fatag::Logic3::ZERO;
        }

        const double startX = net.has_branches() ? stemSplitX_[edge.netId] : nodes_[edge.chain[0]].outX;
        std::vector<QPointF> pts;
        pts.push_back(QPointF(startX, nodes_[edge.chain[0]].outY));
        QPointF badgeAnchor;
        bool hasAnchor = false;

        for (size_t step = 0; step + 1 < edge.chain.size(); ++step) {
            const auto& a = nodes_[edge.chain[step]];
            const auto& b = nodes_[edge.chain[step + 1]];
            const QPointF pin = (b.kind == NodeKind::Gate)
                                    ? b.inPins[std::clamp(edge.inputIdx, 0,
                                                          static_cast<int>(b.inPins.size()) - 1)]
                                    : b.inPins[0];
            uint64_t key = (static_cast<uint64_t>(eIdx) << 32) | static_cast<uint64_t>(step);
            auto it = segTrack.find(key);
            if (it != segTrack.end()) {
                const double vx = getTrackX(it->second.first, it->second.second);
                pts.push_back(QPointF(vx, a.outY));
                pts.push_back(QPointF(vx, pin.y()));
                if (step == edge.chain.size() - 2) {
                    badgeAnchor = QPointF((vx + pin.x()) * 0.5, pin.y() - 12.0);
                    hasAnchor = true;
                }
            } else if (step == edge.chain.size() - 2) {
                badgeAnchor = QPointF((pts.back().x() + pin.x()) * 0.5, pin.y() - 12.0);
                hasAnchor = true;
            }
            pts.push_back(pin);
            if (b.kind == NodeKind::Dummy) {
                pts.push_back(QPointF(b.outX, b.outY));
            }
        }

        const bool faultWire = bf || (!net.has_branches() && sf);
        WireSegment ws;
        ws.netId = edge.netId;
        ws.pts = std::move(pts);
        ws.value = ev;
        ws.isFaulted = faultWire;
        ws.isSelected = (selectedNetId_ == edge.netId);
        ws.isDiff = hasOvl && ev.is_d_or_dbar();
        renderedWires_.push_back(std::move(ws));

        if (bf && hasAnchor) {
            renderedBadges_.push_back(FaultBadge{
                badgeAnchor, QStringLiteral("SA%1").arg(activeFault.stuck_val)
            });
        } else if (!net.has_branches() && sf && hasAnchor && stemBadgePlaced.insert(edge.netId).second) {
            renderedBadges_.push_back(FaultBadge{
                badgeAnchor, QStringLiteral("SA%1").arg(activeFault.stuck_val)
            });
        }
    }

    // 5. Render wires (with soft multi-pass glow for D/D̄ and fault site wires)
    for (const auto& ws : renderedWires_) {
        if (ws.pts.size() < 2) continue;
        QPainterPath pp = buildRoundedOrthogonalPath(ws.pts);
        double sw = 1.8;
        bool dashed = false;
        bool glow = false;
        QColor col = colorForWire(ws.value, hasOvl, ws.isFaulted, ws.isSelected, sw, dashed, glow);

        if (glow) {
            QColor g1 = col;
            g1.setAlpha(60);
            scene_->addPath(pp, QPen(g1, sw + 6.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin))->setZValue(0.5);
            QColor g2 = col;
            g2.setAlpha(115);
            scene_->addPath(pp, QPen(g2, sw + 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin))->setZValue(0.6);
        }

        QPen pen(col, sw, dashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        if (dashed) pen.setDashPattern({4.0, 3.0});
        auto* item = scene_->addPath(pp, pen);
        item->setData(kItemKindKey, kKindNet);
        item->setData(kItemIdKey, ws.netId);
        item->setZValue(ws.isFaulted ? 3.0 : (ws.isDiff || ws.isSelected ? 2.0 : 1.0));
        item->setCursor(Qt::PointingHandCursor);
    }

    // 6. Render solder junction dots
    for (const auto& jd : renderedDots_) {
        const double r = jd.isFaulted ? 5.0 : 3.6;
        QColor fill = jd.isFaulted ? QColor(0xef, 0x44, 0x44) : QColor(0x94, 0xa3, 0xb8);
        auto* dot = scene_->addEllipse(jd.pos.x() - r, jd.pos.y() - r, r * 2.0, r * 2.0,
                                       QPen(QColor(0x07, 0x0c, 0x17), 1.0), QBrush(fill));
        dot->setData(kItemKindKey, kKindNet);
        dot->setData(kItemIdKey, jd.netId);
        dot->setZValue(4.0);
    }

    // Helper for HTML-style value pill
    QFont pillFont = monoBold;
    pillFont.setPixelSize(9);
    auto drawValPill = [&](QGraphicsItem* parent, double cx, double cy, const fatag::Logic9& v) {
        const QString sym = formatDualSymbol(v);
        const bool isDiff = v.is_d_or_dbar();
        QColor bg = isDiff ? QColor(0xf9, 0x73, 0x16)
                           : (v.good == fatag::Logic3::ONE && v.faulty == fatag::Logic3::ONE
                                  ? QColor(0x10, 0xb9, 0x81)
                                  : (v.good == fatag::Logic3::ZERO && v.faulty == fatag::Logic3::ZERO
                                         ? QColor(0x38, 0xbd, 0xf8)
                                         : QColor(0x94, 0xa3, 0xb8)));
        const double pw = sym.size() > 2 ? 26.0 : 18.0;
        const double ph = 15.0;
        QPainterPath rp;
        rp.addRoundedRect(QRectF(cx - pw * 0.5, cy - ph * 0.5, pw, ph), 4.0, 4.0);
        auto* bgItem = new QGraphicsPathItem(rp, parent);
        bgItem->setPen(Qt::NoPen);
        bgItem->setBrush(bg);
        if (v.is_d()) {
            auto* t = new QGraphicsSimpleTextItem(QStringLiteral("D"), bgItem);
            t->setFont(pillFont);
            t->setBrush(QColor(0x0b, 0x11, 0x20));
            QRectF br = t->boundingRect();
            t->setPos(cx - br.width() * 0.5, cy - br.height() * 0.5);
        } else if (v.is_dbar()) {
            auto* t = new QGraphicsSimpleTextItem(QStringLiteral("D"), bgItem);
            t->setFont(pillFont);
            t->setBrush(QColor(0x0b, 0x11, 0x20));
            QRectF br = t->boundingRect();
            t->setPos(cx - br.width() * 0.5, cy - br.height() * 0.5 + 1.0);
            auto* bar = new QGraphicsLineItem(cx - 3.2, cy - br.height() * 0.5 + 1.0,
                                              cx + 3.2, cy - br.height() * 0.5 + 1.0, bgItem);
            bar->setPen(QPen(QColor(0x0b, 0x11, 0x20), 1.3));
        } else {
            auto* t = new QGraphicsSimpleTextItem(sym, bgItem);
            t->setFont(pillFont);
            t->setBrush(QColor(0x0b, 0x11, 0x20));
            QRectF br = t->boundingRect();
            t->setPos(cx - br.width() * 0.5, cy - br.height() * 0.5);
        }
    };

    QFont netFont = monoBold;
    netFont.setPixelSize(11);
    QFont gateFont = monoBold;
    gateFont.setPixelSize(9);

    // 7. Render PI tags, IEEE Gates, PO flags
    for (const auto& nd : nodes_) {
        if (nd.kind == NodeKind::Dummy) continue;
        const fatag::Logic9 val = netVals_[nd.netId];
        const bool selNet = (selectedNetId_ == nd.netId);

        if (nd.kind == NodeKind::PI) {
            QPainterPath p;
            p.moveTo(0.0, 3.0);
            p.lineTo(nd.w - 12.0, 3.0);
            p.lineTo(nd.w, nd.h * 0.5);
            p.lineTo(nd.w - 12.0, nd.h - 3.0);
            p.lineTo(0.0, nd.h - 3.0);
            p.closeSubpath();

            QColor stroke = selNet ? QColor(0xfa, 0xcc, 0x15) : QColor(0x38, 0xbd, 0xf8);
            auto* item = scene_->addPath(p, QPen(stroke, selNet ? 2.6 : 1.8), QBrush(QColor(0x0f, 0x29, 0x42)));
            item->setPos(nd.x, nd.y);
            item->setData(kItemKindKey, kKindNet);
            item->setData(kItemIdKey, nd.netId);
            item->setZValue(5.0);
            item->setCursor(Qt::PointingHandCursor);

            QString name = nd.label.size() > 8 ? (nd.label.left(7) + QStringLiteral("…")) : nd.label;
            auto* t = new QGraphicsSimpleTextItem(name, item);
            t->setFont(netFont);
            t->setBrush(QColor(0xe2, 0xe8, 0xf0));
            t->setPos(8.0, (nd.h - t->boundingRect().height()) * 0.5);

            if (hasOvl) drawValPill(item, nd.w - 16.0, -9.0, val);
        } else if (nd.kind == NodeKind::PO) {
            int poIdx = 0;
            for (size_t i = 0; i < ckt_.po_nets.size(); ++i) {
                if (ckt_.po_nets[i] == nd.netId) {
                    poIdx = static_cast<int>(i);
                    break;
                }
            }
            fatag::Logic9 pv = (static_cast<size_t>(poIdx) < poVals_.size()) ? poVals_[poIdx] : val;

            QPainterPath p;
            p.moveTo(0.0, nd.h * 0.5);
            p.lineTo(12.0, 3.0);
            p.lineTo(nd.w, 3.0);
            p.lineTo(nd.w, nd.h - 3.0);
            p.lineTo(12.0, nd.h - 3.0);
            p.closeSubpath();

            QColor stroke = selNet ? QColor(0xfa, 0xcc, 0x15) : QColor(0x10, 0xb9, 0x81);
            auto* item = scene_->addPath(p, QPen(stroke, selNet ? 2.6 : 1.8), QBrush(QColor(0x11, 0x2b, 0x26)));
            item->setPos(nd.x, nd.y);
            item->setData(kItemKindKey, kKindNet);
            item->setData(kItemIdKey, nd.netId);
            item->setZValue(5.0);
            item->setCursor(Qt::PointingHandCursor);

            QString name = nd.label.size() > 8 ? (nd.label.left(7) + QStringLiteral("…")) : nd.label;
            auto* t = new QGraphicsSimpleTextItem(name, item);
            t->setFont(netFont);
            t->setBrush(QColor(0xe2, 0xe8, 0xf0));
            t->setPos(16.0, (nd.h - t->boundingRect().height()) * 0.5);

            if (hasOvl) drawValPill(item, nd.w - 12.0, -9.0, pv);
        } else if (nd.kind == NodeKind::Gate) {
            const auto& g = ckt_.gates[nd.entityId];
            const bool sel = (selectedGateId_ == g.id || selectedNetId_ == g.output_net);
            QColor fill = sel ? QColor(0x25, 0x3d, 0x63) : QColor(0x17, 0x23, 0x3a);
            QColor stroke = sel ? QColor(0xfa, 0xcc, 0x15) : QColor(0x60, 0xa5, 0xfa);

            double bubbleX = 0.0;
            bool hasBubble = false;
            QPainterPath body = buildGateBodyPath(g.type, nd.w, nd.h, bubbleX, hasBubble);
            auto* item = scene_->addPath(body, QPen(stroke, sel ? 2.8 : 2.0), QBrush(fill));
            item->setPos(nd.x, nd.y);
            item->setData(kItemKindKey, kKindGate);
            item->setData(kItemIdKey, g.id);
            item->setZValue(5.0);
            item->setCursor(Qt::PointingHandCursor);

            if (isXorFamily(g.type)) {
                QPainterPath arc;
                arc.moveTo(0.0, 0.0);
                arc.quadTo(13.0, nd.h * 0.5, 0.0, nd.h);
                auto* arcItem = new QGraphicsPathItem(arc, item);
                arcItem->setPen(QPen(stroke, 2.1));
                arcItem->setBrush(Qt::NoBrush);
            }
            if (hasBubble) {
                auto* b = new QGraphicsEllipseItem(bubbleX - 4.5, nd.h * 0.5 - 4.5, 9.0, 9.0, item);
                b->setPen(QPen(stroke, sel ? 2.6 : 2.0));
                b->setBrush(fill);
            }

            // Centered gate type label inside gate body
            const double bodyW = hasBubble ? (nd.w - 10.0) : (nd.w - 2.0);
            const double labelCx = (g.type == fatag::GateType::NOT || g.type == fatag::GateType::BUFF)
                                       ? bodyW * 0.36
                                       : bodyW * 0.45;
            auto* typeLbl = new QGraphicsSimpleTextItem(
                QString::fromLatin1(fatag::gate_type_name(g.type)), item);
            typeLbl->setFont(gateFont);
            typeLbl->setBrush(QColor(0xcb, 0xd5, 0xe1));
            QRectF tbr = typeLbl->boundingRect();
            typeLbl->setPos(labelCx - tbr.width() * 0.5, nd.h * 0.5 - tbr.height() * 0.5);

            // Output net label right above output pin
            auto* outLbl = new QGraphicsSimpleTextItem(nd.label, item);
            outLbl->setFont(netFont);
            outLbl->setBrush(QColor(0xe2, 0xe8, 0xf0));
            outLbl->setPos(nd.w + 4.0, nd.h * 0.5 - 19.0);

            if (hasOvl) drawValPill(item, nd.w + 14.0, nd.h * 0.5 + 12.0, val);
        }
    }

    // 8. Render red SA0/SA1 fault badges with glow
    QFont badgeFont = monoBold;
    badgeFont.setPixelSize(9);
    for (const auto& badge : renderedBadges_) {
        QPainterPath bg;
        bg.addRoundedRect(QRectF(badge.pos.x() - 16.0, badge.pos.y() - 8.0, 32.0, 16.0), 4.0, 4.0);
        auto* glowItem = scene_->addPath(bg, QPen(QColor(239, 68, 68, 90), 5.0), Qt::NoBrush);
        glowItem->setZValue(9.5);
        auto* rect = scene_->addPath(bg, QPen(QColor(0xfe, 0xca, 0xca), 1.0),
                                     QBrush(QColor(0xef, 0x44, 0x44)));
        rect->setZValue(10.0);
        auto* t = new QGraphicsSimpleTextItem(badge.text, rect);
        t->setFont(badgeFont);
        t->setBrush(Qt::white);
        QRectF br = t->boundingRect();
        t->setPos(badge.pos.x() - br.width() * 0.5, badge.pos.y() - br.height() * 0.5);
    }

    scene_->setSceneRect(sceneBounds_);
}

bool SchematicView::exportPng(const QString& path, QString& errMsg) {
    if (!hasCircuit_) {
        errMsg = QStringLiteral("No circuit loaded to export.");
        return false;
    }
    const QRectF r = sceneBounds_;
    const double scale = 2.0;
    const int w = std::clamp(static_cast<int>(std::ceil(r.width() * scale)), 400, 6000);
    const int h = std::clamp(static_cast<int>(std::ceil(r.height() * scale)), 300, 6000);

    QImage img(w, h, QImage::Format_ARGB32);
    img.fill(QColor(0x07, 0x0c, 0x17));
    QPainter p(&img);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    scene_->render(&p, QRectF(0, 0, w, h), r);
    p.end();

    if (!img.save(path, "PNG")) {
        errMsg = QStringLiteral("Failed to write PNG file: %1").arg(path);
        return false;
    }
    return true;
}

QString SchematicView::xmlEscape(const QString& s) {
    QString out;
    out.reserve(s.size() + 8);
    for (QChar c : s) {
        if (c == QLatin1Char('&')) out += QStringLiteral("&amp;");
        else if (c == QLatin1Char('<')) out += QStringLiteral("&lt;");
        else if (c == QLatin1Char('>')) out += QStringLiteral("&gt;");
        else if (c == QLatin1Char('"')) out += QStringLiteral("&quot;");
        else out += c;
    }
    return out;
}

QString SchematicView::gateSvgPath(fatag::GateType type, double w, double h,
                                   bool& hasBubble, double& bubbleX) {
    hasBubble = hasOutputBubble(type);
    const double bodyW = hasBubble ? (w - 10.0) : (w - 2.0);
    const double cy = h * 0.5;
    bubbleX = bodyW + 5.0;

    if (type == fatag::GateType::AND || type == fatag::GateType::NAND) {
        const double r = std::min(cy, bodyW * 0.48);
        const double straightX = bodyW - r;
        return QStringLiteral("M 0,0 L %1,0 A %2,%3 0 0 1 %1,%4 L 0,%4 Z")
            .arg(straightX).arg(r).arg(cy).arg(h);
    }
    if (type == fatag::GateType::OR || type == fatag::GateType::NOR ||
        type == fatag::GateType::XOR || type == fatag::GateType::XNOR) {
        const bool isXor = isXorFamily(type);
        const double x0 = isXor ? 7.0 : 0.0;
        const double curveIn = x0 + 13.0;
        const double midX = x0 + (bodyW - x0) * 0.48;
        return QStringLiteral("M %1,0 Q %2,%3 %1,%4 L %5,%4 Q %6,%7 %8,%3 Q %6,2 %5,0 Z")
            .arg(x0).arg(curveIn).arg(cy).arg(h).arg(midX).arg(bodyW - 6.0).arg(h - 2.0).arg(bodyW);
    }
    return QStringLiteral("M 2,3 L %1,%2 L 2,%3 Z").arg(bodyW).arg(cy).arg(h - 3.0);
}

bool SchematicView::exportSvg(const QString& path, QString& errMsg) {
    if (!hasCircuit_) {
        errMsg = QStringLiteral("No drawable schematic available to export as SVG.");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        errMsg = QStringLiteral("Failed to open SVG file for writing: %1").arg(path);
        return false;
    }

    const bool hasOvl = hasOverlay();
    QTextStream out(&file);
    out << QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    out << QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\">\n")
               .arg(sceneBounds_.width()).arg(sceneBounds_.height());
    out << QStringLiteral("  <rect width=\"100%\" height=\"100%\" fill=\"#070c17\"/>\n");

    for (const auto& cm : colBands_) {
        out << QStringLiteral("  <rect x=\"%1\" y=\"16\" width=\"%2\" height=\"%3\" rx=\"8\" fill=\"rgba(30,41,59,0.25)\" stroke=\"rgba(51,65,85,0.35)\" stroke-dasharray=\"4,4\"/>\n")
                   .arg(cm.x - 16.0).arg(cm.w + 20.0).arg(sceneBounds_.height() - 28.0);
        out << QStringLiteral("  <text x=\"%1\" y=\"34\" fill=\"#64748b\" font-family=\"monospace\" font-size=\"11\" font-weight=\"bold\" text-anchor=\"middle\">%2</text>\n")
                   .arg(cm.x + cm.w * 0.5 - 6.0).arg(xmlEscape(cm.label));
    }

    for (const auto& ws : renderedWires_) {
        if (ws.pts.size() < 2) continue;
        double sw = 1.8;
        bool dashed = false;
        bool glow = false;
        QColor col = colorForWire(ws.value, hasOvl, ws.isFaulted, ws.isSelected, sw, dashed, glow);
        QString dash = dashed ? QStringLiteral(" stroke-dasharray=\"4,3\"") : QString();
        out << QStringLiteral("  <path d=\"%1\" fill=\"none\" stroke=\"%2\" stroke-width=\"%3\" stroke-linecap=\"round\" stroke-linejoin=\"round\"%4/>\n")
                   .arg(buildRoundedOrthogonalSvg(ws.pts), col.name()).arg(sw).arg(dash);
    }

    for (const auto& jd : renderedDots_) {
        out << QStringLiteral("  <circle cx=\"%1\" cy=\"%2\" r=\"%3\" fill=\"%4\" stroke=\"#070c17\" stroke-width=\"1\"/>\n")
                   .arg(jd.pos.x()).arg(jd.pos.y())
                   .arg(jd.isFaulted ? 5.0 : 3.6)
                   .arg(jd.isFaulted ? QStringLiteral("#ef4444") : QStringLiteral("#94a3b8"));
    }

    auto svgPill = [&](double cx, double cy, const fatag::Logic9& v) {
        const QString sym = formatDualSymbol(v);
        QColor bg = v.is_d_or_dbar() ? QColor(0xf9, 0x73, 0x16)
                                     : (v.good == fatag::Logic3::ONE && v.faulty == fatag::Logic3::ONE
                                            ? QColor(0x10, 0xb9, 0x81)
                                            : (v.good == fatag::Logic3::ZERO && v.faulty == fatag::Logic3::ZERO
                                                   ? QColor(0x38, 0xbd, 0xf8)
                                                   : QColor(0x94, 0xa3, 0xb8)));
        const double pw = sym.size() > 2 ? 26.0 : 18.0;
        out << QStringLiteral("  <rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"15\" rx=\"4\" fill=\"%4\"/>\n")
                   .arg(cx - pw * 0.5).arg(cy - 7.5).arg(pw).arg(bg.name());
        if (v.is_dbar()) {
            out << QStringLiteral("  <text x=\"%1\" y=\"%2\" fill=\"#0b1120\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\" text-anchor=\"middle\" dominant-baseline=\"central\">D</text>\n")
                       .arg(cx).arg(cy + 1.0);
            out << QStringLiteral("  <line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"#0b1120\" stroke-width=\"1.2\"/>\n")
                       .arg(cx - 3.2).arg(cy - 4.0).arg(cx + 3.2);
        } else {
            out << QStringLiteral("  <text x=\"%1\" y=\"%2\" fill=\"#0b1120\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\" text-anchor=\"middle\" dominant-baseline=\"central\">%3</text>\n")
                       .arg(cx).arg(cy).arg(xmlEscape(sym));
        }
    };

    for (const auto& nd : nodes_) {
        if (nd.kind == NodeKind::Dummy) continue;
        const bool sel = (selectedNetId_ == nd.netId) ||
                         (nd.kind == NodeKind::Gate && selectedGateId_ == nd.entityId);
        if (nd.kind == NodeKind::PI) {
            QString d = QStringLiteral("M %1,%2 L %3,%2 L %4,%5 L %3,%6 L %1,%6 Z")
                            .arg(nd.x).arg(nd.y + 3.0).arg(nd.x + nd.w - 12.0)
                            .arg(nd.x + nd.w).arg(nd.y + nd.h * 0.5).arg(nd.y + nd.h - 3.0);
            out << QStringLiteral("  <path d=\"%1\" fill=\"#0f2942\" stroke=\"%2\" stroke-width=\"1.8\"/>\n")
                       .arg(d, sel ? QStringLiteral("#facc15") : QStringLiteral("#38bdf8"));
            out << QStringLiteral("  <text x=\"%1\" y=\"%2\" fill=\"#e2e8f0\" font-family=\"monospace\" font-size=\"10.5\" font-weight=\"600\" dominant-baseline=\"central\">%3</text>\n")
                       .arg(nd.x + 8.0).arg(nd.y + nd.h * 0.5).arg(xmlEscape(nd.label));
            if (hasOvl) svgPill(nd.x + nd.w - 16.0, nd.y - 9.0, netVals_[nd.netId]);
        } else if (nd.kind == NodeKind::PO) {
            int poIdx = 0;
            for (size_t i = 0; i < ckt_.po_nets.size(); ++i) {
                if (ckt_.po_nets[i] == nd.netId) { poIdx = static_cast<int>(i); break; }
            }
            fatag::Logic9 pv = (static_cast<size_t>(poIdx) < poVals_.size()) ? poVals_[poIdx] : netVals_[nd.netId];
            QString d = QStringLiteral("M %1,%2 L %3,%4 L %5,%4 L %5,%6 L %3,%6 Z")
                            .arg(nd.x).arg(nd.y + nd.h * 0.5).arg(nd.x + 12.0).arg(nd.y + 3.0)
                            .arg(nd.x + nd.w).arg(nd.y + nd.h - 3.0);
            out << QStringLiteral("  <path d=\"%1\" fill=\"#112b26\" stroke=\"%2\" stroke-width=\"1.8\"/>\n")
                       .arg(d, sel ? QStringLiteral("#facc15") : QStringLiteral("#10b981"));
            out << QStringLiteral("  <text x=\"%1\" y=\"%2\" fill=\"#e2e8f0\" font-family=\"monospace\" font-size=\"10.5\" font-weight=\"600\" dominant-baseline=\"central\">%3</text>\n")
                       .arg(nd.x + 16.0).arg(nd.y + nd.h * 0.5).arg(xmlEscape(nd.label));
            if (hasOvl) svgPill(nd.x + nd.w - 12.0, nd.y - 9.0, pv);
        } else if (nd.kind == NodeKind::Gate) {
            const auto& g = ckt_.gates[nd.entityId];
            bool hasBubble = false;
            double bubbleX = 0.0;
            QString d = gateSvgPath(g.type, nd.w, nd.h, hasBubble, bubbleX);
            QString stroke = sel ? QStringLiteral("#facc15") : QStringLiteral("#60a5fa");
            QString fill = sel ? QStringLiteral("#253d63") : QStringLiteral("#17233a");
            out << QStringLiteral("  <g transform=\"translate(%1,%2)\">\n").arg(nd.x).arg(nd.y);
            out << QStringLiteral("    <path d=\"%1\" fill=\"%2\" stroke=\"%3\" stroke-width=\"2\"/>\n").arg(d, fill, stroke);
            if (isXorFamily(g.type)) {
                out << QStringLiteral("    <path d=\"M 0,0 Q 13,%1 0,%2\" fill=\"none\" stroke=\"%3\" stroke-width=\"2.1\"/>\n")
                           .arg(nd.h * 0.5).arg(nd.h).arg(stroke);
            }
            if (hasBubble) {
                out << QStringLiteral("    <circle cx=\"%1\" cy=\"%2\" r=\"4.5\" fill=\"%3\" stroke=\"%4\" stroke-width=\"2\"/>\n")
                           .arg(bubbleX).arg(nd.h * 0.5).arg(fill, stroke);
            }
            const double bw = hasBubble ? (nd.w - 10.0) : (nd.w - 2.0);
            const double lx = (g.type == fatag::GateType::NOT || g.type == fatag::GateType::BUFF) ? bw * 0.36 : bw * 0.45;
            out << QStringLiteral("    <text x=\"%1\" y=\"%2\" fill=\"#cbd5e1\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\" text-anchor=\"middle\" dominant-baseline=\"central\">%3</text>\n")
                       .arg(lx).arg(nd.h * 0.5).arg(QString::fromLatin1(fatag::gate_type_name(g.type)));
            out << QStringLiteral("    <text x=\"%1\" y=\"%2\" fill=\"#e2e8f0\" font-family=\"monospace\" font-size=\"10.5\" font-weight=\"600\">%3</text>\n")
                       .arg(nd.w + 4.0).arg(nd.h * 0.5 - 7.0).arg(xmlEscape(nd.label));
            out << QStringLiteral("  </g>\n");
            if (hasOvl) svgPill(nd.x + nd.w + 14.0, nd.y + nd.h * 0.5 + 12.0, netVals_[nd.netId]);
        }
    }

    for (const auto& badge : renderedBadges_) {
        out << QStringLiteral("  <rect x=\"%1\" y=\"%2\" width=\"32\" height=\"16\" rx=\"4\" fill=\"#ef4444\" stroke=\"#fecaca\" stroke-width=\"1\"/>\n")
                   .arg(badge.pos.x() - 16.0).arg(badge.pos.y() - 8.0);
        out << QStringLiteral("  <text x=\"%1\" y=\"%2\" fill=\"#ffffff\" font-family=\"monospace\" font-size=\"9.5\" font-weight=\"bold\" text-anchor=\"middle\" dominant-baseline=\"central\">%3</text>\n")
                   .arg(badge.pos.x()).arg(badge.pos.y()).arg(xmlEscape(badge.text));
    }

    out << QStringLiteral("</svg>\n");
    return true;
}
