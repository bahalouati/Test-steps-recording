#include "MainWindow.h"
#include "Platform.h"

#include <QApplication>
#include <QMessageBox>

int main(int argc, char *argv[])
{
    // Work in physical pixels everywhere: global hook coordinates, screen grabs
    // and window rectangles then all use the same coordinate system.
    QCoreApplication::setAttribute(Qt::AA_DisableHighDpiScaling);

    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("ValidationTools"));
    QApplication::setApplicationName(QStringLiteral("Step Recorder"));
    QApplication::setApplicationVersion(QStringLiteral(PROJECT_VERSION));

    QString error;
    if (!Platform::init(&error)) {
        QMessageBox::critical(nullptr, QApplication::applicationName(), error);
        return 1;
    }

    MainWindow w;
    w.show();
    return app.exec();
}
