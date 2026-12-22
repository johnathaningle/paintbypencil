#include "app/MainWindow.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("PaintByPencil"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Paint by Pencil"));
    QApplication::setStyle(QStringLiteral("Fusion"));

    pencil::MainWindow window;
    window.show();
    if (argc > 1)
        window.openImage(QString::fromLocal8Bit(argv[1]));
    return app.exec();
}
