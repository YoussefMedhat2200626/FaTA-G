#include "code_editor.hpp"

#include <QFontDatabase>
#include <QPainter>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFormat>

#include <algorithm>

BenchCodeEditor::BenchCodeEditor(QWidget* parent)
    : QPlainTextEdit(parent), lineNumberArea_(new LineNumberArea(this)) {
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(12);
    setFont(mono);
    setFrameShape(QFrame::NoFrame);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 4);
    viewport()->setAutoFillBackground(true);

    connect(this, &QPlainTextEdit::blockCountChanged,
            this, &BenchCodeEditor::updateLineNumberAreaWidth);
    connect(this, &QPlainTextEdit::updateRequest,
            this, &BenchCodeEditor::updateLineNumberArea);
    connect(this, &QPlainTextEdit::textChanged,
            this, &BenchCodeEditor::handleTextChanged);

    updateLineNumberAreaWidth(0);
    updateExtraSelections();
}

int BenchCodeEditor::lineNumberAreaWidth() const {
    int digits = 2;
    int maxLines = std::max(1, blockCount());
    while (maxLines >= 10) {
        maxLines /= 10;
        ++digits;
    }
    digits = std::max(digits, 3);
    return 16 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits;
}

void BenchCodeEditor::updateLineNumberAreaWidth(int /*newBlockCount*/) {
    setViewportMargins(lineNumberAreaWidth(), 0, 0, 0);
}

void BenchCodeEditor::updateLineNumberArea(const QRect& rect, int dy) {
    if (dy != 0) {
        lineNumberArea_->scroll(0, dy);
    } else {
        lineNumberArea_->update(0, rect.y(), lineNumberArea_->width(), rect.height());
    }

    if (rect.contains(viewport()->rect())) {
        updateLineNumberAreaWidth(0);
    }
}

void BenchCodeEditor::handleTextChanged() {
    if (!errorLines_.empty()) {
        errorLines_.clear();
        updateExtraSelections();
        lineNumberArea_->update();
    }
}

void BenchCodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    QRect cr = contentsRect();
    lineNumberArea_->setGeometry(QRect(cr.left(), cr.top(), lineNumberAreaWidth(), cr.height()));
}

void BenchCodeEditor::setErrorLine(int line) {
    if (line > 0) {
        setErrorLines({line});
    } else {
        setErrorLines({});
    }
}

void BenchCodeEditor::setErrorLines(const std::vector<int>& lines) {
    errorLines_.clear();
    int firstLine = 0;
    for (int ln : lines) {
        if (ln > 0) {
            errorLines_.insert(ln);
            if (firstLine == 0 || ln < firstLine) {
                firstLine = ln;
            }
        }
    }
    updateExtraSelections();
    lineNumberArea_->update();
    if (firstLine > 0) {
        scrollToLine(firstLine);
    }
}

void BenchCodeEditor::setHighlightLine(int line) {
    highlightLine_ = std::max(0, line);
    updateExtraSelections();
    lineNumberArea_->update();
    if (highlightLine_ > 0) {
        scrollToLine(highlightLine_);
    }
}

void BenchCodeEditor::scrollToLine(int line) {
    if (line < 1 || line > blockCount()) return;
    QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid()) return;
    QTextCursor cursor(block);
    setTextCursor(cursor);
    centerCursor();
}

void BenchCodeEditor::updateExtraSelections() {
    QList<QTextEdit::ExtraSelection> selections;

    auto addLineTint = [&](int lineNo, const QColor& bg) {
        if (lineNo < 1 || lineNo > blockCount()) return;
        QTextBlock block = document()->findBlockByNumber(lineNo - 1);
        if (!block.isValid()) return;
        QTextEdit::ExtraSelection sel;
        sel.format.setBackground(bg);
        sel.format.setProperty(QTextFormat::FullWidthSelection, true);
        sel.cursor = QTextCursor(block);
        sel.cursor.clearSelection();
        selections.append(sel);
    };

    if (highlightLine_ > 0 && !errorLines_.count(highlightLine_)) {
        addLineTint(highlightLine_, QColor(56, 189, 248, 30));
    }
    for (int errLine : errorLines_) {
        addLineTint(errLine, QColor(239, 68, 68, 48));
    }

    setExtraSelections(selections);
}

void BenchCodeEditor::lineNumberAreaPaintEvent(QPaintEvent* event) {
    QPainter painter(lineNumberArea_);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(event->rect(), QColor(0x0c, 0x13, 0x22));

    painter.setPen(QColor(0x1e, 0x29, 0x3b));
    painter.drawLine(lineNumberArea_->width() - 1, event->rect().top(),
                     lineNumberArea_->width() - 1, event->rect().bottom());

    painter.setFont(font());
    QTextBlock block = firstVisibleBlock();
    int blockNumber = block.blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());
    const int fh = fontMetrics().height();

    while (block.isValid() && top <= event->rect().bottom()) {
        if (block.isVisible() && bottom >= event->rect().top()) {
            const int lineNo = blockNumber + 1;
            const QString number = QString::number(lineNo);
            QRect badgeRect(4, top + 1, lineNumberArea_->width() - 10, fh - 2);

            if (errorLines_.count(lineNo) > 0) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0xef, 0x44, 0x44));
                painter.drawRoundedRect(badgeRect, 3, 3);
                painter.setPen(Qt::white);
            } else if (lineNo == highlightLine_) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0x38, 0xbd, 0xf8));
                painter.drawRoundedRect(badgeRect, 3, 3);
                painter.setPen(QColor(0x0b, 0x11, 0x20));
            } else {
                painter.setPen(QColor(0x47, 0x55, 0x69));
            }

            painter.drawText(0, top, lineNumberArea_->width() - 9, fh,
                             Qt::AlignRight | Qt::AlignVCenter, number);
        }

        block = block.next();
        top = bottom;
        bottom = top + qRound(blockBoundingRect(block).height());
        ++blockNumber;
    }
}
