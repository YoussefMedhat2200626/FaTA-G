#include "main_window.hpp"
#include "charts_widget.hpp"
#include "code_editor.hpp"
#include "parser.hpp"
#include "schematic_view.hpp"
#include "simulator.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLayout>
#include <QLayoutItem>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidgetItem>

#include <algorithm>
#include <sstream>
#include <tuple>
#include <utility>

namespace {

// ---------- Brand Logo Widget (exact match to HTML SVG NAND mark) ----------
class BrandLogoWidget : public QWidget {
public:
    explicit BrandLogoWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setFixedSize(36, 36);
    }

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
        p.setBrush(QColor(56, 189, 248, 36));
        p.setPen(QPen(QColor(56, 189, 248, 92), 1.0));
        p.drawRoundedRect(r, 8.0, 8.0);

        p.save();
        p.translate(4.5, 9.0);
        p.scale(27.0 / 36.0, 18.0 / 24.0);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0x38, 0xbd, 0xf8), 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

        QPainterPath gate;
        gate.moveTo(2.0, 3.0);
        gate.lineTo(14.0, 3.0);
        gate.arcTo(QRectF(5.0, 3.0, 18.0, 18.0), 90.0, -180.0);
        gate.lineTo(2.0, 21.0);
        gate.closeSubpath();
        p.drawPath(gate);
        p.drawEllipse(QPointF(26.5, 12.0), 3.0, 3.0);
        p.drawLine(QPointF(29.5, 12.0), QPointF(35.0, 12.0));
        p.restore();
    }
};

// ---------- Custom Status Badge Delegate for Detection Table ----------
class StatusBadgeDelegate : public QStyledItemDelegate {
public:
    explicit StatusBadgeDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);

        // Draw row background (orange tint if active fault row, else hover/default)
        QVariant bg = index.data(Qt::BackgroundRole);
        if (bg.isValid() && bg.canConvert<QBrush>()) {
            painter->fillRect(option.rect, bg.value<QBrush>());
        } else if (option.state & QStyle::State_Selected) {
            painter->fillRect(option.rect, QColor(249, 115, 22, 42));
        }

        // Bottom hairline divider
        painter->setPen(QColor(30, 41, 59, 178));
        painter->drawLine(option.rect.bottomLeft(), option.rect.bottomRight());

        const QString text = index.data(Qt::DisplayRole).toString();
        QColor pillBg(30, 41, 59, 200);
        QColor pillFg(203, 213, 225);
        if (text == QStringLiteral("DETECTED")) {
            pillBg = QColor(16, 185, 129, 46);
            pillFg = QColor(0x34, 0xd3, 0x99);
        } else if (text == QStringLiteral("UNDETECTABLE")) {
            pillBg = QColor(167, 139, 250, 52);
            pillFg = QColor(0xc4, 0xb5, 0xfd);
        } else if (text == QStringLiteral("ABORTED")) {
            pillBg = QColor(245, 158, 11, 52);
            pillFg = QColor(0xfb, 0xbf, 0x24);
        } else if (text == QStringLiteral("UNDETECTED")) {
            pillBg = QColor(239, 68, 68, 52);
            pillFg = QColor(0xf8, 0x71, 0x71);
        }

        QFont f = option.font;
        f.setBold(true);
        f.setPixelSize(10);
        painter->setFont(f);
        QFontMetrics fm(f);
        const int tw = fm.horizontalAdvance(text);
        const int pw = tw + 16;
        const int ph = 18;
        QRectF pill(option.rect.left() + 8,
                    option.rect.top() + (option.rect.height() - ph) * 0.5,
                    pw, ph);
        painter->setPen(Qt::NoPen);
        painter->setBrush(pillBg);
        painter->drawRoundedRect(pill, ph * 0.5, ph * 0.5);
        painter->setPen(pillFg);
        painter->drawText(pill, Qt::AlignCenter, text);
        painter->restore();
    }
};

} // namespace

// ---------- Lightweight FlowLayout (CSS flex-wrap equivalent) ----------
class FlowLayout : public QLayout {
public:
    explicit FlowLayout(QWidget* parent = nullptr, int hSpacing = 6, int vSpacing = 6)
        : QLayout(parent), hSpace_(hSpacing), vSpace_(vSpacing) {}

    ~FlowLayout() override {
        clearItems();
    }

    void clearItems() {
        while (!items_.isEmpty()) {
            QLayoutItem* item = items_.takeFirst();
            delete item->widget();
            delete item;
        }
    }

    void addItem(QLayoutItem* item) override { items_.append(item); }
    int count() const override { return items_.size(); }
    QLayoutItem* itemAt(int index) const override { return items_.value(index); }
    QLayoutItem* takeAt(int index) override {
        return (index >= 0 && index < items_.size()) ? items_.takeAt(index) : nullptr;
    }
    Qt::Orientations expandingDirections() const override { return {}; }
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int width) const override { return doLayout(QRect(0, 0, width, 0), true); }
    void setGeometry(const QRect& rect) override {
        QLayout::setGeometry(rect);
        doLayout(rect, false);
    }
    QSize sizeHint() const override { return minimumSize(); }
    QSize minimumSize() const override {
        QSize sz;
        for (const auto* item : items_) {
            sz = sz.expandedTo(item->minimumSize());
        }
        const QMargins m = contentsMargins();
        sz += QSize(m.left() + m.right(), m.top() + m.bottom());
        return sz;
    }

private:
    int doLayout(const QRect& rect, bool testOnly) const {
        const QMargins m = contentsMargins();
        QRect eff = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
        int x = eff.x();
        int y = eff.y();
        int lineH = 0;

        for (QLayoutItem* item : items_) {
            QSize hint = item->sizeHint();
            int nextX = x + hint.width() + hSpace_;
            if (nextX - hSpace_ > eff.right() && lineH > 0) {
                x = eff.x();
                y += lineH + vSpace_;
                nextX = x + hint.width() + hSpace_;
                lineH = 0;
            }
            if (!testOnly) {
                item->setGeometry(QRect(QPoint(x, y), hint));
            }
            x = nextX;
            lineH = std::max(lineH, hint.height());
        }
        return y + lineH - rect.y() + m.bottom();
    }

    QList<QLayoutItem*> items_;
    int hSpace_;
    int vSpace_;
};

namespace {

std::tuple<QString, int, QString> naturalBenchKey(const QString& name) {
    static const QRegularExpression re(QStringLiteral("^([A-Za-z]+)(\\d+)"));
    QRegularExpressionMatch m = re.match(name);
    if (m.hasMatch()) {
        return {m.captured(1), m.captured(2).toInt(), name};
    }
    return {name, 0, name};
}

QFrame* makePanelCard(QWidget* parent, const QString& objName = QStringLiteral("panelCard")) {
    auto* f = new QFrame(parent);
    f->setObjectName(objName);
    return f;
}

QFrame* makePanelHeader(const QString& title, const QString& mutedSuffix,
                        QHBoxLayout*& layoutOut, QWidget* parent) {
    auto* hdr = new QFrame(parent);
    hdr->setObjectName(QStringLiteral("panelHeader"));
    layoutOut = new QHBoxLayout(hdr);
    layoutOut->setContentsMargins(12, 7, 12, 7);
    layoutOut->setSpacing(8);

    QString rich = QStringLiteral("<span style='color:#cbd5e1;font-weight:700;letter-spacing:0.4px'>%1</span>")
                       .arg(title.toUpper());
    if (!mutedSuffix.isEmpty()) {
        rich += QStringLiteral(" <span style='color:#94a3b8;font-weight:400'>%1</span>").arg(mutedSuffix);
    }
    auto* lbl = new QLabel(rich, hdr);
    lbl->setObjectName(QStringLiteral("panelTitle"));
    layoutOut->addWidget(lbl);
    return hdr;
}

QFrame* createKpiCard(const QString& title, QLabel*& valOut, QWidget* parent) {
    auto* frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("kpiCard"));
    auto* v = new QVBoxLayout(frame);
    v->setContentsMargins(10, 8, 10, 8);
    v->setSpacing(3);

    auto* t = new QLabel(title, frame);
    t->setObjectName(QStringLiteral("kpiLabel"));
    valOut = new QLabel(QStringLiteral("—"), frame);
    valOut->setObjectName(QStringLiteral("kpiVal"));
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setBold(true);
    mono.setPixelSize(15);
    valOut->setFont(mono);

    v->addWidget(t);
    v->addWidget(valOut);
    return frame;
}

QString faultStatusLabel(fatag::FaultStatus st) {
    switch (st) {
        case fatag::FaultStatus::DETECTED:   return QStringLiteral("DETECTED");
        case fatag::FaultStatus::REDUNDANT:  return QStringLiteral("UNDETECTABLE");
        case fatag::FaultStatus::ABORTED:    return QStringLiteral("ABORTED");
        case fatag::FaultStatus::UNDETECTED: return QStringLiteral("UNDETECTED");
    }
    return QStringLiteral("UNKNOWN");
}

QString htmlEscape(const QString& s) {
    return s.toHtmlEscaped();
}

} // namespace

MainWindow::MainWindow(const QString& initialBenchPath, QWidget* parent)
    : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("FaTA-G — Fault Analysis & ATPG Workbench"));
    resize(1380, 840);

    setupUi();
    applyDarkTheme();
    discoverBenchmarks();

    if (!initialBenchPath.isEmpty()) {
        loadBenchFile(initialBenchPath);
    } else {
        int c17Idx = -1;
        for (int i = 0; i < benchmarkCombo_->count(); ++i) {
            if (benchmarkCombo_->itemText(i) == QStringLiteral("c17.bench")) {
                c17Idx = i;
                break;
            }
        }
        if (c17Idx >= 0) {
            benchmarkCombo_->setCurrentIndex(c17Idx);
            onBenchmarkSelected(c17Idx);
        }
    }
}

MainWindow::~MainWindow() {
    joinWorker();
}

void MainWindow::joinWorker() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

size_t MainWindow::idWidth(size_t count) {
    size_t w = 3;
    size_t v = count;
    size_t d = 0;
    while (v > 0) {
        v /= 10;
        ++d;
    }
    return std::max(w, d);
}

QString MainWindow::formatId(QChar prefix, size_t oneBased, size_t width) {
    return QString(prefix) + QStringLiteral("%1").arg(oneBased, static_cast<int>(width), 10, QLatin1Char('0'));
}

