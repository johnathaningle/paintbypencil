#pragma once

#include "app/PreviewFidelity.h"
#include "core/SheetLayout.h"

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <memory>

class QButtonGroup;
class QComboBox;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDropEvent;
class QFrame;
class QLabel;
class QMimeData;
class QMouseEvent;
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
    void setFocusRect(const QRectF &normalizedRect);
    void setFocusToolActive(bool active);

    [[nodiscard]] PreviewMode viewMode() const { return m_mode; }
    [[nodiscard]] bool hasSourceImage() const { return m_hasSource; }
    [[nodiscard]] bool hasSheetScene() const { return m_scene != nullptr; }
    [[nodiscard]] bool isRefined() const { return m_refined; }
    [[nodiscard]] QRectF focusRect() const { return m_focusRect; }
    [[nodiscard]] bool focusToolActive() const { return m_focusTool; }

signals:
    void fileDropped(const QString &path);
    void focusRectChanged(const QRectF &normalizedRect);

protected:
    void paintEvent(QPaintEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    void invalidate();
    void renderView(QPainter &painter, const QSize &logicalSize) const;
    void paintEmpty(QPainter &painter, const QRectF &panel) const;
    void paintSource(QPainter &painter, const QRectF &panel) const;
    void paintSheet(QPainter &painter, const QRectF &panel) const;
    void paintDropOverlay(QPainter &painter, const QRectF &panel) const;
    void paintFocusOverlay(QPainter &painter) const;
    [[nodiscard]] bool pointToNormalized(const QPointF &widgetPos, QPointF &normalized) const;
    [[nodiscard]] QRectF widgetRectForFocus(const QRectF &normalizedRect) const;
    static QString firstLocalFile(const QMimeData *mime);
    static QRectF normalizedFocusRect(const QPointF &a, const QPointF &b);

    QImage m_sourcePreview;
    QString m_fileName;
    bool m_hasSource = false;

    std::shared_ptr<const SheetScene> m_scene;
    bool m_refined = false;
    QString m_error;

    PreviewMode m_mode = PreviewMode::Worksheet;
    bool m_dragActive = false;

    // Focus rectangle in normalized image coordinates (0..1). Painted as an overlay on top
    // of the cached base view, so changing/dragging it does not rerender the image.
    QRectF m_focusRect;
    bool m_focusTool = false;
    bool m_draggingFocus = false;
    QPointF m_dragStart;
    QPointF m_dragCurrent;
    mutable QRectF m_imageRect;          // widget-space image/figure rectangle from the last render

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
    void setFocusRect(const QRectF &normalizedRect);
    void setFocusEditingEnabled(bool enabled);
    void setFidelity(PreviewFidelity fidelity);

    [[nodiscard]] PreviewMode viewMode() const { return m_canvas->viewMode(); }
    [[nodiscard]] PreviewFidelity fidelity() const;
    [[nodiscard]] PreviewCanvas *canvas() const { return m_canvas; }
    [[nodiscard]] QRectF focusRect() const { return m_focusRect; }
    [[nodiscard]] bool isFocusEditingEnabled() const { return m_focusEditingEnabled; }

signals:
    void fileDropped(const QString &path);
    void viewModeChanged(PreviewMode mode);
    void focusChanged(const QRectF &normalizedRect);
    void focusCleared();
    void fidelityChanged(PreviewFidelity fidelity);

private:
    void updateStatus();
    void updateModeButtons();
    void updateFocusUi();
    void applyFocusToCanvas();

    PreviewCanvas *m_canvas = nullptr;
    QFrame *m_toolbar = nullptr;
    QPushButton *m_sourceButton = nullptr;
    QPushButton *m_worksheetButton = nullptr;
    QPushButton *m_referenceButton = nullptr;
    QPushButton *m_focusButton = nullptr;
    QPushButton *m_clearFocusButton = nullptr;
    QComboBox *m_fidelityCombo = nullptr;
    QLabel *m_statusLabel = nullptr;

    bool m_hasImage = false;
    bool m_hasScene = false;
    bool m_busy = false;
    bool m_refined = false;
    bool m_focusEditingEnabled = false;
    QRectF m_focusRect;
    QString m_error;
};

} // namespace pencil
