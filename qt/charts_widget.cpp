#include "charts_widget.hpp"

#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QPainter>
#include <QPaintEvent>
#include <QScrollArea>

#include <algorithm>

CoverageBarChart::CoverageBarChart(const QString& title, const QString& emptyMsg, QWidget* parent)
    : QWidget(parent), title_(title), emptyMsg_(emptyMsg) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    setMinimumHeight(108);
}

void CoverageBarChart::setData(const std::vector<BarDatum>& data) {
    data_ = data;
    const int minH = data_.empty() ? 108 : std::max(108, 36 + static_cast<int>(data_.size()) * 21 + 8);
    setMinimumHeight(minH);
    updateGeometry();
    update();
}

void CoverageBarChart::clear() {
    data_.clear();
    setMinimumHeight(108);
    updateGeometry();
    update();
}

QSize CoverageBarChart::sizeHint() const {
    const int rows = std::max<int>(2, static_cast<int>(data_.size()));
    const int h = std::max(108, 36 + rows * 21 + 8);
    return QSize(240, h);
}

QSize CoverageBarChart::minimumSizeHint() const {
    return QSize(180, minimumHeight());
}

void CoverageBarChart::paintEvent(QPaintEvent* /*event*/) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    p.fillRect(rect(), QColor(0x0f, 0x17, 0x2a));

    QFont titleFont = font();
    titleFont.setBold(true);
    titleFont.setPixelSize(11);
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.35);
    p.setFont(titleFont);
    p.setPen(QColor(0x94, 0xa3, 0xb8));
    p.drawText(QRectF(11, 8, width() - 22, 18), Qt::AlignLeft | Qt::AlignVCenter, title_.toUpper());

    if (data_.empty()) {
        QFont emptyFont = font();
        emptyFont.setPixelSize(11);
        p.setFont(emptyFont);
        p.setPen(QColor(0x64, 0x74, 0x8b));
        p.drawText(QRectF(12, 30, width() - 24, height() - 36),
                   Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, emptyMsg_);
        return;
    }

    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(11);
    p.setFont(mono);

    const int labelW = 52;
    const int valW = 56;
    const int trackX = 11 + labelW + 6;
    const int trackW = std::max(36, width() - trackX - valW - 16);
    int y = 32;

    for (const auto& d : data_) {
        p.setPen(QColor(0xcb, 0xd5, 0xe1));
        p.drawText(QRectF(11, y, labelW, 18), Qt::AlignLeft | Qt::AlignVCenter, d.label);

        QRectF track(trackX, y + 4, trackW, 10);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x1e, 0x29, 0x3b));
        p.drawRoundedRect(track, 5, 5);

        const double denom = (d.maxValue > 0.0) ? d.maxValue : 1.0;
        const double frac = std::clamp(d.value / denom, 0.0, 1.0);
        if (frac > 0.0) {
            const double fw = std::max(6.0, trackW * frac);
            QRectF fill(trackX, y + 4, fw, 10);
            QLinearGradient grad(fill.left(), fill.top(), fill.right(), fill.top());
            grad.setColorAt(0.0, d.startColor.isValid() ? d.startColor : QColor(0x02, 0x84, 0xc7));
            grad.setColorAt(1.0, d.endColor.isValid() ? d.endColor : QColor(0x38, 0xbd, 0xf8));
            p.setBrush(grad);
            p.drawRoundedRect(fill, 5, 5);
        }

        p.setPen(QColor(0xe2, 0xe8, 0xf0));
        p.drawText(QRectF(trackX + trackW + 6, y, valW, 18),
                   Qt::AlignRight | Qt::AlignVCenter, d.displayText);
        y += 21;
    }
}

namespace {
QScrollArea* wrapChartCard(CoverageBarChart* chart, QWidget* parent) {
    auto* sa = new QScrollArea(parent);
    sa->setWidgetResizable(true);
    sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sa->setFrameShape(QFrame::NoFrame);
    sa->setStyleSheet(QStringLiteral(
        "QScrollArea { background-color: #0f172a; border: 1px solid #1e293b; border-radius: 6px; }"
        "QScrollArea > QWidget > QWidget { background-color: #0f172a; }"));
    sa->setWidget(chart);
    return sa;
}
} // namespace

ChartsPanel::ChartsPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    gateTypes_ = new CoverageBarChart(
        QStringLiteral("Gate Types (from Parser)"),
        QStringLiteral("Load a netlist to inspect gate counts."),
        this);
    driverCov_ = new CoverageBarChart(
        QStringLiteral("Coverage by Driver Type"),
        QStringLiteral("Click \"Run FaTA-G\" to compute coverage."),
        this);
    levelCov_ = new CoverageBarChart(
        QStringLiteral("Coverage by Level"),
        QStringLiteral("Click \"Run FaTA-G\" to compute coverage."),
        this);

    layout->addWidget(wrapChartCard(gateTypes_, this), 1);
    layout->addWidget(wrapChartCard(driverCov_, this), 1);
    layout->addWidget(wrapChartCard(levelCov_, this), 1);
}