QString MainWindow::formatDualSym(const fatag::Logic9& v) {
    if (v.is_d()) return QStringLiteral("D");
    if (v.is_dbar()) return QStringLiteral("D\u0304");
    if (v.good == fatag::Logic3::ONE && v.faulty == fatag::Logic3::ONE) return QStringLiteral("1");
    if (v.good == fatag::Logic3::ZERO && v.faulty == fatag::Logic3::ZERO) return QStringLiteral("0");
    if (v.good == fatag::Logic3::X && v.faulty == fatag::Logic3::X) return QStringLiteral("X");
    return QStringLiteral("%1/%2")
        .arg(QLatin1Char(fatag::logic3_char(v.good)))
        .arg(QLatin1Char(fatag::logic3_char(v.faulty)));
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // ========== TOP BAR (matches HTML release) ==========
    auto* topBar = new QFrame(central);
    topBar->setObjectName(QStringLiteral("topBar"));
    auto* topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(16, 10, 16, 10);
    topLay->setSpacing(10);

    topLay->addWidget(new BrandLogoWidget(topBar));
    auto* brandTextLay = new QVBoxLayout();
    brandTextLay->setSpacing(0);
    brandTextLay->setContentsMargins(0, 0, 0, 0);
    auto* brandTitle = new QLabel(QStringLiteral("FaTA-G Workbench"), topBar);
    brandTitle->setObjectName(QStringLiteral("brandTitle"));
    auto* brandSub = new QLabel(QStringLiteral("Fault Analysis, Parser Schematic & PODEM ATPG"), topBar);
    brandSub->setObjectName(QStringLiteral("brandSub"));
    brandTextLay->addWidget(brandTitle);
    brandTextLay->addWidget(brandSub);
    topLay->addLayout(brandTextLay);
    topLay->addStretch(1);

    auto* benchLbl = new QLabel(QStringLiteral("Benchmark"), topBar);
    benchLbl->setObjectName(QStringLiteral("mutedLabel"));
    benchmarkCombo_ = new QComboBox(topBar);
    benchmarkCombo_->setMinimumWidth(115);

    auto* uploadBtn = new QPushButton(QStringLiteral("Upload .bench"), topBar);
    uploadBtn->setObjectName(QStringLiteral("secondaryBtn"));
    parseBtn_ = new QPushButton(QStringLiteral("Parse && Draw"), topBar);
    parseBtn_->setObjectName(QStringLiteral("secondaryBtn"));
    runBtn_ = new QPushButton(QStringLiteral("Run FaTA-G"), topBar);
    runBtn_->setObjectName(QStringLiteral("primaryBtn"));

    topLay->addWidget(benchLbl);
    topLay->addWidget(benchmarkCombo_);
    topLay->addWidget(uploadBtn);
    topLay->addWidget(parseBtn_);
    topLay->addWidget(runBtn_);
    root->addWidget(topBar);

    // ========== FULL-WIDTH ERROR BANNER (MULTI-ERROR DIAGNOSTICS) ==========
    errorBanner_ = new QFrame(central);
    errorBanner_->setObjectName(QStringLiteral("errorBanner"));
    errorBanner_->setVisible(false);
    auto* errOuter = new QVBoxLayout(errorBanner_);
    errOuter->setContentsMargins(16, 6, 16, 6);
    errOuter->setSpacing(4);

    auto* errLay = new QHBoxLayout();
    errLay->setContentsMargins(0, 0, 0, 0);
    errLay->setSpacing(10);
    errorBadge_ = new QLabel(errorBanner_);
    errorBadge_->setObjectName(QStringLiteral("errorBadge"));
    errorText_ = new QLabel(errorBanner_);
    errorText_->setWordWrap(true);
    auto* dismissBtn = new QPushButton(QStringLiteral("×"), errorBanner_);
    dismissBtn->setObjectName(QStringLiteral("iconBtn"));
    dismissBtn->setFixedSize(24, 24);
    errLay->addWidget(errorBadge_);
    errLay->addWidget(errorText_, 1);
    errLay->addWidget(dismissBtn);
    errOuter->addLayout(errLay);

    errorList_ = new QListWidget(errorBanner_);
    errorList_->setObjectName(QStringLiteral("errorList"));
    errorList_->setVisible(false);
    errorList_->setFrameShape(QFrame::NoFrame);
    errorList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    QFont errMono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    errMono.setPixelSize(11);
    errorList_->setFont(errMono);
    connect(errorList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (!item) return;
        int ln = item->data(Qt::UserRole).toInt();
        if (ln > 0) editor_->scrollToLine(ln);
    });
    errOuter->addWidget(errorList_);
    root->addWidget(errorBanner_);

    // ========== WORKSPACE (2-COLUMN: 320px SIDEBAR | SCHEMATIC + DOCK) ==========
    auto* workspace = new QWidget(central);
    auto* wsLay = new QHBoxLayout(workspace);
    wsLay->setContentsMargins(10, 10, 10, 10);
    wsLay->setSpacing(10);

    // ----- LEFT SIDEBAR -----
    auto* sidebar = new QWidget(workspace);
    sidebar->setFixedWidth(320);
    auto* sbLay = new QVBoxLayout(sidebar);
    sbLay->setContentsMargins(0, 0, 0, 0);
    sbLay->setSpacing(10);

    // Card 1: Netlist Editor
    auto* editorCard = makePanelCard(sidebar);
    auto* edCardLay = new QVBoxLayout(editorCard);
    edCardLay->setContentsMargins(0, 0, 0, 0);
    edCardLay->setSpacing(0);

    QHBoxLayout* edHdrLay = nullptr;
    auto* edHdr = makePanelHeader(QStringLiteral("Netlist (.bench)"), QString(), edHdrLay, editorCard);
    edHdrLay->addStretch(1);
    netlistFilePill_ = new QLabel(QStringLiteral("c17.bench"), edHdr);
    netlistFilePill_->setObjectName(QStringLiteral("pill"));
    edHdrLay->addWidget(netlistFilePill_);
    edCardLay->addWidget(edHdr);

    editor_ = new BenchCodeEditor(editorCard);
    edCardLay->addWidget(editor_, 1);
    sbLay->addWidget(editorCard, 1);

    // Card 2: Engine Configuration (2-column grid matching HTML release)
    auto* cfgCard = makePanelCard(sidebar);
    auto* cfgCardLay = new QVBoxLayout(cfgCard);
    cfgCardLay->setContentsMargins(0, 0, 0, 0);
    cfgCardLay->setSpacing(0);

    QHBoxLayout* cfgHdrLay = nullptr;
    cfgCardLay->addWidget(makePanelHeader(QStringLiteral("Engine Configuration"), QString(), cfgHdrLay, cfgCard));

    auto* cfgBody = new QWidget(cfgCard);
    auto* cfgBodyLay = new QVBoxLayout(cfgBody);
    cfgBodyLay->setContentsMargins(12, 10, 12, 10);
    cfgBodyLay->setSpacing(7);

    auto makeField = [&](const QString& labelText, QWidget* input) {
        auto* wrap = new QWidget(cfgBody);
        auto* wl = new QVBoxLayout(wrap);
        wl->setContentsMargins(0, 0, 0, 0);
        wl->setSpacing(3);
        auto* l = new QLabel(labelText, wrap);
        l->setObjectName(QStringLiteral("fieldLabel"));
        wl->addWidget(l);
        wl->addWidget(input);
        return wrap;
    };

    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(7);

    modeCombo_ = new QComboBox(cfgBody);
    modeCombo_->addItem(QStringLiteral("atpg (PODEM)"), QStringLiteral("atpg"));
    modeCombo_->addItem(QStringLiteral("faultsim (PPSFP)"), QStringLiteral("faultsim"));

    collapseCombo_ = new QComboBox(cfgBody);
    collapseCombo_->addItem(QStringLiteral("equiv"), QStringLiteral("equiv"));
    collapseCombo_->addItem(QStringLiteral("none"), QStringLiteral("none"));

    fillCombo_ = new QComboBox(cfgBody);
    fillCombo_->addItem(QStringLiteral("random"), QStringLiteral("random"));
    fillCombo_->addItem(QStringLiteral("zero"), QStringLiteral("zero"));

    seedSpin_ = new QSpinBox(cfgBody);
    seedSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    seedSpin_->setRange(0, 999999999);
    seedSpin_->setValue(1);

    backtrackSpin_ = new QSpinBox(cfgBody);
    backtrackSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    backtrackSpin_->setRange(0, 1000000);
    backtrackSpin_->setValue(1000);

    timeLimitSpin_ = new QDoubleSpinBox(cfgBody);
    timeLimitSpin_->setButtonSymbols(QAbstractSpinBox::NoButtons);
    timeLimitSpin_->setRange(0.1, 3600.0);
    timeLimitSpin_->setDecimals(0);
    timeLimitSpin_->setValue(60.0);

    grid->addWidget(makeField(QStringLiteral("Mode"), modeCombo_), 0, 0);
    grid->addWidget(makeField(QStringLiteral("Collapse"), collapseCombo_), 0, 1);
    grid->addWidget(makeField(QStringLiteral("X-Fill"), fillCombo_), 1, 0);
    grid->addWidget(makeField(QStringLiteral("Seed"), seedSpin_), 1, 1);
    grid->addWidget(makeField(QStringLiteral("Backtrack Limit"), backtrackSpin_), 2, 0);
    grid->addWidget(makeField(QStringLiteral("Time Limit (s)"), timeLimitSpin_), 2, 1);
    cfgBodyLay->addLayout(grid);

    noDropCheck_ = new QCheckBox(QStringLiteral("Disable fault dropping (--no-drop)"), cfgBody);
    cfgBodyLay->addWidget(noDropCheck_);

    auto* vecHdrLay = new QHBoxLayout();
    vecHdrLay->setContentsMargins(0, 2, 0, 0);
    auto* vecLbl = new QLabel(QStringLiteral("Vector File (optional seeds; req. for faultsim)"), cfgBody);
    vecLbl->setObjectName(QStringLiteral("fieldLabel"));
    auto* openVecBtn = new QPushButton(QStringLiteral("Load"), cfgBody);
    openVecBtn->setObjectName(QStringLiteral("xsBtn"));
    vecHdrLay->addWidget(vecLbl, 1);
    vecHdrLay->addWidget(openVecBtn);
    cfgBodyLay->addLayout(vecHdrLay);

    vectorsEdit_ = new QPlainTextEdit(cfgBody);
    vectorsEdit_->setPlaceholderText(QStringLiteral("# One vector per line, e.g.\n10100\n01X11"));
    vectorsEdit_->setFixedHeight(62);
    QFont monoSmall = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    monoSmall.setPixelSize(11);
    vectorsEdit_->setFont(monoSmall);
    cfgBodyLay->addWidget(vectorsEdit_);

    cfgCardLay->addWidget(cfgBody);
    sbLay->addWidget(cfgCard, 0);
    wsLay->addWidget(sidebar);

    // ----- RIGHT MAIN COLUMN (Vertical Splitter: Schematic TOP | Dock BOTTOM) -----
    auto* mainSplit = new QSplitter(Qt::Vertical, workspace);
    mainSplit->setHandleWidth(8);

    // --- TOP: Circuit Schematic Card ---
    auto* schCard = makePanelCard(mainSplit);
    auto* schCardLay = new QVBoxLayout(schCard);
    schCardLay->setContentsMargins(0, 0, 0, 0);
    schCardLay->setSpacing(0);

    // Schematic header + toolbar (matching HTML 2-row wrapped header)
    auto* schTop = new QFrame(schCard);
    schTop->setObjectName(QStringLiteral("panelHeader"));
    auto* schTopLay = new QVBoxLayout(schTop);
    schTopLay->setContentsMargins(12, 7, 12, 7);
    schTopLay->setSpacing(6);

    auto* schRow1 = new QHBoxLayout();
    schRow1->setSpacing(8);
    auto* schTitle = new QLabel(
        QStringLiteral("<span style='color:#cbd5e1;font-weight:700;letter-spacing:0.4px'>CIRCUIT SCHEMATIC</span> "
                       "<span style='color:#94a3b8;font-weight:400'>(drawn from C++ parser)</span>"),
        schTop);
    schTitle->setObjectName(QStringLiteral("panelTitle"));
    graphStatsPill_ = new QLabel(QStringLiteral("Ready"), schTop);
    graphStatsPill_->setObjectName(QStringLiteral("pillAccent"));
    schRow1->addWidget(schTitle);
    schRow1->addWidget(graphStatsPill_);
    schRow1->addStretch(1);
    schTopLay->addLayout(schRow1);

    auto* schRow2 = new QHBoxLayout();
    schRow2->setSpacing(6);
    nodeSearch_ = new QLineEdit(schTop);
    nodeSearch_->setPlaceholderText(QStringLiteral("Find net / gate..."));
    nodeSearch_->setFixedWidth(155);
    auto* coneBtn = new QPushButton(QStringLiteral("Cone"), schTop);
    coneBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* fullBtn = new QPushButton(QStringLiteral("Full"), schTop);
    fullBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* zoomOutBtn = new QPushButton(QStringLiteral("−"), schTop);
    zoomOutBtn->setObjectName(QStringLiteral("xsBtn"));
    zoomOutBtn->setFixedWidth(26);
    auto* fitBtn = new QPushButton(QStringLiteral("Fit"), schTop);
    fitBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* zoomInBtn = new QPushButton(QStringLiteral("+"), schTop);
    zoomInBtn->setObjectName(QStringLiteral("xsBtn"));
    zoomInBtn->setFixedWidth(26);
    clearOverlayBtn_ = new QPushButton(QStringLiteral("Clear Overlay"), schTop);
    clearOverlayBtn_->setObjectName(QStringLiteral("xsBtn"));
    clearOverlayBtn_->setVisible(false);
    auto* expSvgBtn = new QPushButton(QStringLiteral("Export SVG"), schTop);
    expSvgBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* expPngBtn = new QPushButton(QStringLiteral("PNG"), schTop);
    expPngBtn->setObjectName(QStringLiteral("xsBtn"));

    schRow2->addWidget(nodeSearch_);
    schRow2->addWidget(coneBtn);
    schRow2->addWidget(fullBtn);
    schRow2->addSpacing(4);
    schRow2->addWidget(zoomOutBtn);
    schRow2->addWidget(fitBtn);
    schRow2->addWidget(zoomInBtn);
    schRow2->addSpacing(4);
    schRow2->addWidget(clearOverlayBtn_);
    schRow2->addWidget(expSvgBtn);
    schRow2->addWidget(expPngBtn);
    schRow2->addStretch(1);
    schTopLay->addLayout(schRow2);
    schCardLay->addWidget(schTop);

    // Overlay Bar
    overlayBar_ = new QFrame(schCard);
    overlayBar_->setObjectName(QStringLiteral("overlayBar"));
    overlayBar_->setVisible(false);
    auto* ovbLay = new QHBoxLayout(overlayBar_);
    ovbLay->setContentsMargins(12, 4, 12, 4);
    overlayDesc_ = new QLabel(overlayBar_);
    overlayDesc_->setObjectName(QStringLiteral("overlayText"));
    auto* legend = new QLabel(
        QStringLiteral("<span style='color:#38bdf8'>●</span> <span style='color:#cbd5e1'>0</span> &nbsp;&nbsp;"
                       "<span style='color:#10b981'>●</span> <span style='color:#cbd5e1'>1</span> &nbsp;&nbsp;"
                       "<span style='color:#64748b'>●</span> <span style='color:#cbd5e1'>X</span> &nbsp;&nbsp;"
                       "<span style='color:#f97316'>●</span> <span style='color:#cbd5e1'>D / D&#772;</span>"),
        overlayBar_);
    ovbLay->addWidget(overlayDesc_, 1);
    ovbLay->addWidget(legend);
    schCardLay->addWidget(overlayBar_);

    // Large Circuit Notice Bar
    largeNoticeBar_ = new QFrame(schCard);
    largeNoticeBar_->setObjectName(QStringLiteral("noticeBar"));
    largeNoticeBar_->setVisible(false);
    auto* noticeLay = new QHBoxLayout(largeNoticeBar_);
    noticeLay->setContentsMargins(12, 5, 12, 5);
    largeNoticeMsg_ = new QLabel(largeNoticeBar_);
    largeNoticeMsg_->setWordWrap(true);
    auto* renderAllBtn = new QPushButton(QStringLiteral("Render All Gates"), largeNoticeBar_);
    renderAllBtn->setObjectName(QStringLiteral("primaryXsBtn"));
    noticeLay->addWidget(largeNoticeMsg_, 1);
    noticeLay->addWidget(renderAllBtn);
    schCardLay->addWidget(largeNoticeBar_);

    // Schematic Canvas
    schematic_ = new SchematicView(schCard);
    schCardLay->addWidget(schematic_, 1);

    // --- BOTTOM: Analysis Dock (matches HTML 5 tabs) ---
    auto* dockCard = makePanelCard(mainSplit);
    auto* dockCardLay = new QVBoxLayout(dockCard);
    dockCardLay->setContentsMargins(0, 0, 0, 0);
    dockCardLay->setSpacing(0);

    dockTabs_ = new QTabWidget(dockCard);
    dockTabs_->setObjectName(QStringLiteral("dockTabs"));
    dockTabs_->tabBar()->setDrawBase(false);

    // Tab 1: Overview & Charts
    auto* overviewTab = new QWidget(dockTabs_);
    auto* ovLay = new QVBoxLayout(overviewTab);
    ovLay->setContentsMargins(12, 10, 12, 10);
    ovLay->setSpacing(10);

    auto* kpiRow = new QHBoxLayout();
    kpiRow->setSpacing(8);
    kpiRow->addWidget(createKpiCard(QStringLiteral("Fault Coverage (FC)"), kpiFc_, overviewTab), 1);
    kpiRow->addWidget(createKpiCard(QStringLiteral("Test Coverage (TC)"), kpiTc_, overviewTab), 1);
    kpiRow->addWidget(createKpiCard(QStringLiteral("ATPG Effectiveness (AE)"), kpiAe_, overviewTab), 1);
    kpiRow->addWidget(createKpiCard(QStringLiteral("Detected / Undet / Abort"), kpiDua_, overviewTab), 1);
    kpiRow->addWidget(createKpiCard(QStringLiteral("Patterns (Before → After)"), kpiPatterns_, overviewTab), 1);
    kpiRow->addWidget(createKpiCard(QStringLiteral("CPU Time"), kpiCpu_, overviewTab), 1);
    ovLay->addLayout(kpiRow);

    charts_ = new ChartsPanel(overviewTab);
    ovLay->addWidget(charts_, 1);
    dockTabs_->addTab(overviewTab, QStringLiteral("Overview && Charts"));

    // Tab 2: Parser Inspector & Interactive PI Simulation
    auto* inspTab = new QWidget(dockTabs_);
    auto* inspGrid = new QHBoxLayout(inspTab);
    inspGrid->setContentsMargins(12, 10, 12, 10);
    inspGrid->setSpacing(10);

    auto* inspLeft = new QFrame(inspTab);
    inspLeft->setObjectName(QStringLiteral("subCard"));
    auto* ilLay = new QVBoxLayout(inspLeft);
    ilLay->setContentsMargins(10, 8, 10, 8);
    ilLay->setSpacing(6);
    auto* ilTitle = new QLabel(QStringLiteral("SELECTED ELEMENT (PARSER GRAPH DATA)"), inspLeft);
    ilTitle->setObjectName(QStringLiteral("subCardTitle"));
    inspectorBrowser_ = new QTextBrowser(inspLeft);
    inspectorBrowser_->setFrameShape(QFrame::NoFrame);
    inspectorBrowser_->setHtml(QStringLiteral(
        "<p style='color:#94a3b8;font-size:12px;'>Click any PI, Gate, PO, or wire in the schematic to inspect its parser data (ID, level, driver gate, fanout branches, source line, SCOAP metrics, and fault sites).</p>"));
    ilLay->addWidget(ilTitle);
    ilLay->addWidget(inspectorBrowser_, 1);

    auto* inspRight = new QFrame(inspTab);
    inspRight->setObjectName(QStringLiteral("subCard"));
    auto* irLay = new QVBoxLayout(inspRight);
    irLay->setContentsMargins(10, 8, 10, 8);
    irLay->setSpacing(8);
    auto* irHead = new QHBoxLayout();
    auto* irTitle = new QLabel(QStringLiteral("LIVE INTERACTIVE SIMULATION (0 / 1 / X)"), inspRight);
    irTitle->setObjectName(QStringLiteral("subCardTitle"));
    auto* all0Btn = new QPushButton(QStringLiteral("All 0"), inspRight);
    all0Btn->setObjectName(QStringLiteral("xsBtn"));
    auto* all1Btn = new QPushButton(QStringLiteral("All 1"), inspRight);
    all1Btn->setObjectName(QStringLiteral("xsBtn"));
    auto* allXBtn = new QPushButton(QStringLiteral("All X"), inspRight);
    allXBtn->setObjectName(QStringLiteral("xsBtn"));
    irHead->addWidget(irTitle);
    irHead->addStretch(1);
    irHead->addWidget(all0Btn);
    irHead->addWidget(all1Btn);
    irHead->addWidget(allXBtn);
    irLay->addLayout(irHead);

    auto* piScroll = new QScrollArea(inspRight);
    piScroll->setWidgetResizable(true);
    piScroll->setFrameShape(QFrame::NoFrame);
    piChipContainer_ = new QWidget(piScroll);
    piChipLayout_ = new FlowLayout(piChipContainer_, 6, 6);
    piScroll->setWidget(piChipContainer_);
    irLay->addWidget(piScroll, 1);

    inspGrid->addWidget(inspLeft, 1);
    inspGrid->addWidget(inspRight, 1);
    dockTabs_->addTab(inspTab, QStringLiteral("Parser Inspector"));

    // Tab 3: Detection Table
    auto* faultsTab = new QWidget(dockTabs_);
    auto* fLay = new QVBoxLayout(faultsTab);
    fLay->setContentsMargins(12, 10, 12, 10);
    fLay->setSpacing(8);

    auto* fTools = new QHBoxLayout();
    fTools->setSpacing(8);
    faultSearch_ = new QLineEdit(faultsTab);
    faultSearch_->setPlaceholderText(QStringLiteral("Filter by fault ID, line name, vector..."));
    faultSearch_->setMinimumWidth(260);
    faultStatusCombo_ = new QComboBox(faultsTab);
    faultStatusCombo_->addItems({QStringLiteral("All Statuses"), QStringLiteral("DETECTED"),
                                 QStringLiteral("UNDETECTABLE"), QStringLiteral("ABORTED"),
                                 QStringLiteral("UNDETECTED")});
    faultTypeCombo_ = new QComboBox(faultsTab);
    faultTypeCombo_->addItems({QStringLiteral("SA0 & SA1"), QStringLiteral("SA0 only"),
                               QStringLiteral("SA1 only")});
    auto* fHint = new QLabel(QStringLiteral("Click any row to highlight the fault site & sensitized path in the schematic."), faultsTab);
    fHint->setObjectName(QStringLiteral("hintLabel"));
    fTools->addWidget(faultSearch_);
    fTools->addWidget(faultStatusCombo_);
    fTools->addWidget(faultTypeCombo_);
    fTools->addWidget(fHint, 1);
    fLay->addLayout(fTools);

    faultTable_ = new QTableWidget(0, 5, faultsTab);
    faultTable_->setHorizontalHeaderLabels({
        QStringLiteral("Fault ID"),
        QStringLiteral("Line (Stem / Branch)"),
        QStringLiteral("Type"),
        QStringLiteral("Status"),
        QStringLiteral("Detecting Vector(s)")
    });
    faultTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    faultTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    faultTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    faultTable_->setShowGrid(false);
    faultTable_->verticalHeader()->setVisible(false);
    faultTable_->verticalHeader()->setDefaultSectionSize(28);
    faultTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    faultTable_->horizontalHeader()->setStretchLastSection(true);
    faultTable_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    faultTable_->setItemDelegateForColumn(3, new StatusBadgeDelegate(faultTable_));
    QFont tableMono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    tableMono.setPixelSize(11);
    faultTable_->setFont(tableMono);
    fLay->addWidget(faultTable_, 1);
    dockTabs_->addTab(faultsTab, QStringLiteral("Detection Table  0"));

    // Tab 4: Test Vectors (clickable chip grid matching HTML)
    auto* vecTab = new QWidget(dockTabs_);
    auto* vLay = new QVBoxLayout(vecTab);
    vLay->setContentsMargins(12, 10, 12, 10);
    vLay->setSpacing(8);
    auto* vHint = new QLabel(QStringLiteral("Click any vector below to simulate it live on the circuit schematic."), vecTab);
    vHint->setObjectName(QStringLiteral("hintLabel"));
    vLay->addWidget(vHint);

    auto* vecScroll = new QScrollArea(vecTab);
    vecScroll->setWidgetResizable(true);
    vecScroll->setFrameShape(QFrame::NoFrame);
    vectorChipContainer_ = new QWidget(vecScroll);
    vectorChipLayout_ = new FlowLayout(vectorChipContainer_, 6, 6);
    vecScroll->setWidget(vectorChipContainer_);
    vLay->addWidget(vecScroll, 1);
    dockTabs_->addTab(vecTab, QStringLiteral("Test Vectors  0"));

    // Tab 5: Reports (TXT / JSON)
    auto* repTab = new QWidget(dockTabs_);
    auto* rLay = new QVBoxLayout(repTab);
    rLay->setContentsMargins(12, 10, 12, 10);
    rLay->setSpacing(8);

    auto* repTools = new QHBoxLayout();
    repTools->setSpacing(6);
    showTxtBtn_ = new QPushButton(QStringLiteral("Text Report (.txt)"), repTab);
    showTxtBtn_->setObjectName(QStringLiteral("primaryXsBtn"));
    showJsonBtn_ = new QPushButton(QStringLiteral("JSON Report (.json)"), repTab);
    showJsonBtn_->setObjectName(QStringLiteral("xsBtn"));
    auto* copyBtn = new QPushButton(QStringLiteral("Copy"), repTab);
    copyBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* dlTxtBtn = new QPushButton(QStringLiteral("Download .report.txt"), repTab);
    dlTxtBtn->setObjectName(QStringLiteral("xsBtn"));
    auto* dlJsonBtn = new QPushButton(QStringLiteral("Download .report.json"), repTab);
    dlJsonBtn->setObjectName(QStringLiteral("xsBtn"));

    repTools->addWidget(showTxtBtn_);
    repTools->addWidget(showJsonBtn_);
    repTools->addStretch(1);
    repTools->addWidget(copyBtn);
    repTools->addWidget(dlTxtBtn);
    repTools->addWidget(dlJsonBtn);
    rLay->addLayout(repTools);

    reportPreview_ = new QPlainTextEdit(repTab);
    reportPreview_->setObjectName(QStringLiteral("reportPreview"));
    reportPreview_->setReadOnly(true);
    reportPreview_->setLineWrapMode(QPlainTextEdit::NoWrap);
    reportPreview_->setFont(monoSmall);
    reportPreview_->setPlainText(QStringLiteral("Click \"Run FaTA-G\" to generate text and JSON reports."));
    rLay->addWidget(reportPreview_, 1);
    dockTabs_->addTab(repTab, QStringLiteral("Reports (TXT / JSON)"));

    dockCardLay->addWidget(dockTabs_);

    mainSplit->addWidget(schCard);
    mainSplit->addWidget(dockCard);
    mainSplit->setStretchFactor(0, 13);
    mainSplit->setStretchFactor(1, 11);
    mainSplit->setSizes({410, 315});

    wsLay->addWidget(mainSplit, 1);
    root->addWidget(workspace, 1);

    setCentralWidget(central);
    statusBar()->showMessage(QStringLiteral("Ready — Pure C++20 / Qt 6 engine loaded in-process."));

    // ========== WIRE SIGNALS ==========
    connect(benchmarkCombo_, QOverload<int>::of(&QComboBox::activated),
            this, &MainWindow::onBenchmarkSelected);
    connect(uploadBtn, &QPushButton::clicked, this, &MainWindow::onOpenBenchFile);
    connect(openVecBtn, &QPushButton::clicked, this, &MainWindow::onOpenVectorFile);
    connect(parseBtn_, &QPushButton::clicked, this, &MainWindow::onParseClicked);
    connect(runBtn_, &QPushButton::clicked, this, &MainWindow::onRunClicked);
    connect(dismissBtn, &QPushButton::clicked, this, &MainWindow::clearErrorBanner);

    connect(nodeSearch_, &QLineEdit::returnPressed, this, &MainWindow::onFindConeClicked);
    connect(coneBtn, &QPushButton::clicked, this, &MainWindow::onFindConeClicked);
    connect(fullBtn, &QPushButton::clicked, this, &MainWindow::onShowFullClicked);
    connect(zoomOutBtn, &QPushButton::clicked, schematic_, &SchematicView::zoomOutView);
    connect(zoomInBtn, &QPushButton::clicked, schematic_, &SchematicView::zoomInView);
    connect(fitBtn, &QPushButton::clicked, schematic_, &SchematicView::fitCircuit);
    connect(clearOverlayBtn_, &QPushButton::clicked, this, &MainWindow::onClearOverlayClicked);
    connect(expSvgBtn, &QPushButton::clicked, this, &MainWindow::onExportSvg);
    connect(expPngBtn, &QPushButton::clicked, this, &MainWindow::onExportPng);
    connect(renderAllBtn, &QPushButton::clicked, this, &MainWindow::onRenderAllGatesClicked);

    connect(schematic_, &SchematicView::layoutNoticeChanged, this, &MainWindow::onLayoutNoticeChanged);
    connect(schematic_, &SchematicView::gateClicked, this, &MainWindow::onGateClicked);
    connect(schematic_, &SchematicView::netClicked, this, &MainWindow::onNetClicked);
    connect(schematic_, &SchematicView::backgroundClicked, this, &MainWindow::onBackgroundClicked);

    connect(all0Btn, &QPushButton::clicked, this, [this]() { onPiAllSet(fatag::Logic3::ZERO); });
    connect(all1Btn, &QPushButton::clicked, this, [this]() { onPiAllSet(fatag::Logic3::ONE); });
    connect(allXBtn, &QPushButton::clicked, this, [this]() { onPiAllSet(fatag::Logic3::X); });

    connect(faultSearch_, &QLineEdit::textChanged, this, &MainWindow::onFilterFaults);
    connect(faultStatusCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFilterFaults);
    connect(faultTypeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onFilterFaults);
    connect(faultTable_, &QTableWidget::cellClicked, this, &MainWindow::onFaultRowClicked);

    connect(showTxtBtn_, &QPushButton::clicked, this, [this]() {
        showJsonReport_ = false;
        showTxtBtn_->setObjectName(QStringLiteral("primaryXsBtn"));
        showJsonBtn_->setObjectName(QStringLiteral("xsBtn"));
        showTxtBtn_->style()->polish(showTxtBtn_);
        showJsonBtn_->style()->polish(showJsonBtn_);
        onReportFormatChanged();
    });
    connect(showJsonBtn_, &QPushButton::clicked, this, [this]() {
        showJsonReport_ = true;
        showJsonBtn_->setObjectName(QStringLiteral("primaryXsBtn"));
        showTxtBtn_->setObjectName(QStringLiteral("xsBtn"));
        showTxtBtn_->style()->polish(showTxtBtn_);
        showJsonBtn_->style()->polish(showJsonBtn_);
        onReportFormatChanged();
    });
    connect(copyBtn, &QPushButton::clicked, this, &MainWindow::onCopyReport);
    connect(dlTxtBtn, &QPushButton::clicked, this, &MainWindow::onExportTxt);
    connect(dlJsonBtn, &QPushButton::clicked, this, &MainWindow::onExportJson);
}

