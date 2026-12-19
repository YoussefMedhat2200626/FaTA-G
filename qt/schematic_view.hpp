#pragma once

#include "circuit.hpp"
#include "fault.hpp"
#include "logic.hpp"

#include <QGraphicsView>
#include <QPointF>
#include <QString>

#include <unordered_map>
#include <unordered_set>
#include <vector>

class QGraphicsScene;

class SchematicView : public QGraphicsView {
    Q_OBJECT

public:
    explicit SchematicView(QWidget* parent = nullptr);

    void loadCircuit(const fatag::Circuit& ckt, const fatag::FaultSet& fs);
    void clearCircuit();

    void setPiValues(const std::vector<fatag::Logic3>& piVals, bool overlayActive);
    void setActiveFault(int uncollapsedFaultId); // -1 clears
    void clearOverlay();
    void setSelectedEntity(int gateId, int netId);

    // Search & Cone-of-Influence (matches HTML release)
    int findNetByQuery(const QString& query) const;
    bool focusConeOnNet(int netId);
    void showFullCircuit();
    void setForceRenderAll(bool force);
    bool isLargeCircuitCapped() const { return cappedLarge_; }
    size_t renderedGateCount() const { return renderedGates_.size(); }
    bool isConeMode() const { return coneActive_; }

    void zoomInView();
    void zoomOutView();
    void fitCircuit();

    bool exportPng(const QString& path, QString& errMsg);
    bool exportSvg(const QString& path, QString& errMsg);

    fatag::Logic9 netValue(int netId) const;
    bool hasOverlay() const { return overlayActive_ || activeFaultId_ >= 0; }
    bool hasCircuit() const { return hasCircuit_; }

signals:
    void gateClicked(int gateId);
    void netClicked(int netId);
    void backgroundClicked();
    void layoutNoticeChanged(bool visible, const QString& message);

protected:
    void drawBackground(QPainter* painter, const QRectF& rect) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    enum class NodeKind { PI, Gate, PO, Dummy };

    struct LayoutNode {
        int id = -1;
        NodeKind kind = NodeKind::Dummy;
        int col = 0;
        int row = 0;
        int entityId = -1; // net_id for PI/PO/Dummy, gate_id for Gate
        int netId = -1;
        int numInputs = 0;
        double x = 0.0;
        double y = 0.0;
        double w = 0.0;
        double h = 0.0;
        double outX = 0.0;
        double outY = 0.0;
        std::vector<QPointF> inPins;
        QString label;
        fatag::GateType gateType = fatag::GateType::AND;
    };

    struct ColBand {
        double x = 0.0;
        double w = 84.0;
        QString label;
    };

    struct LayoutEdge {
        int netId = -1;
        int srcNode = -1;
        int dstNode = -1;
        int inputIdx = -1;
        bool isPoTap = false;
        std::vector<int> chain;
    };

    struct WireSegment {
        int netId = -1;
        std::vector<QPointF> pts;
        fatag::Logic9 value = fatag::kL9_X;
        bool isFaulted = false;
        bool isSelected = false;
        bool isDiff = false;
    };

    struct FaultBadge {
        QPointF pos;
        QString text;
    };

    struct JunctionDot {
        QPointF pos;
        int netId = -1;
        bool isFaulted = false;
    };

    void computeLayout();
    void evaluateLogic();
    void rebuildScene();
    std::unordered_set<int> computeConeGates(int netId) const;

    static std::vector<QPointF> simplifyPoints(const std::vector<QPointF>& raw);
    static QPainterPath buildRoundedOrthogonalPath(const std::vector<QPointF>& raw);
    static QString buildRoundedOrthogonalSvg(const std::vector<QPointF>& raw);
    static QColor colorForWire(const fatag::Logic9& v, bool hasOvl, bool isFaulted, bool isSelected,
                               double& widthOut, bool& dashedOut, bool& glowOut);
    static QString formatDualSymbol(const fatag::Logic9& v);
    static QString gateSvgPath(fatag::GateType type, double w, double h,
                               bool& hasBubble, double& bubbleX);
    static QString xmlEscape(const QString& s);

    QGraphicsScene* scene_ = nullptr;
    fatag::Circuit ckt_;
    fatag::FaultSet fs_;
    bool hasCircuit_ = false;
    bool forceRenderAll_ = false;
    bool cappedLarge_ = false;
    bool coneActive_ = false;
    std::unordered_set<int> visibleGateSet_;
    std::vector<int> renderedGates_;

    std::vector<fatag::Logic3> piVals_;
    bool overlayActive_ = false;
    int activeFaultId_ = -1;
    int selectedGateId_ = -1;
    int selectedNetId_ = -1;

    std::vector<fatag::Logic9> netVals_;
    std::vector<std::vector<fatag::Logic9>> gatePinVals_;
    std::vector<fatag::Logic9> poVals_;

    std::vector<LayoutNode> nodes_;
    std::vector<ColBand> colBands_;
    std::vector<LayoutEdge> edges_;
    std::unordered_map<int, double> stemSplitX_;
    std::unordered_map<int, std::vector<int>> netEdges_;
    std::vector<WireSegment> renderedWires_;
    std::vector<JunctionDot> renderedDots_;
    std::vector<FaultBadge> renderedBadges_;
    QRectF sceneBounds_{0, 0, 560, 320};

    QPoint pressPos_;
    bool leftPressed_ = false;
    bool userTransformed_ = false;
    bool needsInitialFit_ = false;
};
