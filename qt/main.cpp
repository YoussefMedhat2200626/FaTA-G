#include "main_window.hpp"

#include <QApplication>
#include <QString>
#include <QStyleFactory>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("FaTA-G"));
    app.setOrganizationName(QStringLiteral("FaTA-G"));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QString initialPath;
    if (argc > 1) {
        initialPath = QString::fromLocal8Bit(argv[1]);
    }

    MainWindow win(initialPath);
    win.show();
    return app.exec();
}