void MainWindow::applyDarkTheme() {
    setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget {
            background-color: #0b1120;
            color: #e2e8f0;
            font-size: 12px;
        }
        QLabel {
            background-color: transparent;
        }
        #topBar {
            background-color: #111827;
            border-bottom: 1px solid #1e293b;
        }
        #brandTitle {
            font-size: 15px;
            font-weight: 700;
            color: #f8fafc;
        }
        #brandSub {
            font-size: 11px;
            color: #94a3b8;
        }
        #mutedLabel, #fieldLabel, #hintLabel {
            color: #94a3b8;
            font-size: 11px;
        }
        #panelCard {
            background-color: #111827;
            border: 1px solid #1e293b;
            border-radius: 8px;
        }
        #panelHeader {
            background-color: #0d1424;
            border: none;
            border-bottom: 1px solid #1e293b;
            border-top-left-radius: 8px;
            border-top-right-radius: 8px;
        }
        #panelTitle {
            font-size: 12px;
            background: transparent;
        }
        #subCard {
            background-color: #0f172a;
            border: 1px solid #1e293b;
            border-radius: 6px;
        }
        #subCardTitle {
            color: #94a3b8;
            font-size: 11px;
            font-weight: 700;
            background: transparent;
        }
        QFrame#panelHeader #pill {
            background-color: #1e293b;
            color: #cbd5e1;
            border-radius: 9px;
            padding: 2px 8px;
            font-size: 11px;
            font-family: monospace;
        }
        QFrame#panelHeader #pillAccent {
            background-color: rgba(56, 189, 248, 0.14);
            color: #38bdf8;
            border: 1px solid rgba(56, 189, 248, 0.30);
            border-radius: 9px;
            padding: 2px 8px;
            font-size: 11px;
            font-family: monospace;
        }
        #primaryBtn {
            background-color: #0284c7;
            color: #ffffff;
            border: 1px solid transparent;
            border-radius: 6px;
            padding: 6px 14px;
            font-weight: 600;
        }
        #primaryBtn:hover { background-color: #0369a1; }
        #primaryBtn:disabled { background-color: #0c4a6e; color: #94a3b8; }
        #secondaryBtn {
            background-color: #1e293b;
            color: #e2e8f0;
            border: 1px solid #334155;
            border-radius: 6px;
            padding: 6px 12px;
            font-weight: 600;
        }
        #secondaryBtn:hover { background-color: #273549; }
        #xsBtn {
            background-color: #1e293b;
            color: #e2e8f0;
            border: 1px solid #334155;
            border-radius: 5px;
            padding: 3px 8px;
            font-size: 11px;
            font-weight: 600;
        }
        #xsBtn:hover { background-color: #273549; }
        #primaryXsBtn {
            background-color: #0284c7;
            color: #ffffff;
            border: 1px solid transparent;
            border-radius: 5px;
            padding: 3px 8px;
            font-size: 11px;
            font-weight: 600;
        }
        #primaryXsBtn:hover { background-color: #0369a1; }
        #iconBtn {
            background: transparent;
            border: none;
            color: #fecaca;
            font-size: 16px;
            font-weight: 700;
        }
        QComboBox, QLineEdit, QSpinBox, QDoubleSpinBox {
            background-color: #0f172a;
            color: #e2e8f0;
            border: 1px solid #334155;
            border-radius: 6px;
            padding: 4px 8px;
            font-size: 12px;
        }
        QComboBox:focus, QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus {
            border-color: #38bdf8;
        }
        QComboBox::drop-down {
            border: none;
            width: 18px;
        }
        QComboBox QAbstractItemView {
            background-color: #0f172a;
            color: #e2e8f0;
            border: 1px solid #334155;
            selection-background-color: #1e3a5f;
        }
        QPlainTextEdit {
            background-color: #090e1a;
            color: #e2e8f0;
            border: 1px solid #334155;
            border-radius: 6px;
            padding: 4px;
        }
        BenchCodeEditor {
            background-color: #090e1a;
            border: none;
            border-radius: 0px;
            padding: 0px;
        }
        #reportPreview {
            background-color: #070c17;
            border: 1px solid #1e293b;
            border-radius: 6px;
            padding: 8px 10px;
        }
        QCheckBox {
            color: #cbd5e1;
            spacing: 7px;
            background: transparent;
        }
        QCheckBox::indicator {
            width: 14px;
            height: 14px;
            border-radius: 3px;
            border: 1px solid #475569;
            background-color: #0f172a;
        }
        QCheckBox::indicator:checked {
            background-color: #38bdf8;
            border-color: #38bdf8;
        }
        #overlayBar {
            background-color: rgba(56, 189, 248, 0.08);
            border: none;
            border-bottom: 1px solid rgba(56, 189, 248, 0.25);
        }
        #overlayText {
            color: #bae6fd;
            font-size: 11px;
            background: transparent;
        }
        #noticeBar {
            background-color: rgba(245, 158, 11, 0.12);
            border: none;
            border-bottom: 1px solid rgba(245, 158, 11, 0.35);
            color: #fde68a;
            font-size: 11px;
        }
        #errorBanner {
            background-color: rgba(239, 68, 68, 0.15);
            border: none;
            border-bottom: 1px solid rgba(239, 68, 68, 0.5);
            color: #fecaca;
            font-family: monospace;
            font-size: 12px;
        }
        #errorBanner QLabel {
            color: #fecaca;
            font-family: monospace;
            font-size: 12px;
            background-color: transparent;
        }
        #errorBanner #errorBadge {
            background-color: #ef4444;
            color: #ffffff;
            font-weight: 700;
            padding: 2px 7px;
            border-radius: 4px;
            font-size: 11px;
        }
        #errorList {
            background-color: rgba(15, 23, 42, 0.55);
            color: #fecaca;
            border: 1px solid rgba(239, 68, 68, 0.35);
            border-radius: 4px;
            padding: 2px;
        }
        #errorList::item {
            padding: 3px 6px;
            border-radius: 3px;
        }
        #errorList::item:hover {
            background-color: rgba(239, 68, 68, 0.22);
        }
        #errorList::item:selected {
            background-color: rgba(239, 68, 68, 0.34);
            color: #ffffff;
        }
        QSplitter::handle {
            background-color: transparent;
        }
        #dockTabs::pane {
            border: none;
            border-top: 1px solid #1e293b;
            background-color: #111827;
        }
        #dockTabs QTabBar {
            background-color: #0d1424;
            qproperty-drawBase: 0;
        }
        #dockTabs QTabBar::tab {
            background-color: transparent;
            color: #94a3b8;
            border: none;
            border-bottom: 2px solid transparent;
            padding: 8px 14px;
            font-size: 12px;
            font-weight: 600;
        }
        #dockTabs QTabBar::tab:hover {
            color: #e2e8f0;
        }
        #dockTabs QTabBar::tab:selected {
            color: #38bdf8;
            border-bottom: 2px solid #38bdf8;
        }
        #kpiCard {
            background-color: #0f172a;
            border: 1px solid #1e293b;
            border-radius: 6px;
        }
        #kpiLabel {
            color: #94a3b8;
            font-size: 10px;
            background: transparent;
        }
        #kpiVal {
            color: #f8fafc;
            background: transparent;
        }
        QTableWidget {
            background-color: #090e1a;
            border: 1px solid #1e293b;
            border-radius: 6px;
            color: #e2e8f0;
            selection-background-color: rgba(249, 115, 22, 0.18);
            selection-color: #f8fafc;
            outline: none;
        }
        QTableWidget::item {
            padding: 4px 10px;
            border-bottom: 1px solid rgba(30, 41, 59, 0.7);
        }
        QTableWidget::item:selected {
            background-color: rgba(249, 115, 22, 0.18);
            color: #f8fafc;
        }
        QHeaderView::section {
            background-color: #0f172a;
            color: #94a3b8;
            border: none;
            border-bottom: 1px solid #334155;
            padding: 6px 10px;
            font-size: 11px;
            font-weight: 600;
        }
        QScrollArea, QScrollArea > QWidget > QWidget {
            background-color: transparent;
        }
        QScrollBar:vertical {
            background: #0b1120;
            width: 8px;
            margin: 0px;
        }
        QScrollBar::handle:vertical {
            background: #334155;
            border-radius: 4px;
            min-height: 24px;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }
        QScrollBar:horizontal {
            background: #0b1120;
            height: 8px;
            margin: 0px;
        }
        QScrollBar::handle:horizontal {
            background: #334155;
            border-radius: 4px;
            min-width: 24px;
        }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }
        QTextBrowser {
            background-color: transparent;
            color: #e2e8f0;
        }
        QStatusBar {
            background-color: #0d1424;
            color: #64748b;
            border-top: 1px solid #1e293b;
            font-size: 11px;
        }
    )"));
}

