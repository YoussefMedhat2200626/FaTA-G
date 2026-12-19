#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

#include <vector>

struct BarDatum {
    QString label;
    double value = 0.0;
    double maxValue = 100.0;
    QString displayText;
    QColor startColor;
    QColor endColor;
};

class CoverageBarChart : public QWidget {
    Q_OBJECT

public:
    explicit CoverageBarChart(const QString& title, const QString& emptyMsg, QWidget* parent = nullptr);

    void setData(const std::vector<BarDatum>& data);
    void clear();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString title_;
    QString emptyMsg_;
    std::vector<BarDatum> data_;
};

class ChartsPanel : public QWidget {
    Q_OBJECT

public:
    explicit ChartsPanel(QWidget* parent = nullptr);

    CoverageBarChart* gateTypesChart() const { return gateTypes_; }
    CoverageBarChart* driverCovChart() const { return driverCov_; }
    CoverageBarChart* levelCovChart() const { return levelCov_; }

private:
    CoverageBarChart* gateTypes_ = nullptr;
    CoverageBarChart* driverCov_ = nullptr;
    CoverageBarChart* levelCov_ = nullptr;
};
