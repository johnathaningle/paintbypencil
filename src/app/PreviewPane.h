#pragma once

#include "core/SheetLayout.h"

#include <QImage>
#include <QString>
#include <QWidget>

#include <memory>

class QButtonGroup;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDropEvent;
class QFrame;
class QLabel;
class QMimeData;
class QPushButton;

namespace pencil {

enum class PreviewMode {
    Source,
    Worksheet,
    Reference,
};

QString previewModeName(PreviewMode mode);
PreviewMode previewModeFromName(const QString &name, PreviewMode fallback = PreviewMode::Worksheet);

// Canvas that paints the source, worksheet, or tone reference at screen resolution and caches
// the rendered panel per widget size. It also acts as a drop target.
class PreviewCanvas : public QWidget
{
    Q_OBJECT

public:
    explicit PreviewCanvas(QWidget *parent = nullptr);

    void setSourcePreview(const QImage &preview, const QString &fileName);
    void clearSourcePreview();
    void setSheetScene(std::shared_ptr<const SheetScene> scene, bool refined);
    void clearSheetScene();
    void setErrorMessage(const QString &message);
    void setViewMode(PreviewMode mode);

    [[nodiscard]] PreviewMode viewMode() const { return m_mode; }
    [[nodiscard]] bool hasSourceImage() const { return m_hasSource; }
    [[nodiscard]] bool hasSheetScene() const { return m_scene != nullptr; }
    [[nodiscard]] bool isRefined() const { return m_refined; }

signals:
    void fileDropped(const QString &path);

protected:
    void paintEvent(QPaintEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    void invalidate();
    void renderView(QPainter &painter, const QSize &logicalSize) const;
    void paintEmpty(QPainter &painter, const QRectF &panel) const;
    void paintSource(QPainter &painter, const QRectF &panel) const;
    void paintSheet(QPainter &painter, const QRectF &panel) const;
    void paintDropOverlay(QPainter &painter, const QRectF &panel) const;
    static QString firstLocalFile(const QMimeData *mime);

    QImage m_sourcePreview;
    QString m_fileName;
    bool m_hasSource = false;

    std::shared_ptr<const SheetScene> m_scene;
    bool m_refined = false;
    QString m_error;

    PreviewMode m_mode = PreviewMode::Worksheet;
    bool m_dragActive = false;

    QImage m_cache;
    QSize m_cachePixelSize;
    qreal m_cacheDpr = 1.0;
};

// Preview area with Source / Worksheet / Reference mode switch and a subtle status line.
class PreviewPane : public QWidget
{
    Q_OBJECT

public:
    explicit PreviewPane(QWidget *parent = nullptr);

    void setSourceImage(const QImage &preview, const QString &fileName);
    void clearSourceImage();
    void setSheetScene(std::shared_ptr<const SheetScene> scene, bool refined);
    void clearSheetScene();
    void setPreviewBusy(bool busy);
    void setPreviewError(const QString &message);
    void setViewMode(PreviewMode mode);

    [[nodiscard]] PreviewMode viewMode() const { return m_canvas->viewMode(); }
    [[nodiscard]] PreviewCanvas *canvas() const { return m_canvas; }

signals:
    void fileDropped(const QString &path);
    void viewModeChanged(PreviewMode mode);

private:
    void updateStatus();
    void updateModeButtons();

    PreviewCanvas *m_canvas = nullptr;
    QFrame *m_toolbar = nullptr;
    QPushButton *m_sourceButton = nullptr;
    QPushButton *m_worksheetButton = nullptr;
    QPushButton *m_referenceButton = nullptr;
    QLabel *m_statusLabel = nullptr;

    bool m_hasImage = false;
    bool m_hasScene = false;
    bool m_busy = false;
    bool m_refined = false;
    QString m_error;
};

} // namespace pencil