void MainWindow::discoverBenchmarks() {
    benchmarkCombo_->clear();
    QStringList candidates = {
        QDir::currentPath() + QStringLiteral("/benchmarks/iscas85"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/benchmarks/iscas85"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../../benchmarks/iscas85"),
        QStringLiteral(FATAG_BENCH_DIR)
    };

    QString foundDir;
    for (const auto& dirPath : candidates) {
        QDir d(dirPath);
        if (d.exists() && !d.entryList({QStringLiteral("*.bench")}, QDir::Files).isEmpty()) {
            foundDir = d.absolutePath();
            break;
        }
    }
    if (foundDir.isEmpty()) return;

    QDir d(foundDir);
    QStringList files = d.entryList({QStringLiteral("*.bench")}, QDir::Files);
    std::sort(files.begin(), files.end(), [](const QString& a, const QString& b) {
        return naturalBenchKey(a) < naturalBenchKey(b);
    });
    for (const auto& f : files) {
        benchmarkCombo_->addItem(f, d.absoluteFilePath(f));
    }
}

bool MainWindow::selectBenchmarkByName(const QString& name) {
    for (int i = 0; i < benchmarkCombo_->count(); ++i) {
        if (benchmarkCombo_->itemText(i) == name) {
            benchmarkCombo_->setCurrentIndex(i);
            return loadBenchFile(benchmarkCombo_->itemData(i).toString());
        }
    }
    return false;
}

