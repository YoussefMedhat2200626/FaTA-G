#pragma once

#include "atpg.hpp"
#include "circuit.hpp"
#include "cli.hpp"
#include "fault.hpp"
#include "logic.hpp"
#include "parser.hpp"
#include "reporter.hpp"

#include <QMainWindow>
#include <QString>

#include <thread>
#include <vector>

class BenchCodeEditor;
class ChartsPanel;
class FlowLayout;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTableWidget;
class QTextBrowser;
class SchematicView;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(const QString& initialBenchPath = QString(), QWidget* parent = nullptr);
    ~MainWindow() override;

    // Public helpers used by headless screenshot verification and keyboard actions
    void selectFaultByIndex(int evalIdx);
    void setTabIndex(int idx);
    void triggerRunSyncForTest();
    void setEditorTextAndParse(const QString& text);
    bool selectBenchmarkByName(const QString& name);

private slots:
    void onBenchmarkSelected(int index);
    void onOpenBenchFile();
    void onOpenVectorFile();
    void onParseClicked();
    void onRunClicked();
    void onClearOverlayClicked();
    void onFindConeClicked();
    void onShowFullClicked();
    void onRenderAllGatesClicked();
    void onLayoutNoticeChanged(bool visible, const QString& message);
    void onExportTxt();
    void onExportJson();
    void onExportPng();
    void onExportSvg();
    void onCopyReport();
    void onReportFormatChanged();
    void onFilterFaults();
    void onFaultRowClicked(int row, int col);
    void onGateClicked(int gateId);
    void onNetClicked(int netId);
    void onBackgroundClicked();
    void onPiAllSet(fatag::Logic3 val);

private:
    void setupUi();
    void applyDarkTheme();
    void discoverBenchmarks();
    bool loadBenchFile(const QString& path);
    bool parseCurrentNetlist(bool showSuccessStatus = true);
    void rebuildPiBar();
    void updatePiButtonStyles();
    void updateOverlayBar();
    void populateOverviewAndCharts();
    void populateFaultTable();
    void populateVectorChips();
    void updateInspector(int netId, int gateId);
    void updateReportPreview();
    void updateTabCounts();
    void showErrorBanner(const QString& code, int line, int exitCode, const QString& message);
    void showErrorList(const std::vector<fatag::ParseError>& errors);
    void clearErrorBanner();
    void setRunningState(bool running, const QString& statusText = QString());
    void joinWorker();

    static QString formatId(QChar prefix, size_t oneBased, size_t width);
    static size_t idWidth(size_t count);
    static QString formatDualSym(const fatag::Logic9& v);

    // Header controls
    QComboBox* benchmarkCombo_ = nullptr;
    QPushButton* parseBtn_ = nullptr;
    QPushButton* runBtn_ = nullptr;

    // Full-width error banner (supports multiple errors)
    QFrame* errorBanner_ = nullptr;
    QLabel* errorBadge_ = nullptr;
    QLabel* errorText_ = nullptr;
    QListWidget* errorList_ = nullptr;

    // Left sidebar
    QLabel* netlistFilePill_ = nullptr;
    BenchCodeEditor* editor_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QComboBox* collapseCombo_ = nullptr;
    QComboBox* fillCombo_ = nullptr;
    QSpinBox* seedSpin_ = nullptr;
    QSpinBox* backtrackSpin_ = nullptr;
    QDoubleSpinBox* timeLimitSpin_ = nullptr;
    QCheckBox* noDropCheck_ = nullptr;
    QPlainTextEdit* vectorsEdit_ = nullptr;

    // Right top: Schematic panel
    QLabel* graphStatsPill_ = nullptr;
    QLineEdit* nodeSearch_ = nullptr;
    QPushButton* clearOverlayBtn_ = nullptr;
    QFrame* overlayBar_ = nullptr;
    QLabel* overlayDesc_ = nullptr;
    QFrame* largeNoticeBar_ = nullptr;
    QLabel* largeNoticeMsg_ = nullptr;
    SchematicView* schematic_ = nullptr;

    // Right bottom: Analysis Dock
    QTabWidget* dockTabs_ = nullptr;
    QLabel* kpiFc_ = nullptr;
    QLabel* kpiTc_ = nullptr;
    QLabel* kpiAe_ = nullptr;
    QLabel* kpiDua_ = nullptr;
    QLabel* kpiPatterns_ = nullptr;
    QLabel* kpiCpu_ = nullptr;
    ChartsPanel* charts_ = nullptr;

    QTextBrowser* inspectorBrowser_ = nullptr;
    QWidget* piChipContainer_ = nullptr;
    FlowLayout* piChipLayout_ = nullptr;
    std::vector<QPushButton*> piButtons_;

    QLineEdit* faultSearch_ = nullptr;
    QComboBox* faultStatusCombo_ = nullptr;
    QComboBox* faultTypeCombo_ = nullptr;
    QTableWidget* faultTable_ = nullptr;

    QWidget* vectorChipContainer_ = nullptr;
    FlowLayout* vectorChipLayout_ = nullptr;
    std::vector<QPushButton*> vectorButtons_;

    QPushButton* showTxtBtn_ = nullptr;
    QPushButton* showJsonBtn_ = nullptr;
    QPlainTextEdit* reportPreview_ = nullptr;

    // State
    QString currentBenchName_ = QStringLiteral("circuit.bench");
    bool hasCircuit_ = false;
    bool hasRun_ = false;
    bool showJsonReport_ = false;
    bool running_ = false;
    bool overlayActive_ = false;

    fatag::Circuit circuit_;
    fatag::FaultSet faultSet_;
    fatag::ScoapMetrics scoap_;
    fatag::CliOptions lastOpts_;
    fatag::AtpgResult atpgResult_;
    fatag::CoverageSummary covSummary_;
    QString reportText_;
    QString reportJson_;
    std::vector<fatag::Logic3> piValues_;
    int activeFaultId_ = -1;
    int activeFaultEvalIdx_ = -1;
    int activeVectorIdx_ = -1;
    int inspectedNetId_ = -1;
    int inspectedGateId_ = -1;

    std::thread worker_;
};
