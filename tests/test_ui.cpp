#include "app/PreviewPane.h"
#include "core/Pipeline.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLabel>
#include <QMimeData>
#include <QSignalSpy>
#include <QUrl>

#include <QtTest>

#include <cmath>
#include <memory>

using namespace pencil;

namespace {

QImage makeBlocksImage()
{
    QImage image(96, 64, QImage::Format_RGB32);
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            int level = 40;
            if (x >= 30 && x < 60)
                level = 105;
            else if (x >= 60)
                level = 170;
            if (y >= 36)
                level = std::max(0, level - 55);
            image.setPixelColor(x, y, QColor(level, level, level));
        }
    }
    return image;
}

std::shared_ptr<const SheetScene> makeScene()
{
    AlgorithmSettings alg;
    alg.workingSize = 400; // image is smaller, so it is not upscaled
    alg.blurSigma = 0.0;
    alg.autoLevels = false;
    alg.shadeLevels = 4;
    alg.minRegionPercent = 0.5;
    OutputSettings out;
    const PreviewResult preview = generatePreview(makeBlocksImage(), alg, out);
    if (!preview.error.isEmpty() || !preview.document)
        return {};
    auto scene = std::make_shared<SheetScene>();
    scene->document = preview.document;
    scene->layout = preview.layout;
    return scene;
}

int distinctColorCount(const QImage &image)
{
    QSet<QRgb> colors;
    for (int y = 0; y < image.height(); y += 3) {
        for (int x = 0; x < image.width(); x += 3)
            colors.insert(image.pixel(x, y));
    }
    return static_cast<int>(colors.size());
}

} // namespace

class UiTests : public QObject
{
    Q_OBJECT

private slots:
    void canvasAcceptsLocalFileAndPaneForwardsPath();
    void canvasRejectsRemoteUrls();
    void paneTracksSourceModesAndSheetScene();
    void paneRendersAllPreviewModesOffscreen();
};

void UiTests::canvasAcceptsLocalFileAndPaneForwardsPath()
{
    PreviewPane pane;
    pane.resize(700, 500);
    QSignalSpy spy(&pane, &PreviewPane::fileDropped);
    PreviewCanvas *canvas = pane.canvas();
    canvas->resize(600, 440);

    const QString path = QStringLiteral("/tmp/example folder/photo image.png");
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});

    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &enter);
    QVERIFY(enter.isAccepted());
    QVERIFY(enter.dropAction() == Qt::CopyAction);

    QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &drop);
    QVERIFY(drop.isAccepted());
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toString(), path);
}

void UiTests::canvasRejectsRemoteUrls()
{
    PreviewPane pane;
    pane.resize(700, 500);
    QSignalSpy spy(&pane, &PreviewPane::fileDropped);
    PreviewCanvas *canvas = pane.canvas();

    QMimeData mime;
    mime.setUrls({QUrl(QStringLiteral("https://example.com/photo.png"))});
    QDragEnterEvent enter(QPoint(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &enter);
    QVERIFY(!enter.isAccepted());

    QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(canvas, &drop);
    QVERIFY(!drop.isAccepted());
    QCOMPARE(spy.count(), 0);
}

void UiTests::paneTracksSourceModesAndSheetScene()
{
    PreviewPane pane;
    pane.resize(900, 650);
    PreviewCanvas *canvas = pane.canvas();
    auto *status = pane.findChild<QLabel *>(QStringLiteral("previewStatus"));
    QVERIFY(status != nullptr);

    QVERIFY(!canvas->hasSourceImage());
    QVERIFY(!canvas->hasSheetScene());
    QCOMPARE(pane.viewMode(), PreviewMode::Worksheet);

    QImage image(24, 16, QImage::Format_RGB32);
    image.fill(Qt::gray);
    pane.setSourceImage(image, QStringLiteral("photo.jpg"));
    QVERIFY(canvas->hasSourceImage());
    QVERIFY(!canvas->hasSheetScene());
    QCOMPARE(status->text(), QStringLiteral("Preparing preview\u2026"));

    const std::shared_ptr<const SheetScene> scene = makeScene();
    QVERIFY(scene != nullptr);
    pane.setPreviewBusy(true);
    pane.setSheetScene(scene, false);
    QVERIFY(canvas->hasSheetScene());
    QVERIFY(!canvas->isRefined());
    QCOMPARE(status->text(), QStringLiteral("Draft preview \u00b7 refining\u2026"));

    pane.setPreviewBusy(false);
    QCOMPARE(status->text(), QStringLiteral("Draft preview"));
    pane.setSheetScene(scene, true);
    QCOMPARE(status->text(), QStringLiteral("Refined preview"));

    pane.setViewMode(PreviewMode::Reference);
    QCOMPARE(pane.viewMode(), PreviewMode::Reference);
    QCOMPARE(canvas->viewMode(), PreviewMode::Reference);

    pane.setViewMode(PreviewMode::Source);
    QCOMPARE(status->text(), QStringLiteral("Source image"));

    pane.setPreviewError(QStringLiteral("synthetic failure"));
    pane.setPreviewBusy(true);
    pane.setPreviewBusy(false);
    QCOMPARE(status->text(), QStringLiteral("Source image")); // the error is waiting in Worksheet mode

    pane.setViewMode(PreviewMode::Worksheet);
    QCOMPARE(status->text(), QStringLiteral("Preview failed"));
    QCOMPARE(status->toolTip(), QStringLiteral("synthetic failure"));
    pane.clearSheetScene();
    QVERIFY(!canvas->hasSheetScene());
    QCOMPARE(status->text(), QStringLiteral("Preparing preview\u2026"));

    pane.clearSourceImage();
    QVERIFY(!canvas->hasSourceImage());
    QVERIFY(!canvas->hasSheetScene());
    QCOMPARE(status->text(), QString());
}

void UiTests::paneRendersAllPreviewModesOffscreen()
{
    PreviewPane pane;
    pane.resize(900, 650);
    pane.show();
    QCoreApplication::processEvents();

    pane.setSourceImage(makeBlocksImage(), QStringLiteral("blocks.png"));
    const std::shared_ptr<const SheetScene> scene = makeScene();
    QVERIFY(scene != nullptr);
    pane.setSheetScene(scene, true);

    for (PreviewMode mode : {PreviewMode::Worksheet, PreviewMode::Reference, PreviewMode::Source}) {
        pane.setViewMode(mode);
        QCoreApplication::processEvents();
        const QPixmap shot = pane.grab();
        QVERIFY(!shot.isNull());
        const QImage rendered = shot.toImage();
        QVERIFY(rendered.width() > 500);
        QVERIFY(rendered.height() > 300);
        QVERIFY2(distinctColorCount(rendered) > 3, "The preview mode should paint visible content");
    }

    pane.hide();
}

QTEST_MAIN(UiTests)
#include "test_ui.moc"