bool MainWindow::loadBenchFile(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        showErrorBanner(QStringLiteral("IO"), 0, 1, QStringLiteral("Cannot open file: %1").arg(path));
        return false;
    }
    QTextStream in(&file);
    editor_->setPlainText(in.readAll());
    currentBenchName_ = QFileInfo(path).fileName();
    netlistFilePill_->setText(currentBenchName_);
    return parseCurrentNetlist(true);
}

void MainWindow::setEditorTextAndParse(const QString& text) {
    editor_->setPlainText(text);
    parseCurrentNetlist(true);
}

void MainWindow::onBenchmarkSelected(int index) {
    if (index < 0) return;
    QString path = benchmarkCombo_->itemData(index).toString();
    if (!path.isEmpty()) loadBenchFile(path);
}

void MainWindow::onOpenBenchFile() {
    QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Open ISCAS .bench Netlist"), QString(),
        QStringLiteral("Bench Netlists (*.bench *.txt);;All Files (*)"));
    if (!path.isEmpty()) loadBenchFile(path);
}

void MainWindow::onOpenVectorFile() {
    QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Open Vector File"), QString(),
        QStringLiteral("Vector Files (*.vec *.vecs *.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("Open Vectors"),
                             QStringLiteral("Cannot open vector file: %1").arg(path));
        return;
    }
    QTextStream in(&file);
    vectorsEdit_->setPlainText(in.readAll());
    statusBar()->showMessage(QStringLiteral("Loaded vectors from %1").arg(QFileInfo(path).fileName()));
}

void MainWindow::showErrorBanner(const QString& code, int line, int exitCode, const QString& message) {
    fatag::ParseError e;
    e.code = code.toStdString();
    e.line = line;
    e.exit_code = exitCode;
    e.message = message.toStdString();
    showErrorList({e});
}

void MainWindow::showErrorList(const std::vector<fatag::ParseError>& errors) {
    if (errors.empty()) {
        clearErrorBanner();
        return;
    }

    // Sort a copy by line number so diagnostics read top-to-bottom in the editor
    std::vector<fatag::ParseError> sorted = errors;
    std::stable_sort(sorted.begin(), sorted.end(), [](const fatag::ParseError& a, const fatag::ParseError& b) {
        return a.line < b.line;
    });

    std::vector<int> lines;
    lines.reserve(sorted.size());
    for (const auto& e : sorted) {
        if (e.line > 0) lines.push_back(e.line);
    }
    editor_->setErrorLines(lines);

    errorList_->clear();
    if (sorted.size() == 1) {
        const auto& e = sorted[0];
        QString code = QString::fromStdString(e.code);
        QString msg = QString::fromStdString(e.message);
        errorBadge_->setText(e.exit_code > 0 ? QStringLiteral("%1 (exit %2)").arg(code).arg(e.exit_code) : code);
        errorText_->setText(e.line > 0 ? QStringLiteral("line %1: %2").arg(e.line).arg(msg) : msg);
        errorList_->setVisible(false);
        statusBar()->showMessage(QStringLiteral("Error %1 (line %2): %3").arg(code).arg(e.line).arg(msg));
    } else {
        errorBadge_->setText(QStringLiteral("%1 ERRORS").arg(sorted.size()));
        errorText_->setText(QStringLiteral("Found %1 errors in %2 — click any error below to jump to its line:")
                                .arg(sorted.size())
                                .arg(currentBenchName_));
        for (const auto& e : sorted) {
            QString rowTxt = (e.line > 0)
                                 ? QStringLiteral("[%1] line %2: %3")
                                       .arg(QString::fromStdString(e.code))
                                       .arg(e.line)
                                       .arg(QString::fromStdString(e.message))
                                 : QStringLiteral("[%1] %2")
                                       .arg(QString::fromStdString(e.code))
                                       .arg(QString::fromStdString(e.message));
            auto* item = new QListWidgetItem(rowTxt, errorList_);
            item->setData(Qt::UserRole, e.line);
        }
        const int visibleRows = std::min<int>(static_cast<int>(sorted.size()), 5);
        errorList_->setFixedHeight(visibleRows * 22 + 8);
        errorList_->setVisible(true);
        statusBar()->showMessage(QStringLiteral("Parse failed with %1 errors (showing all in banner).").arg(sorted.size()));
    }
    errorBanner_->setVisible(true);
}

void MainWindow::clearErrorBanner() {
    errorBanner_->setVisible(false);
    errorList_->setVisible(false);
    errorList_->clear();
    editor_->setErrorLines({});
}

bool MainWindow::parseCurrentNetlist(bool showSuccessStatus) {
    clearErrorBanner();
    std::string text = editor_->toPlainText().toStdString();
    std::istringstream iss(text);
    fatag::ParseResult pr = fatag::parse_bench_stream(iss, currentBenchName_.toStdString());
    if (!pr.ok) {
        if (!pr.errors.empty()) {
            showErrorList(pr.errors);
        } else {
            showErrorBanner(QString::fromStdString(pr.error.code), pr.error.line, pr.error.exit_code,
                            QString::fromStdString(pr.error.message));
        }
        return false;
    }

    fatag::CollapseMode cm = (collapseCombo_->currentData().toString() == QStringLiteral("none"))
                                 ? fatag::CollapseMode::NONE
                                 : fatag::CollapseMode::EQUIV;
    circuit_ = std::move(pr.circuit);
    faultSet_ = fatag::build_fault_set(circuit_, cm);
    scoap_ = fatag::compute_scoap(circuit_);
    hasCircuit_ = true;
    hasRun_ = false;
    overlayActive_ = false;
    activeFaultId_ = -1;
    activeFaultEvalIdx_ = -1;
    activeVectorIdx_ = -1;
    inspectedNetId_ = -1;
    inspectedGateId_ = -1;
    reportText_.clear();
    reportJson_.clear();
    reportPreview_->setPlainText(QStringLiteral("Click \"Run FaTA-G\" to generate text and JSON reports."));
    piValues_.assign(circuit_.pi_nets.size(), fatag::Logic3::X);

    graphStatsPill_->setText(
        QStringLiteral("PIs:%1 POs:%2 Gates:%3 Nets:%4 Lines:%5 Depth:L%6")
            .arg(circuit_.pi_nets.size())
            .arg(circuit_.po_nets.size())
            .arg(circuit_.gates.size())
            .arg(circuit_.nets.size())
            .arg(circuit_.num_lines)
            .arg(circuit_.max_level));

    schematic_->loadCircuit(circuit_, faultSet_);
    rebuildPiBar();
    updateOverlayBar();
    populateOverviewAndCharts();
    populateFaultTable();
    populateVectorChips();
    updateTabCounts();

    if (showSuccessStatus) {
        statusBar()->showMessage(
            QStringLiteral("Parsed %1 — Uncollapsed=%2  Collapsed=%3")
                .arg(QString::fromStdString(circuit_.name))
                .arg(faultSet_.uncollapsed.size())
                .arg(faultSet_.collapsed_ids.size()));
    }
    return true;
}

