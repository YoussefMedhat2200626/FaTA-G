#pragma once

#include <QPlainTextEdit>
#include <QWidget>

#include <unordered_set>
#include <vector>

class LineNumberArea;

class BenchCodeEditor : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit BenchCodeEditor(QWidget* parent = nullptr);

    void lineNumberAreaPaintEvent(QPaintEvent* event);
    int lineNumberAreaWidth() const;

    void setErrorLine(int line);                          // 1-based; 0 clears all
    void setErrorLines(const std::vector<int>& lines);    // 1-based; empty clears all
    void setHighlightLine(int line);                      // 1-based; 0 clears
    void scrollToLine(int line);                          // 1-based

    bool hasErrorLine(int line) const { return errorLines_.count(line) > 0; }
    int highlightLine() const { return highlightLine_; }

protected:
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void updateLineNumberAreaWidth(int newBlockCount);
    void updateLineNumberArea(const QRect& rect, int dy);
    void handleTextChanged();

private:
    void updateExtraSelections();

    LineNumberArea* lineNumberArea_ = nullptr;
    std::unordered_set<int> errorLines_;
    int highlightLine_ = 0;
};

class LineNumberArea : public QWidget {
public:
    explicit LineNumberArea(BenchCodeEditor* editor)
        : QWidget(editor), editor_(editor) {}

    QSize sizeHint() const override {
        return QSize(editor_->lineNumberAreaWidth(), 0);
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        editor_->lineNumberAreaPaintEvent(event);
    }

private:
    BenchCodeEditor* editor_ = nullptr;
};
