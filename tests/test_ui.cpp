#include "app/DropArea.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QSignalSpy>
#include <QUrl>

#include <QtTest>

using namespace pencil;

class UiTests : public QObject
{
    Q_OBJECT

private slots:
    void dropAreaAcceptsLocalFileAndEmitsPath();
    void dropAreaRejectsRemoteUrls();
    void dropAreaTracksPreview();
};

void UiTests::dropAreaAcceptsLocalFileAndEmitsPath()
{
    DropArea area;
    area.resize(400, 300);
    QSignalSpy spy(&area, &DropArea::fileDropped);

    const QString path = QStringLiteral("/tmp/example folder/photo image.png");
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});

    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&area, &enter);
    QVERIFY(enter.isAccepted());
    QVERIFY(enter.dropAction() == Qt::CopyAction);

    QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&area, &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), path);
}

void UiTests::dropAreaRejectsRemoteUrls()
{
    DropArea area;
    QSignalSpy spy(&area, &DropArea::fileDropped);

    QMimeData mime;
    mime.setUrls({QUrl(QStringLiteral("https://example.com/photo.png"))});
    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&area, &enter);
    QVERIFY(!enter.isAccepted());

    QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&area, &drop);
    QVERIFY(!drop.isAccepted());
    QCOMPARE(spy.count(), 0);
}

void UiTests::dropAreaTracksPreview()
{
    DropArea area;
    QVERIFY(!area.hasPreview());
    QImage image(24, 16, QImage::Format_RGB32);
    image.fill(Qt::gray);
    area.setPreview(image, QStringLiteral("photo.jpg"));
    QVERIFY(area.hasPreview());
    area.clearPreview();
    QVERIFY(!area.hasPreview());
}

QTEST_MAIN(UiTests)
#include "test_ui.moc"