void MainWindow::onParseClicked() {
    parseCurrentNetlist(true);
}

void MainWindow::setRunningState(bool running, const QString& statusText) {
    running_ = running;
    parseBtn_->setEnabled(!running);
    runBtn_->setEnabled(!running);
    benchmarkCombo_->setEnabled(!running);
    if (!statusText.isEmpty()) statusBar()->showMessage(statusText);
}

void MainWindow::triggerRunSyncForTest() {
    if (!parseCurrentNetlist(false)) return;
    fatag::CliOptions opts;
    opts.netlist_path = currentBenchName_.toStdString();
    opts.mode = fatag::RunMode::ATPG;
    opts.collapse = (collapseCombo_->currentData().toString() == QStringLiteral("none"))
                        ? fatag::CollapseMode::NONE : fatag::CollapseMode::EQUIV;
    opts.fill = (fillCombo_->currentData().toString() == QStringLiteral("zero"))
                    ? fatag::FillMode::ZERO : fatag::FillMode::RANDOM;
    opts.seed = static_cast<uint64_t>(seedSpin_->value());
    opts.backtrack_limit = backtrackSpin_->value();
    opts.time_limit = timeLimitSpin_->value();
    opts.no_drop = noDropCheck_->isChecked();

    lastOpts_ = opts;
    atpgResult_ = fatag::run_atpg(circuit_, faultSet_, opts);
    covSummary_ = fatag::compute_coverage_summary(circuit_, faultSet_, atpgResult_);
    std::string ts = fatag::current_iso_timestamp();
    reportText_ = QString::fromStdString(fatag::render_text_report(circuit_, faultSet_, opts, atpgResult_, covSummary_, ts));
    reportJson_ = QString::fromStdString(fatag::render_json_report(circuit_, faultSet_, opts, atpgResult_, covSummary_, ts));
    hasRun_ = true;
    populateOverviewAndCharts();
    populateFaultTable();
    populateVectorChips();
    updateReportPreview();
    updateTabCounts();
}

void MainWindow::onRunClicked() {
    if (running_) return;
    if (!parseCurrentNetlist(false)) return;

    fatag::CliOptions opts;
    opts.netlist_path = currentBenchName_.toStdString();
    opts.mode = (modeCombo_->currentData().toString() == QStringLiteral("faultsim"))
                    ? fatag::RunMode::FAULTSIM : fatag::RunMode::ATPG;
    opts.collapse = (collapseCombo_->currentData().toString() == QStringLiteral("none"))
                        ? fatag::CollapseMode::NONE : fatag::CollapseMode::EQUIV;
    opts.fill = (fillCombo_->currentData().toString() == QStringLiteral("zero"))
                    ? fatag::FillMode::ZERO : fatag::FillMode::RANDOM;
    opts.seed = static_cast<uint64_t>(seedSpin_->value());
    opts.backtrack_limit = backtrackSpin_->value();
    opts.time_limit = timeLimitSpin_->value();
    opts.no_drop = noDropCheck_->isChecked();

    std::vector<std::vector<fatag::Logic3>> inputVecs;
    QString vecText = vectorsEdit_->toPlainText();
    if (!vecText.trimmed().isEmpty() || opts.mode == fatag::RunMode::FAULTSIM) {
        std::istringstream vis(vecText.toStdString());
        auto vres = fatag::parse_vector_stream(vis, circuit_.pi_nets.size());
        if (!vres.ok) {
            showErrorBanner(QStringLiteral("VEC"), vres.error_line, 1,
                            QString::fromStdString(vres.error_message));
            return;
        }
        inputVecs = std::move(vres.vectors);
    }

    lastOpts_ = opts;
    fatag::Circuit cktCopy = circuit_;
    fatag::FaultSet fsCopy = faultSet_;

    joinWorker();
    setRunningState(true, QStringLiteral("Running %1 on %2...")
                              .arg(opts.mode == fatag::RunMode::FAULTSIM ? QStringLiteral("PPSFP Fault Sim")
                                                                         : QStringLiteral("PODEM ATPG"))
                              .arg(currentBenchName_));

    worker_ = std::thread([this, cktCopy = std::move(cktCopy), fsCopy = std::move(fsCopy),
                           opts, inputVecs = std::move(inputVecs)]() mutable {
        fatag::AtpgResult res = (opts.mode == fatag::RunMode::FAULTSIM)
                                    ? fatag::run_faultsim_mode(cktCopy, fsCopy, opts, inputVecs)
                                    : fatag::run_atpg(cktCopy, fsCopy, opts, inputVecs);
        fatag::CoverageSummary cov = fatag::compute_coverage_summary(cktCopy, fsCopy, res);
        std::string consistencyErr = fatag::verify_consistency(cktCopy, fsCopy, res, cov);
        std::string ts = fatag::current_iso_timestamp();
        std::string txt = fatag::render_text_report(cktCopy, fsCopy, opts, res, cov, ts);
        std::string js = fatag::render_json_report(cktCopy, fsCopy, opts, res, cov, ts);

        QMetaObject::invokeMethod(
            this,
            [this, res = std::move(res), cov = std::move(cov),
             consistencyErr = std::move(consistencyErr),
             txt = std::move(txt), js = std::move(js)]() mutable {
                setRunningState(false);
                if (!consistencyErr.empty()) {
                    showErrorBanner(QStringLiteral("INTERNAL"), 0, 1,
                                    QStringLiteral("Consistency check failed: %1")
                                        .arg(QString::fromStdString(consistencyErr)));
                    return;
                }
                atpgResult_ = std::move(res);
                covSummary_ = std::move(cov);
                reportText_ = QString::fromStdString(txt);
                reportJson_ = QString::fromStdString(js);
                hasRun_ = true;

                populateOverviewAndCharts();
                populateFaultTable();
                populateVectorChips();
                updateReportPreview();
                updateTabCounts();

                statusBar()->showMessage(
                    QStringLiteral("Done: FC=%1  TC=%2  AE=%3  Patterns=%4→%5  D=%6 U=%7 A=%8  CPU=%9s")
                        .arg(QString::fromStdString(fatag::format_percent_half_up(covSummary_.detected, covSummary_.total)))
                        .arg(QString::fromStdString(fatag::format_percent_half_up(
                            covSummary_.detected, covSummary_.total - covSummary_.undetectable)))
                        .arg(QString::fromStdString(fatag::format_percent_half_up(
                            covSummary_.detected + covSummary_.undetectable, covSummary_.total)))
                        .arg(atpgResult_.patterns_before_compaction)
                        .arg(atpgResult_.patterns_after_compaction)
                        .arg(covSummary_.detected)
                        .arg(covSummary_.undetectable)
                        .arg(covSummary_.aborted)
                        .arg(QString::number(atpgResult_.cpu_time_sec, 'f', 2)));
            },
            Qt::QueuedConnection);
    });
}

void MainWindow::onClearOverlayClicked() {
    activeFaultId_ = -1;
    activeFaultEvalIdx_ = -1;
    activeVectorIdx_ = -1;
    overlayActive_ = false;
    piValues_.assign(circuit_.pi_nets.size(), fatag::Logic3::X);
    faultTable_->clearSelection();
    schematic_->clearOverlay();
    updatePiButtonStyles();
    populateVectorChips();
    updateOverlayBar();
    statusBar()->showMessage(QStringLiteral("Overlay cleared."));
}

void MainWindow::onFindConeClicked() {
    int nid = schematic_->findNetByQuery(nodeSearch_->text());
    if (nid < 0) {
        if (inspectedNetId_ >= 0) nid = inspectedNetId_;
        else {
            statusBar()->showMessage(QStringLiteral("Net '%1' not found.").arg(nodeSearch_->text()));
            return;
        }
    }
    schematic_->focusConeOnNet(nid);
    inspectedNetId_ = nid;
    inspectedGateId_ = circuit_.nets[nid].driver_gate;
    updateInspector(inspectedNetId_, inspectedGateId_);
    statusBar()->showMessage(QStringLiteral("Focused fanin/fanout cone on net '%1'.")
                                 .arg(QString::fromStdString(circuit_.nets[nid].name)));
}

void MainWindow::onShowFullClicked() {
    schematic_->showFullCircuit();
    statusBar()->showMessage(QStringLiteral("Showing full circuit."));
}

void MainWindow::onRenderAllGatesClicked() {
    schematic_->setForceRenderAll(true);
    statusBar()->showMessage(QStringLiteral("Rendering all %1 gates.").arg(circuit_.gates.size()));
}

void MainWindow::onLayoutNoticeChanged(bool visible, const QString& message) {
    largeNoticeBar_->setVisible(visible);
    largeNoticeMsg_->setText(message);
}

void MainWindow::updateOverlayBar() {
    const bool show = (activeFaultId_ >= 0 || overlayActive_);
    overlayBar_->setVisible(show);
    clearOverlayBtn_->setVisible(show);
    if (!show) return;

    QStringList parts;
    if (activeFaultId_ >= 0 && static_cast<size_t>(activeFaultId_) < faultSet_.uncollapsed.size()) {
        const auto& f = faultSet_.uncollapsed[activeFaultId_];
        const auto& line = faultSet_.lines[f.line_id];
        QString fidStr = (activeFaultEvalIdx_ >= 0)
                             ? formatId(QLatin1Char('F'), static_cast<size_t>(activeFaultEvalIdx_) + 1,
                                        idWidth(faultSet_.evaluated_ids.size()))
                             : QStringLiteral("Fault");
        QString stStr = (hasRun_ && activeFaultEvalIdx_ >= 0 &&
                         static_cast<size_t>(activeFaultEvalIdx_) < atpgResult_.status.size())
                            ? QStringLiteral(" [%1]").arg(faultStatusLabel(atpgResult_.status[activeFaultEvalIdx_]))
                            : QString();
        parts.append(QStringLiteral("Fault %1: %2 SA%3%4")
                         .arg(fidStr, QString::fromStdString(line.name))
                         .arg(f.stuck_val)
                         .arg(stStr));
    }

    if (activeVectorIdx_ >= 0 && static_cast<size_t>(activeVectorIdx_) < atpgResult_.vectors.size()) {
        QString vid = formatId(QLatin1Char('v'), static_cast<size_t>(activeVectorIdx_) + 1,
                               idWidth(atpgResult_.vectors.size()));
        QString pat = QString::fromStdString(fatag::vector_to_string(atpgResult_.vectors[activeVectorIdx_]));
        if (pat.size() > 36) pat = pat.left(36) + QStringLiteral("…");
        parts.append(QStringLiteral("Vector %1 (%2)").arg(vid, pat));
    } else if (overlayActive_) {
        QString pat;
        for (auto v : piValues_) pat.append(QLatin1Char(fatag::logic3_char(v)));
        if (pat.size() > 36) pat = pat.left(36) + QStringLiteral("…");
        parts.append(QStringLiteral("Live PIs (%1)").arg(pat));
    }

    overlayDesc_->setText(parts.join(QStringLiteral("  |  ")));
}

void MainWindow::rebuildPiBar() {
    piChipLayout_->clearItems();
    piButtons_.clear();

    const size_t limit = std::min<size_t>(circuit_.pi_nets.size(), 120);
    for (size_t i = 0; i < limit; ++i) {
        const auto& net = circuit_.nets[circuit_.pi_nets[i]];
        auto* btn = new QPushButton(piChipContainer_);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setProperty("piNetName", QString::fromStdString(net.name));
        connect(btn, &QPushButton::clicked, this, [this, i]() {
            if (i >= piValues_.size()) return;
            if (piValues_[i] == fatag::Logic3::X) piValues_[i] = fatag::Logic3::ZERO;
            else if (piValues_[i] == fatag::Logic3::ZERO) piValues_[i] = fatag::Logic3::ONE;
            else piValues_[i] = fatag::Logic3::X;
            activeVectorIdx_ = -1;
            overlayActive_ = true;
            updatePiButtonStyles();
            schematic_->setPiValues(piValues_, true);
            updateOverlayBar();
            populateVectorChips();
            if (inspectedNetId_ >= 0) updateInspector(inspectedNetId_, inspectedGateId_);
        });
        piChipLayout_->addWidget(btn);
        piButtons_.push_back(btn);
    }
    updatePiButtonStyles();
}

void MainWindow::updatePiButtonStyles() {
    for (size_t i = 0; i < piButtons_.size() && i < piValues_.size(); ++i) {
        auto* btn = piButtons_[i];
        QString name = btn->property("piNetName").toString();
        fatag::Logic3 v = piValues_[i];
        btn->setText(QStringLiteral("%1  %2").arg(name).arg(QLatin1Char(fatag::logic3_char(v))));
        if (v == fatag::Logic3::ONE) {
            btn->setStyleSheet(QStringLiteral(
                "background:#1e293b;border:1px solid #10b981;color:#34d399;border-radius:6px;"
                "padding:4px 9px;font-family:monospace;font-size:11px;font-weight:700;"));
        } else if (v == fatag::Logic3::ZERO) {
            btn->setStyleSheet(QStringLiteral(
                "background:#1e293b;border:1px solid #38bdf8;color:#38bdf8;border-radius:6px;"
                "padding:4px 9px;font-family:monospace;font-size:11px;font-weight:700;"));
        } else {
            btn->setStyleSheet(QStringLiteral(
                "background:#1e293b;border:1px solid #334155;color:#94a3b8;border-radius:6px;"
                "padding:4px 9px;font-family:monospace;font-size:11px;font-weight:600;"));
        }
    }
}

void MainWindow::onPiAllSet(fatag::Logic3 val) {
    if (!hasCircuit_) return;
    piValues_.assign(circuit_.pi_nets.size(), val);
    activeVectorIdx_ = -1;
    overlayActive_ = (val != fatag::Logic3::X || activeFaultId_ >= 0);
    updatePiButtonStyles();
    schematic_->setPiValues(piValues_, overlayActive_);
    updateOverlayBar();
    populateVectorChips();
    if (inspectedNetId_ >= 0) updateInspector(inspectedNetId_, inspectedGateId_);
}

void MainWindow::updateTabCounts() {
    const size_t fCount = hasRun_ ? faultSet_.evaluated_ids.size() : 0;
    const size_t vCount = hasRun_ ? atpgResult_.vectors.size() : 0;
    dockTabs_->setTabText(2, QStringLiteral("Detection Table  %1").arg(fCount));
    dockTabs_->setTabText(3, QStringLiteral("Test Vectors  %1").arg(vCount));
}

void MainWindow::populateOverviewAndCharts() {
    if (!hasCircuit_) return;

    std::vector<BarDatum> gateBars;
    size_t maxGate = 1;
    for (size_t c : circuit_.gate_type_counts) maxGate = std::max(maxGate, c);
    for (size_t t = 0; t < fatag::kNumGateTypes; ++t) {
        size_t cnt = circuit_.gate_type_counts[t];
        if (cnt > 0) {
            gateBars.push_back(BarDatum{
                QString::fromLatin1(fatag::gate_type_name(static_cast<fatag::GateType>(t))),
                static_cast<double>(cnt),
                static_cast<double>(maxGate),
                QString::number(cnt),
                QColor(0x02, 0x84, 0xc7),
                QColor(0x38, 0xbd, 0xf8)
            });
        }
    }
    charts_->gateTypesChart()->setData(gateBars);

    if (!hasRun_) {
        kpiFc_->setText(QStringLiteral("—"));
        kpiTc_->setText(QStringLiteral("—"));
        kpiAe_->setText(QStringLiteral("—"));
        kpiDua_->setText(QStringLiteral("—"));
        kpiPatterns_->setText(QStringLiteral("—"));
        kpiCpu_->setText(QStringLiteral("—"));
        charts_->driverCovChart()->clear();
        charts_->levelCovChart()->clear();
        return;
    }

    kpiFc_->setText(QString::fromStdString(
        fatag::format_percent_half_up(covSummary_.detected, covSummary_.total)));
    kpiTc_->setText(QString::fromStdString(
        fatag::format_percent_half_up(covSummary_.detected, covSummary_.total - covSummary_.undetectable)));
    kpiAe_->setText(QString::fromStdString(
        fatag::format_percent_half_up(covSummary_.detected + covSummary_.undetectable, covSummary_.total)));
    kpiDua_->setText(QStringLiteral("%1 / %2 / %3")
                         .arg(covSummary_.detected)
                         .arg(covSummary_.undetectable)
                         .arg(covSummary_.aborted));
    kpiPatterns_->setText(QStringLiteral("%1 → %2")
                              .arg(atpgResult_.patterns_before_compaction)
                              .arg(atpgResult_.patterns_after_compaction));
    kpiCpu_->setText(QStringLiteral("%1 s").arg(QString::number(atpgResult_.cpu_time_sec, 'f', 2)));

    std::vector<BarDatum> drvBars;
    for (const auto& c : covSummary_.by_driver_type) {
        double pct = c.total ? (100.0 * static_cast<double>(c.detected) / static_cast<double>(c.total)) : 0.0;
        drvBars.push_back(BarDatum{
            QString::fromStdString(c.label),
            pct,
            100.0,
            QString::fromStdString(fatag::format_percent_half_up(c.detected, c.total)),
            QColor(0x05, 0x96, 0x69),
            QColor(0x10, 0xb9, 0x81)
        });
    }
    charts_->driverCovChart()->setData(drvBars);

    std::vector<BarDatum> lvlBars;
    for (const auto& c : covSummary_.by_level) {
        double pct = c.total ? (100.0 * static_cast<double>(c.detected) / static_cast<double>(c.total)) : 0.0;
        lvlBars.push_back(BarDatum{
            QString::fromStdString(c.label),
            pct,
            100.0,
            QString::fromStdString(fatag::format_percent_half_up(c.detected, c.total)),
            QColor(0x7c, 0x3a, 0xed),
            QColor(0xa7, 0x8b, 0xfa)
        });
    }
    charts_->levelCovChart()->setData(lvlBars);
}

void MainWindow::populateFaultTable() {
    faultTable_->setRowCount(0);
    if (!hasRun_) return;

    const size_t n = faultSet_.evaluated_ids.size();
    const size_t fw = idWidth(n);
    const size_t vw = idWidth(atpgResult_.vectors.size());

    faultTable_->setUpdatesEnabled(false);
    faultTable_->setRowCount(static_cast<int>(n));

    for (size_t i = 0; i < n; ++i) {
        const int ufid = faultSet_.evaluated_ids[i];
        const auto& f = faultSet_.uncollapsed[ufid];
        const auto& line = faultSet_.lines[f.line_id];

        QString fidStr = formatId(QLatin1Char('F'), i + 1, fw);
        QString typeStr = f.stuck_val ? QStringLiteral("SA1") : QStringLiteral("SA0");
        QString stStr = faultStatusLabel(atpgResult_.status[i]);
        QString vecStr = QStringLiteral("—");
        if (atpgResult_.status[i] == fatag::FaultStatus::DETECTED &&
            !atpgResult_.detecting_vectors[i].empty()) {
            QStringList vs;
            for (int vid : atpgResult_.detecting_vectors[i]) {
                vs.append(formatId(QLatin1Char('v'), static_cast<size_t>(vid) + 1, vw));
            }
            vecStr = vs.join(QStringLiteral(", "));
        }

        auto* idItem = new QTableWidgetItem(fidStr);
        idItem->setData(Qt::UserRole, ufid);
        idItem->setData(Qt::UserRole + 1, static_cast<int>(i));

        auto* lineItem = new QTableWidgetItem(QString::fromStdString(line.name));
        auto* typeItem = new QTableWidgetItem(typeStr);
        auto* stItem = new QTableWidgetItem(stStr);
        auto* vecItem = new QTableWidgetItem(vecStr);

        faultTable_->setItem(static_cast<int>(i), 0, idItem);
        faultTable_->setItem(static_cast<int>(i), 1, lineItem);
        faultTable_->setItem(static_cast<int>(i), 2, typeItem);
        faultTable_->setItem(static_cast<int>(i), 3, stItem);
        faultTable_->setItem(static_cast<int>(i), 4, vecItem);
    }

    faultTable_->setColumnWidth(0, 88);
    faultTable_->setColumnWidth(1, 220);
    faultTable_->setColumnWidth(2, 72);
    faultTable_->setColumnWidth(3, 132);
    faultTable_->setUpdatesEnabled(true);
    onFilterFaults();
}

void MainWindow::onFilterFaults() {
    QString q = faultSearch_->text().trimmed().toLower();
    QString stFilter = faultStatusCombo_->currentText();
    QString tyFilter = faultTypeCombo_->currentText();

    for (int r = 0; r < faultTable_->rowCount(); ++r) {
        QString idTxt = faultTable_->item(r, 0)->text().toLower();
        QString lineTxt = faultTable_->item(r, 1)->text().toLower();
        QString tyTxt = faultTable_->item(r, 2)->text();
        QString stTxt = faultTable_->item(r, 3)->text();
        QString vTxt = faultTable_->item(r, 4)->text().toLower();

        bool match = (q.isEmpty() || idTxt.contains(q) || lineTxt.contains(q) || vTxt.contains(q));
        if (match && stFilter != QStringLiteral("All Statuses")) match = (stTxt == stFilter);
        if (match && tyFilter == QStringLiteral("SA0 only")) match = (tyTxt == QStringLiteral("SA0"));
        if (match && tyFilter == QStringLiteral("SA1 only")) match = (tyTxt == QStringLiteral("SA1"));
        faultTable_->setRowHidden(r, !match);
    }
}

void MainWindow::selectFaultByIndex(int evalIdx) {
    if (!hasRun_ || evalIdx < 0 || static_cast<size_t>(evalIdx) >= faultSet_.evaluated_ids.size()) return;
    faultTable_->selectRow(evalIdx);
    onFaultRowClicked(evalIdx, 0);
}

void MainWindow::setTabIndex(int idx) {
    if (idx >= 0 && idx < dockTabs_->count()) dockTabs_->setCurrentIndex(idx);
}

void MainWindow::onFaultRowClicked(int row, int /*col*/) {
    auto* idItem = faultTable_->item(row, 0);
    if (!idItem) return;
    const int ufid = idItem->data(Qt::UserRole).toInt();
    if (ufid < 0 || static_cast<size_t>(ufid) >= faultSet_.uncollapsed.size()) return;
    const int evalIdx = idItem->data(Qt::UserRole + 1).toInt();

    activeFaultId_ = ufid;
    activeFaultEvalIdx_ = evalIdx;
    activeVectorIdx_ = -1;

    if (hasRun_ && evalIdx >= 0 &&
        static_cast<size_t>(evalIdx) < atpgResult_.detecting_vectors.size() &&
        !atpgResult_.detecting_vectors[evalIdx].empty()) {
        int vid = atpgResult_.detecting_vectors[evalIdx][0];
        if (vid >= 0 && static_cast<size_t>(vid) < atpgResult_.vectors.size()) {
            activeVectorIdx_ = vid;
            const auto& pat = atpgResult_.vectors[vid];
            piValues_.resize(circuit_.pi_nets.size(), fatag::Logic3::X);
            for (size_t i = 0; i < pat.size() && i < piValues_.size(); ++i) {
                piValues_[i] = pat[i] ? fatag::Logic3::ONE : fatag::Logic3::ZERO;
            }
            overlayActive_ = true;
            updatePiButtonStyles();
            schematic_->setPiValues(piValues_, true);
        }
    }
    schematic_->setActiveFault(ufid);
    populateVectorChips();
    updateOverlayBar();

    const auto& line = faultSet_.lines[faultSet_.uncollapsed[ufid].line_id];
    inspectedNetId_ = line.net_id;
    inspectedGateId_ = (line.is_branch && !line.is_po_tap) ? line.sink_gate : circuit_.nets[line.net_id].driver_gate;
    updateInspector(inspectedNetId_, inspectedGateId_);

    statusBar()->showMessage(QStringLiteral("Highlighted fault %1: %2 SA%3")
                                 .arg(idItem->text())
                                 .arg(QString::fromStdString(line.name))
                                 .arg(faultSet_.uncollapsed[ufid].stuck_val));
}

void MainWindow::populateVectorChips() {
    vectorChipLayout_->clearItems();
    vectorButtons_.clear();
    if (!hasRun_) return;

    const size_t n = atpgResult_.vectors.size();
    const size_t vw = idWidth(n);

    for (size_t i = 0; i < n; ++i) {
        QString vid = formatId(QLatin1Char('v'), i + 1, vw);
        QString pat = QString::fromStdString(fatag::vector_to_string(atpgResult_.vectors[i]));
        QString patPreview = pat.size() > 44 ? (pat.left(44) + QStringLiteral("…")) : pat;

        auto* btn = new QPushButton(QStringLiteral("%1   %2").arg(vid, patPreview), vectorChipContainer_);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(pat);
        const bool isActive = (static_cast<int>(i) == activeVectorIdx_);
        btn->setStyleSheet(isActive
            ? QStringLiteral("background:rgba(16,185,129,0.16);border:1px solid #10b981;color:#e2e8f0;"
                             "border-radius:6px;padding:5px 10px;font-family:monospace;font-size:11px;font-weight:700;")
            : QStringLiteral("background:#0f172a;border:1px solid #334155;color:#cbd5e1;"
                             "border-radius:6px;padding:5px 10px;font-family:monospace;font-size:11px;"));

        connect(btn, &QPushButton::clicked, this, [this, i, vid]() {
            if (!hasRun_ || i >= atpgResult_.vectors.size()) return;
            const auto& p = atpgResult_.vectors[i];
            piValues_.resize(circuit_.pi_nets.size(), fatag::Logic3::X);
            for (size_t k = 0; k < p.size() && k < piValues_.size(); ++k) {
                piValues_[k] = p[k] ? fatag::Logic3::ONE : fatag::Logic3::ZERO;
            }
            activeVectorIdx_ = static_cast<int>(i);
            activeFaultId_ = -1;
            activeFaultEvalIdx_ = -1;
            overlayActive_ = true;
            faultTable_->clearSelection();
            updatePiButtonStyles();
            schematic_->setActiveFault(-1);
            schematic_->setPiValues(piValues_, true);
            populateVectorChips();
            updateOverlayBar();
            if (inspectedNetId_ >= 0) updateInspector(inspectedNetId_, inspectedGateId_);
            statusBar()->showMessage(QStringLiteral("Simulating vector %1").arg(vid));
        });

        vectorChipLayout_->addWidget(btn);
        vectorButtons_.push_back(btn);
    }
}

void MainWindow::updateInspector(int netId, int gateId) {
    if (!hasCircuit_ || netId < 0 || static_cast<size_t>(netId) >= circuit_.nets.size()) {
        inspectorBrowser_->setHtml(QStringLiteral(
            "<p style='color:#94a3b8;font-size:12px;'>Click any PI, Gate, PO, or wire in the schematic to inspect its parser data.</p>"));
        return;
    }

    const auto& net = circuit_.nets[netId];
    QString role;
    if (net.is_pi) role += QStringLiteral("PI ");
    if (net.is_po) role += QStringLiteral("PO ");
    if (role.isEmpty()) role = QStringLiteral("Internal");

    QString driverStr = QStringLiteral("-1 (Primary Input)");
    if (net.driver_gate >= 0 && static_cast<size_t>(net.driver_gate) < circuit_.gates.size()) {
        const auto& g = circuit_.gates[net.driver_gate];
        QStringList ins;
        for (int nid : g.input_nets) ins.append(QString::fromStdString(circuit_.nets[nid].name));
        driverStr = QStringLiteral("#%1 %2(%3)")
                        .arg(g.id)
                        .arg(QString::fromLatin1(fatag::gate_type_name(g.type)))
                        .arg(ins.join(QStringLiteral(", ")));
    }

    QString sinkStr;
    if (gateId >= 0 && gateId != net.driver_gate &&
        static_cast<size_t>(gateId) < circuit_.gates.size()) {
        const auto& g = circuit_.gates[gateId];
        QStringList ins;
        for (int nid : g.input_nets) ins.append(QString::fromStdString(circuit_.nets[nid].name));
        sinkStr = QStringLiteral("#%1 %2(%3)")
                      .arg(g.id)
                      .arg(QString::fromLatin1(fatag::gate_type_name(g.type)))
                      .arg(ins.join(QStringLiteral(", ")));
    }

    QStringList relatedLines;
    for (const auto& l : faultSet_.lines) {
        if (l.net_id == netId) relatedLines.append(QString::fromStdString(l.name));
    }

    auto rowHtml = [](const QString& k, const QString& v) {
        return QStringLiteral(
            "<tr><td style='color:#94a3b8;padding:2px 6px;border-bottom:1px solid #1e293b;width:138px;'>%1</td>"
            "<td style='color:#e2e8f0;padding:2px 6px;border-bottom:1px solid #1e293b;font-family:monospace;'>%2</td></tr>")
            .arg(htmlEscape(k), htmlEscape(v));
    };

    QString html = QStringLiteral("<table style='width:100%;border-collapse:collapse;font-size:11.5px;'>");
    html += rowHtml(QStringLiteral("Net Name"), QString::fromStdString(net.name));
    html += rowHtml(QStringLiteral("Internal Net ID"), QString::number(net.id));
    html += rowHtml(QStringLiteral("Role"), role.trimmed());
    html += rowHtml(QStringLiteral("Topological Level"), QStringLiteral("L%1").arg(net.level));
    html += rowHtml(QStringLiteral("Driver Gate"), driverStr);
    if (!sinkStr.isEmpty()) {
        html += rowHtml(QStringLiteral("Fault Sink Gate"), sinkStr);
    }
    html += rowHtml(QStringLiteral("Source Line"), QStringLiteral("Line %1").arg(net.source_line));
    html += rowHtml(QStringLiteral("Fanout Count"),
                    QStringLiteral("%1 (%2)").arg(net.fanout_count())
                        .arg(net.has_branches()
                                 ? QStringLiteral("Stem + %1 branches").arg(net.fanout_count())
                                 : QStringLiteral("Stem only")));
    html += rowHtml(QStringLiteral("Fault Lines"), relatedLines.join(QStringLiteral(", ")));
    if (static_cast<size_t>(netId) < scoap_.cc0.size()) {
        html += rowHtml(QStringLiteral("SCOAP (CC0/CC1/CO)"),
                        QStringLiteral("%1 / %2 / %3")
                            .arg(scoap_.cc0[netId]).arg(scoap_.cc1[netId]).arg(scoap_.co[netId]));
    }
    if (schematic_->hasOverlay()) {
        html += rowHtml(QStringLiteral("Live Logic Value"), formatDualSym(schematic_->netValue(netId)));
    }
    html += QStringLiteral("</table>");
    inspectorBrowser_->setHtml(html);
}

void MainWindow::onGateClicked(int gateId) {
    if (!hasCircuit_ || gateId < 0 || static_cast<size_t>(gateId) >= circuit_.gates.size()) return;
    const auto& g = circuit_.gates[gateId];
    inspectedGateId_ = gateId;
    inspectedNetId_ = g.output_net;
    editor_->setHighlightLine(g.source_line);
    updateInspector(inspectedNetId_, inspectedGateId_);
}

void MainWindow::onNetClicked(int netId) {
    if (!hasCircuit_ || netId < 0 || static_cast<size_t>(netId) >= circuit_.nets.size()) return;
    inspectedNetId_ = netId;
    inspectedGateId_ = circuit_.nets[netId].driver_gate;
    editor_->setHighlightLine(circuit_.nets[netId].source_line);
    updateInspector(inspectedNetId_, inspectedGateId_);
}

void MainWindow::onBackgroundClicked() {
    editor_->setHighlightLine(0);
}

void MainWindow::onReportFormatChanged() {
    updateReportPreview();
}

void MainWindow::updateReportPreview() {
    if (!hasRun_) {
        reportPreview_->setPlainText(QStringLiteral("Click \"Run FaTA-G\" to generate text and JSON reports."));
        return;
    }
    reportPreview_->setPlainText(showJsonReport_ ? reportJson_ : reportText_);
}

void MainWindow::onCopyReport() {
    QString text = reportPreview_->toPlainText();
    if (!text.isEmpty()) {
        QGuiApplication::clipboard()->setText(text);
        statusBar()->showMessage(QStringLiteral("Report copied to clipboard."));
    }
}

void MainWindow::onExportTxt() {
    if (!hasRun_) {
        QMessageBox::information(this, QStringLiteral("Download TXT"), QStringLiteral("Run FaTA-G first."));
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Save Text Report"),
        currentBenchName_ + QStringLiteral(".report.txt"),
        QStringLiteral("Text Reports (*.txt);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("Download TXT"), QStringLiteral("Cannot write to %1").arg(path));
        return;
    }
    QTextStream out(&f);
    out << reportText_;
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(path));
}

void MainWindow::onExportJson() {
    if (!hasRun_) {
        QMessageBox::information(this, QStringLiteral("Download JSON"), QStringLiteral("Run FaTA-G first."));
        return;
    }
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Save JSON Report"),
        currentBenchName_ + QStringLiteral(".report.json"),
        QStringLiteral("JSON Reports (*.json);;All Files (*)"));
    if (path.isEmpty()) return;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(this, QStringLiteral("Download JSON"), QStringLiteral("Cannot write to %1").arg(path));
        return;
    }
    QTextStream out(&f);
    out << reportJson_;
    statusBar()->showMessage(QStringLiteral("Saved %1").arg(path));
}

void MainWindow::onExportPng() {
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Schematic PNG"),
        currentBenchName_ + QStringLiteral(".png"),
        QStringLiteral("PNG Images (*.png);;All Files (*)"));
    if (path.isEmpty()) return;
    QString err;
    if (!schematic_->exportPng(path, err)) {
        QMessageBox::warning(this, QStringLiteral("Export PNG"), err);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Exported %1").arg(path));
}

void MainWindow::onExportSvg() {
    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Schematic SVG"),
        currentBenchName_ + QStringLiteral(".svg"),
        QStringLiteral("SVG Vector Graphics (*.svg);;All Files (*)"));
    if (path.isEmpty()) return;
    QString err;
    if (!schematic_->exportSvg(path, err)) {
        QMessageBox::warning(this, QStringLiteral("Export SVG"), err);
        return;
    }
    statusBar()->showMessage(QStringLiteral("Exported %1").arg(path));
}
