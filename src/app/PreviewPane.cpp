#include "app/PreviewPane.h"

#include "ui_PreviewPane.h"

#include <QApplication>
#include <QButtonGroup>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFontMetricsF>
#include <QFrame>
#include <QLabel>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <vector>

namespace pencil {
namespace {

QFont previewFont(int pixelSize, QFont::Weight weight = QFont::Normal)
{
    QFont font = QApplication::font();
    font.setFamilies(QStringList{QStringLiteral("Arial"), QStringLiteral("Helvetica"),
                                 QStringLiteral("DejaVu Sans")});
    font.setPixelSize(std::max(1, pixelSize));
    font.setWeight(weight);
    return font;
}

QPainterPath roundedPanel(const QRectF &panel)
{
    QPainterPath path;
    path.addRoundedRect(panel, 14.0, 14.0);
    return path;
}

} // namespace

QString previewModeName(PreviewMode mode)
{
    switch (mode) {
    case PreviewMode::Source:
        return QStringLiteral("source");
    case PreviewMode::Reference:
        return QStringLiteral("reference");
    case PreviewMode::Worksheet:
    default:
        return QStringLiteral("worksheet");
    }
}

PreviewMode previewModeFromName(const QString &name, PreviewMode fallback)
{
    if (name == QLatin1String("source"))
        return PreviewMode::Source;
    if (name == QLatin1String("worksheet"))
        return PreviewMode::Worksheet;
    if (name == QLatin1String("reference"))
        return PreviewMode::Reference;
    return fallback;
}

// ---------------------------------------------------------------------------
// PreviewCanvas

PreviewCanvas::PreviewCanvas(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);
    setMinimumSize(360, 260);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void PreviewCanvas::invalidate()
{
    m_cache = QImage();
    m_cachePixelSize = QSize();
    update();
}

void PreviewCanvas::setSourcePreview(const QImage &preview, const QString &fileName)
{
    m_sourcePreview = preview;
    m_fileName = fileName;
    m_hasSource = true;
    invalidate();
}

void PreviewCanvas::clearSourcePreview()
{
    m_sourcePreview = QImage();
    m_fileName.clear();
    m_hasSource = false;
    m_scene.reset();
    m_refined = false;
    m_error.clear();
    m_focusRect = QRectF();
    m_focusTool = false;
    m_draggingFocus = false;
    unsetCursor();
    m_imageRect = QRectF();
    invalidate();
}

void PreviewCanvas::setSheetScene(std::shared_ptr<const SheetScene> scene, bool refined)
{
    m_scene = std::move(scene);
    m_refined = refined;
    m_error.clear();
    invalidate();
}

void PreviewCanvas::clearSheetScene()
{
    m_scene.reset();
    m_refined = false;
    m_error.clear();
    invalidate();
}

void PreviewCanvas::setErrorMessage(const QString &message)
{
    if (m_error == message)
        return;
    m_error = message;
    invalidate();
}

void PreviewCanvas::setViewMode(PreviewMode mode)
{
    if (m_mode == mode)
        return;
    m_mode = mode;
    m_draggingFocus = false;
    invalidate();
}

void PreviewCanvas::setFocusRect(const QRectF &normalizedRect)
{
    QRectF rect = normalizedRect.normalized();
    rect.setLeft(std::clamp(rect.left(), 0.0, 1.0));
    rect.setTop(std::clamp(rect.top(), 0.0, 1.0));
    rect.setRight(std::clamp(rect.right(), 0.0, 1.0));
    rect.setBottom(std::clamp(rect.bottom(), 0.0, 1.0));
    if (rect.width() < 0.02 || rect.height() < 0.02)
        rect = QRectF();
    m_focusRect = rect;
    update();
}

void PreviewCanvas::setFocusToolActive(bool active)
{
    if (active && !m_hasSource)
        active = false;
    if (m_focusTool == active)
        return;
    m_focusTool = active;
    if (!active) {
        m_draggingFocus = false;
        unsetCursor();
    } else {
        setCursor(Qt::CrossCursor);
    }
    update();
}

QRectF PreviewCanvas::normalizedFocusRect(const QPointF &a, const QPointF &b)
{
    return QRectF(std::min(a.x(), b.x()), std::min(a.y(), b.y()), std::abs(a.x() - b.x()), std::abs(a.y() - b.y()));
}

bool PreviewCanvas::pointToNormalized(const QPointF &widgetPos, QPointF &normalized) const
{
    if (!m_imageRect.isValid() || m_imageRect.width() <= 0.0 || m_imageRect.height() <= 0.0)
        return false;
    const double nx = (widgetPos.x() - m_imageRect.left()) / m_imageRect.width();
    const double ny = (widgetPos.y() - m_imageRect.top()) / m_imageRect.height();
    normalized = QPointF(std::clamp(nx, 0.0, 1.0), std::clamp(ny, 0.0, 1.0));
    return true;
}

QRectF PreviewCanvas::widgetRectForFocus(const QRectF &normalizedRect) const
{
    if (!m_imageRect.isValid() || normalizedRect.isEmpty())
        return {};
    return QRectF(m_imageRect.left() + normalizedRect.left() * m_imageRect.width(),
                  m_imageRect.top() + normalizedRect.top() * m_imageRect.height(),
                  normalizedRect.width() * m_imageRect.width(),
                  normalizedRect.height() * m_imageRect.height());
}

void PreviewCanvas::mousePressEvent(QMouseEvent *event)
{
    if (m_focusTool && event->button() == Qt::LeftButton) {
        QPointF normalized;
        if (pointToNormalized(event->position(), normalized)) {
            m_draggingFocus = true;
            m_dragStart = normalized;
            m_dragCurrent = normalized;
            event->accept();
            update();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void PreviewCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_draggingFocus) {
        QPointF normalized;
        if (pointToNormalized(event->position(), normalized))
            m_dragCurrent = normalized;
        event->accept();
        update();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void PreviewCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_draggingFocus && event->button() == Qt::LeftButton) {
        QPointF normalized;
        if (pointToNormalized(event->position(), normalized))
            m_dragCurrent = normalized;
        m_draggingFocus = false;
        const QRectF rect = normalizedFocusRect(m_dragStart, m_dragCurrent);
        if (rect.width() >= 0.03 && rect.height() >= 0.03) {
            m_focusRect = rect;
            m_focusTool = false;
            unsetCursor();
            update();
            emit focusRectChanged(rect);
        } else {
            update(); // too small: stay in focus tool mode
        }
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

QString PreviewCanvas::firstLocalFile(const QMimeData *mime)
{
    if (!mime || !mime->hasUrls())
        return {};
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile() && !url.toLocalFile().isEmpty())
            return url.toLocalFile();
    }
    return {};
}

void PreviewCanvas::dragEnterEvent(QDragEnterEvent *event)
{
    if (!firstLocalFile(event->mimeData()).isEmpty()) {
        m_dragActive = true;
        invalidate();
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void PreviewCanvas::dragMoveEvent(QDragMoveEvent *event)
{
    if (!firstLocalFile(event->mimeData()).isEmpty())
        event->acceptProposedAction();
    else
        event->ignore();
}

void PreviewCanvas::dragLeaveEvent(QDragLeaveEvent *event)
{
    Q_UNUSED(event);
    if (m_dragActive) {
        m_dragActive = false;
        invalidate();
    }
}

void PreviewCanvas::dropEvent(QDropEvent *event)
{
    m_dragActive = false;
    invalidate();
    const QString path = firstLocalFile(event->mimeData());
    if (path.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    emit fileDropped(path);
}

void PreviewCanvas::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    const qreal dpr = devicePixelRatioF();
    const QSize logical = size();
    const QSize pixelSize(std::max(1, static_cast<int>(std::lround(logical.width() * dpr))),
                          std::max(1, static_cast<int>(std::lround(logical.height() * dpr))));

    if (m_cache.isNull() || m_cachePixelSize != pixelSize || !qFuzzyCompare(m_cacheDpr, dpr)) {
        QImage image(pixelSize, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setRenderHint(QPainter::TextAntialiasing, true);
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            renderView(painter, logical);
        }
        m_cache = std::move(image);
        m_cachePixelSize = pixelSize;
        m_cacheDpr = dpr;
    }

    QPainter painter(this);
    painter.drawImage(0, 0, m_cache);

    // The focus overlay is drawn on top of the cached base view so dragging or changing the
    // rectangle never rerenders the segmented image.
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    paintFocusOverlay(painter);
}

void PreviewCanvas::renderView(QPainter &painter, const QSize &logicalSize) const
{
    m_imageRect = QRectF();
    const QRectF panel = QRectF(0.0, 0.0, logicalSize.width(), logicalSize.height()).adjusted(10.0, 6.0, -10.0, -8.0);
    if (panel.width() < 20.0 || panel.height() < 20.0)
        return;

    if (!m_hasSource && !m_scene) {
        paintEmpty(painter, panel);
        return;
    }

    const QColor accent(47, 111, 94);
    painter.fillPath(roundedPanel(panel), QColor(244, 244, 241));
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(m_dragActive ? accent : QColor(208, 210, 206), m_dragActive ? 3.0 : 1.0));
    painter.drawPath(roundedPanel(panel));

    if (m_mode == PreviewMode::Source)
        paintSource(painter, panel);
    else
        paintSheet(painter, panel);

    if (m_dragActive)
        paintDropOverlay(painter, panel);
}

void PreviewCanvas::paintEmpty(QPainter &painter, const QRectF &panel) const
{
    const QColor accent(47, 111, 94);
    const QColor ink(35, 39, 37);

    painter.fillPath(roundedPanel(panel), m_dragActive ? QColor(235, 246, 241) : QColor(250, 250, 248));
    QPen border(m_dragActive ? accent : QColor(165, 169, 165), 2.0, Qt::DashLine);
    border.setDashPattern({6.0, 4.0});
    painter.setPen(border);
    painter.drawPath(roundedPanel(panel));

    const QPointF center = panel.center();
    QFont titleFont = font();
    titleFont.setPointSizeF(16.0);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(ink);

    const QString title = m_dragActive ? tr("Drop to load this image") : tr("Drop an image here");
    const QRectF titleRect(panel.left() + 24.0, center.y() - 56.0, panel.width() - 48.0, 40.0);
    painter.drawText(titleRect, Qt::AlignHCenter | Qt::AlignVCenter, title);

    QFont bodyFont = font();
    bodyFont.setPointSizeF(10.5);
    painter.setFont(bodyFont);
    painter.setPen(QColor(92, 97, 94));

    const QString line1 = tr("PNG, JPEG, BMP, GIF, TIFF and other formats Qt can read");
    const QString line2 = tr("or use File \u2192 Open image\u2026");
    const QRectF bodyRect(panel.left() + 28.0, center.y() - 8.0, panel.width() - 56.0, 48.0);
    painter.drawText(bodyRect, Qt::AlignHCenter | Qt::AlignTop, line1 + QStringLiteral("\n") + line2);

    QFont smallFont = font();
    smallFont.setPointSizeF(9.0);
    painter.setFont(smallFont);
    painter.setPen(QColor(125, 130, 126));
    const QRectF smallRect(panel.left() + 28.0, center.y() + 52.0, panel.width() - 56.0, 22.0);
    painter.drawText(smallRect, Qt::AlignHCenter | Qt::AlignVCenter,
                     tr("Nothing is uploaded; the original image stays untouched."));
}

void PreviewCanvas::paintSource(QPainter &painter, const QRectF &panel) const
{
    if (m_sourcePreview.isNull()) {
        painter.setPen(QColor(100, 105, 102));
        painter.drawText(panel, Qt::AlignCenter, tr("Source image unavailable"));
        return;
    }

    constexpr double captionHeight = 28.0;
    const QRectF captionRect(panel.left() + 18.0, panel.bottom() - captionHeight - 6.0, panel.width() - 36.0,
                             captionHeight);
    const QRectF imageArea = panel.adjusted(18.0, 16.0, -18.0, -(captionHeight + 12.0));
    if (imageArea.width() > 8.0 && imageArea.height() > 8.0) {
        const QSize scaledSize = m_sourcePreview.size().scaled(imageArea.size().toSize(), Qt::KeepAspectRatio);
        const QImage scaled = m_sourcePreview.scaled(scaledSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QPointF topLeft(imageArea.center().x() - scaled.width() / 2.0,
                              imageArea.center().y() - scaled.height() / 2.0);
        const QRectF target(topLeft, QSizeF(scaled.size()));
        m_imageRect = target;

        painter.fillRect(target, Qt::white);
        painter.drawImage(target, scaled);
        painter.setPen(QColor(190, 192, 188));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(target.adjusted(-0.5, -0.5, 0.5, 0.5));
    }

    QFont captionFont = font();
    captionFont.setPointSizeF(9.5);
    painter.setFont(captionFont);
    painter.setPen(QColor(78, 83, 80));
    const QString elided = QFontMetricsF(captionFont).elidedText(m_fileName, Qt::ElideMiddle, captionRect.width() - 20.0);
    painter.drawText(captionRect, Qt::AlignHCenter | Qt::AlignVCenter, elided);
}

void PreviewCanvas::paintSheet(QPainter &painter, const QRectF &panel) const
{
    if (!m_scene || !m_scene->document) {
        QFont titleFont = font();
        titleFont.setPointSizeF(13.0);
        titleFont.setWeight(QFont::DemiBold);
        QFont bodyFont = font();
        bodyFont.setPointSizeF(10.0);

        const bool hasError = !m_error.isEmpty();
        const QPointF center = panel.center();
        painter.setFont(titleFont);
        painter.setPen(hasError ? QColor(157, 53, 41) : QColor(45, 50, 47));
        const QRectF titleRect(panel.left() + 30.0, center.y() - 44.0, panel.width() - 60.0, 30.0);
        painter.drawText(titleRect, Qt::AlignCenter,
                         hasError ? tr("Preview unavailable") : tr("Preparing live preview\u2026"));

        painter.setFont(bodyFont);
        painter.setPen(QColor(100, 106, 102));
        const QRectF bodyRect(panel.left() + 40.0, center.y() - 6.0, panel.width() - 80.0, 80.0);
        painter.drawText(bodyRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                         hasError ? m_error : tr("Building regions and labels. The preview will appear as soon as the first pass finishes."));
        return;
    }

    const SheetScene &scene = *m_scene;
    const VectorDocument &doc = *scene.document;
    const SheetLayout &layout = scene.layout;
    if (doc.width <= 0 || doc.height <= 0 || doc.regions.empty()) {
        painter.setPen(QColor(100, 105, 102));
        painter.drawText(panel, Qt::AlignCenter, tr("Preview unavailable"));
        return;
    }

    const bool reference = m_mode == PreviewMode::Reference;
    const double innerLeft = panel.left() + 20.0;
    const double innerRight = panel.right() - 20.0;
    const double availableWidth = std::max(1.0, innerRight - innerLeft);
    const double bottomPad = 12.0;
    const double infoHeight = 18.0;

    // Lay out legend items with a simple wrapping flow so the figure gets the remaining space.
    QFont legendFont = previewFont(12);
    const QFontMetricsF legendMetrics(legendFont);
    struct LegendItem {
        int row = 0;
        double x = 0.0;
        double width = 0.0;
        QString text;
        QColor color;
    };
    constexpr double swatch = 11.0;
    constexpr double swatchGap = 6.0;
    constexpr double columnGap = 18.0;
    constexpr double rowHeight = 21.0;
    std::vector<LegendItem> items;
    items.reserve(layout.legend.size());
    double cursorX = 0.0;
    int row = 0;
    for (const LegendEntry &entry : layout.legend) {
        LegendItem item;
        item.text = QStringLiteral("%1  %2").arg(entry.code).arg(entry.label);
        item.width = swatch + swatchGap + legendMetrics.horizontalAdvance(item.text);
        item.color = QColor(entry.gray, entry.gray, entry.gray);
        if (cursorX > 0.0 && cursorX + item.width > availableWidth + 0.01) {
            cursorX = 0.0;
            ++row;
        }
        item.row = row;
        item.x = cursorX;
        cursorX += item.width + columnGap;
        items.push_back(std::move(item));
    }
    const int legendRows = items.empty() ? 0 : row + 1;
    const double legendHeight = legendRows > 0 ? legendRows * rowHeight + 12.0 : 0.0;

    const QRectF figureArea(innerLeft, panel.top() + 12.0, availableWidth,
                            std::max(1.0, panel.height() - 12.0 - bottomPad - legendHeight - infoHeight));
    const double legendTop = figureArea.bottom() + 12.0;

    const double figureWidthMm = reference ? layout.referenceWidthMm : layout.worksheetWidthMm;
    const double figureHeightMm = reference ? layout.referenceHeightMm : layout.worksheetHeightMm;
    if (figureWidthMm > 0.0 && figureHeightMm > 0.0 && figureArea.width() > 12.0 && figureArea.height() > 12.0) {
        const double fit = std::min(figureArea.width() / figureWidthMm, figureArea.height() / figureHeightMm);
        const QSizeF figureSize(figureWidthMm * fit, figureHeightMm * fit);
        const QRectF figureRect(QPointF(figureArea.center().x() - figureSize.width() / 2.0,
                                        figureArea.center().y() - figureSize.height() / 2.0),
                                figureSize);
        m_imageRect = figureRect;

        painter.fillRect(figureRect, Qt::white);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(194, 196, 192), 1.0));
        painter.drawRect(figureRect.adjusted(-0.5, -0.5, 0.5, 0.5));

        painter.save();
        painter.setClipRect(figureRect);
        painter.translate(figureRect.topLeft());
        const double sx = figureRect.width() / static_cast<double>(doc.width);
        const double sy = figureRect.height() / static_cast<double>(doc.height);
        painter.scale(sx, sy);

        if (reference) {
            painter.setPen(Qt::NoPen);
            for (const RegionGeometry &region : doc.regions) {
                QPainterPath regionPath;
                regionPath.setFillRule(Qt::OddEvenFill);
                if (!region.smoothLoops.empty()) {
                    for (const auto &loop : region.smoothLoops) {
                        if (loop.size() < 4)
                            continue;
                        regionPath.moveTo(loop[0].x, loop[0].y);
                        for (std::size_t i = 1; i + 1 < loop.size(); ++i)
                            regionPath.lineTo(loop[i].x, loop[i].y);
                        regionPath.closeSubpath();
                    }
                } else {
                    for (const auto &loop : region.loops) {
                        if (loop.size() < 4)
                            continue;
                        regionPath.moveTo(loop[0].x, loop[0].y);
                        for (std::size_t i = 1; i + 1 < loop.size(); ++i)
                            regionPath.lineTo(loop[i].x, loop[i].y);
                        regionPath.closeSubpath();
                    }
                }
                if (!regionPath.isEmpty()) {
                    const int gray = shadeGray(region.shade, doc.shadeLevels);
                    painter.fillPath(regionPath, QColor(gray, gray, gray));
                }
            }
        }

        const double scaleForLine = reference ? layout.referenceScale : layout.worksheetScale;
        const double lineFactor = reference ? 0.65 : 1.0;
        const double strokeWidthPx = std::max(0.05, layout.lineWidthMm * lineFactor / std::max(1e-6, scaleForLine));
        const QColor strokeColor = reference ? QColor(48, 48, 48) : QColor(38, 38, 38);
        const QPen chainPen(strokeColor, strokeWidthPx, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter.setBrush(Qt::NoBrush);
        for (const BoundaryChain &chain : doc.chains) {
            QPainterPath chainPath;
            if (!chain.smoothPoints.empty()) {
                chainPath.moveTo(chain.smoothPoints[0].x, chain.smoothPoints[0].y);
                for (std::size_t i = 1; i < chain.smoothPoints.size(); ++i)
                    chainPath.lineTo(chain.smoothPoints[i].x, chain.smoothPoints[i].y);
            } else {
                if (chain.points.size() < 2)
                    continue;
                chainPath.moveTo(chain.points[0].x, chain.points[0].y);
                for (std::size_t i = 1; i < chain.points.size(); ++i)
                    chainPath.lineTo(chain.points[i].x, chain.points[i].y);
            }
            painter.strokePath(chainPath, chainPen);
        }

        if (!reference) {
            painter.setPen(QColor(17, 17, 17));
            for (const PlacedLabel &label : layout.labels) {
                const QFont labelFont = previewFont(std::max(1, static_cast<int>(std::lround(label.fontPx))), QFont::DemiBold);
                painter.setFont(labelFont);
                const QFontMetricsF metrics(labelFont);
                const QString text = QString::number(label.code);
                const double baseline = label.y + (metrics.ascent() - metrics.descent()) / 2.0;
                painter.drawText(QPointF(label.x - metrics.horizontalAdvance(text) / 2.0, baseline), text);
            }
        }
        painter.restore();
    } else {
        painter.setPen(QColor(100, 105, 102));
        painter.drawText(figureArea, Qt::AlignCenter, tr("Enlarge the window to see the preview"));
    }

    // Legend strip beneath the figure.
    if (!items.empty()) {
        painter.setFont(legendFont);
        for (const LegendItem &item : items) {
            const double rowTop = legendTop + item.row * rowHeight;
            const double swatchY = rowTop + (rowHeight - swatch) / 2.0;
            const QRectF swatchRect(innerLeft + item.x, swatchY, swatch, swatch);
            painter.fillRect(swatchRect, item.color);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(68, 68, 68), 1.0));
            painter.drawRect(swatchRect.adjusted(0.5, 0.5, -0.5, -0.5));

            painter.setPen(QColor(55, 60, 57));
            const QRectF textRect(innerLeft + item.x + swatch + swatchGap, rowTop, item.width - swatch - swatchGap, rowHeight);
            painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, item.text);
        }
    }

    // Compact region/label summary beneath the legend.
    const int regionCount = static_cast<int>(doc.regions.size());
    const int numberedCount = static_cast<int>(layout.labels.size());
    const QString summary = layout.omittedLabels > 0
                                ? tr("%1 regions \u00b7 %2 numbered \u00b7 %3 too small")
                                      .arg(regionCount)
                                      .arg(numberedCount)
                                      .arg(layout.omittedLabels)
                                : tr("%1 regions \u00b7 %2 numbered").arg(regionCount).arg(numberedCount);
    painter.setFont(previewFont(11));
    painter.setPen(QColor(108, 115, 110));
    const QRectF infoRect(innerLeft, panel.bottom() - bottomPad - infoHeight, availableWidth, infoHeight);
    painter.drawText(infoRect, Qt::AlignLeft | Qt::AlignVCenter, summary);
}

void PreviewCanvas::paintDropOverlay(QPainter &painter, const QRectF &panel) const
{
    const QColor accent(47, 111, 94);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(accent, 3.0));
    painter.drawPath(roundedPanel(panel));

    QFont pillFont = font();
    pillFont.setPointSizeF(10.0);
    pillFont.setWeight(QFont::DemiBold);
    painter.setFont(pillFont);
    const QString pillText = tr("Drop to replace image");
    const QFontMetricsF metrics(pillFont);
    const QSizeF pillSize(metrics.horizontalAdvance(pillText) + 28.0, metrics.height() + 16.0);
    const QRectF pill(panel.center().x() - pillSize.width() / 2.0, panel.top() + 18.0, pillSize.width(),
                      pillSize.height());
    QPainterPath pillPath;
    pillPath.addRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
    painter.fillPath(pillPath, accent);
    painter.setPen(Qt::white);
    painter.drawText(pill, Qt::AlignCenter, pillText);
}

void PreviewCanvas::paintFocusOverlay(QPainter &painter) const
{
    if (!m_hasSource || !m_imageRect.isValid())
        return;

    const QRectF normalized = m_draggingFocus ? normalizedFocusRect(m_dragStart, m_dragCurrent) : m_focusRect;
    if (normalized.isEmpty())
        return;
    const QRectF rect = widgetRectForFocus(normalized);
    if (!rect.isValid() || rect.width() < 2.0 || rect.height() < 2.0)
        return;

    const QColor accent(47, 111, 94);
    painter.save();
    painter.setClipRect(m_imageRect);
    painter.fillRect(rect, QColor(accent.red(), accent.green(), accent.blue(), m_draggingFocus ? 42 : 28));

    QPen pen(accent, m_draggingFocus ? 2.5 : 2.0, m_draggingFocus ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap,
             Qt::RoundJoin);
    if (m_draggingFocus)
        pen.setDashPattern({5.0, 3.0});
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect.adjusted(1.0, 1.0, -1.0, -1.0));

    if (!m_draggingFocus) {
        const QFont font = previewFont(11, QFont::DemiBold);
        painter.setFont(font);
        const QFontMetricsF metrics(font);
        const QString label = tr("Focus");
        const QSizeF pillSize(metrics.horizontalAdvance(label) + 14.0, metrics.height() + 5.0);
        const QRectF inner = rect.adjusted(4.0, 4.0, -4.0, -4.0);
        if (inner.width() >= pillSize.width() && inner.height() >= pillSize.height()) {
            const QRectF pill(inner.topLeft(), pillSize);
            QPainterPath pillPath;
            pillPath.addRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
            painter.fillPath(pillPath, accent);
            painter.setPen(Qt::white);
            painter.drawText(pill, Qt::AlignCenter, label);
        }
    }
    painter.restore();
}

// ---------------------------------------------------------------------------
// PreviewPane

PreviewPane::PreviewPane(QWidget *parent)
    : QWidget(parent)
{
    Ui::PreviewPane ui;
    ui.setupUi(this);
    ui.rootLayout->setStretchFactor(ui.canvas, 1);

    setObjectName(QStringLiteral("previewPane"));
    m_toolbar = ui.previewToolbar;
    m_sourceButton = ui.sourceButton;
    m_worksheetButton = ui.worksheetButton;
    m_referenceButton = ui.referenceButton;
    m_focusButton = ui.focusButton;
    m_clearFocusButton = ui.toolButton;
    m_fidelityCombo = ui.fidelityCombo;
    m_statusLabel = ui.previewStatus;
    m_canvas = ui.canvas;

    m_fidelityCombo->setItemData(0, QStringLiteral("draft"));
    m_fidelityCombo->setItemData(1, QStringLiteral("default"));
    m_fidelityCombo->setCurrentIndex(1);

    // Preserve the shared style-sheet object names used by the preview toolbar buttons.
    m_sourceButton->setObjectName(QStringLiteral("modeButton"));
    m_worksheetButton->setObjectName(QStringLiteral("modeButton"));
    m_referenceButton->setObjectName(QStringLiteral("modeButton"));
    m_focusButton->setObjectName(QStringLiteral("modeButton"));
    for (QPushButton *button : {m_sourceButton, m_worksheetButton, m_referenceButton, m_focusButton,
                                m_clearFocusButton}) {
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::TabFocus);
    }

    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    group->addButton(m_sourceButton, static_cast<int>(PreviewMode::Source));
    group->addButton(m_worksheetButton, static_cast<int>(PreviewMode::Worksheet));
    group->addButton(m_referenceButton, static_cast<int>(PreviewMode::Reference));

    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        const PreviewMode mode = static_cast<PreviewMode>(id);
        if (m_canvas->viewMode() == mode)
            return;
        m_canvas->setViewMode(mode);
        updateStatus();
        emit viewModeChanged(mode);
    });
    connect(m_canvas, &PreviewCanvas::fileDropped, this, &PreviewPane::fileDropped);
    connect(m_fidelityCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
        emit fidelityChanged(fidelity());
    });
    connect(m_focusButton, &QPushButton::toggled, this, [this](bool checked) {
        if (checked && (!m_focusEditingEnabled || !m_hasImage)) {
            const QSignalBlocker blocker(m_focusButton);
            m_focusButton->setChecked(false);
            return;
        }
        m_canvas->setFocusToolActive(checked);
        updateStatus();
    });
    connect(m_clearFocusButton, &QPushButton::clicked, this, [this]() {
        if (m_focusRect.isEmpty())
            return;
        m_focusRect = QRectF();
        m_canvas->setFocusToolActive(false);
        {
            const QSignalBlocker blocker(m_focusButton);
            m_focusButton->setChecked(false);
        }
        applyFocusToCanvas();
        updateFocusUi();
        updateStatus();
        emit focusCleared();
    });
    connect(m_canvas, &PreviewCanvas::focusRectChanged, this, [this](const QRectF &rect) {
        m_focusRect = rect;
        {
            const QSignalBlocker blocker(m_focusButton);
            m_focusButton->setChecked(false);
        }
        applyFocusToCanvas();
        updateFocusUi();
        updateStatus();
        emit focusChanged(rect);
    });

    m_toolbar->setVisible(false);
    updateModeButtons();
    updateFocusUi();
    updateStatus();
}

PreviewFidelity PreviewPane::fidelity() const
{
    if (!m_fidelityCombo)
        return PreviewFidelity::Default;
    return previewFidelityFromName(m_fidelityCombo->currentData().toString());
}

void PreviewPane::setFidelity(PreviewFidelity fidelity)
{
    if (!m_fidelityCombo)
        return;
    const int index = m_fidelityCombo->findData(previewFidelityName(fidelity));
    if (index < 0 || m_fidelityCombo->currentIndex() == index)
        return;
    const QSignalBlocker blocker(m_fidelityCombo);
    m_fidelityCombo->setCurrentIndex(index);
}

void PreviewPane::updateModeButtons()
{
    m_sourceButton->setChecked(m_canvas->viewMode() == PreviewMode::Source);
    m_worksheetButton->setChecked(m_canvas->viewMode() == PreviewMode::Worksheet);
    m_referenceButton->setChecked(m_canvas->viewMode() == PreviewMode::Reference);
    m_sourceButton->setEnabled(m_hasImage);
    m_worksheetButton->setEnabled(m_hasImage);
    m_referenceButton->setEnabled(m_hasImage);
}

void PreviewPane::updateStatus()
{
    if (!m_hasImage) {
        m_statusLabel->clear();
        m_statusLabel->setToolTip(QString());
        m_statusLabel->setStyleSheet(QString());
        return;
    }

    QString text;
    QString tooltip;
    bool error = false;

    if (m_canvas->focusToolActive()) {
        text = tr("Drag over the face or detail to keep");
        tooltip = tr("Press and drag on the image to mark a focus rectangle. Focus regions keep finer color "
                     "detail, less smoothing, and thinner shapes.");
    } else if (m_canvas->viewMode() == PreviewMode::Source) {
        text = m_busy ? tr("Updating preview\u2026") : tr("Source image");
        tooltip = tr("The original source image. Live results are prepared in the background.");
    } else if (!m_error.isEmpty()) {
        text = tr("Preview failed");
        tooltip = m_error;
        error = true;
    } else if (!m_hasScene) {
        text = tr("Preparing preview\u2026");
        tooltip = tr("Building regions and labels for the live preview.");
    } else if (m_busy && !m_refined) {
        text = tr("Draft preview \u00b7 refining\u2026");
        tooltip = tr("Showing a fast, reduced-detail preview. The full-resolution preview follows in a moment.");
    } else if (m_busy) {
        text = tr("Updating preview\u2026");
        tooltip = tr("Refreshing the preview. The last result stays visible until the new one is ready.");
    } else if (m_refined) {
        if (fidelity() == PreviewFidelity::Draft) {
            text = tr("Draft fidelity preview");
            tooltip = tr("Matches the generated worksheet at Draft fidelity (capped at 900 px).");
        } else {
            text = tr("Refined preview");
            tooltip = tr("Matches the generated worksheet at the selected settings.");
        }
    } else {
        text = tr("Draft preview");
        tooltip = tr("Fast preview at reduced detail; a refined pass follows once settings stop changing.");
    }

    m_statusLabel->setText(text);
    m_statusLabel->setToolTip(tooltip);
    m_statusLabel->setStyleSheet(error ? QStringLiteral("color:#9d3529;") : QString());
}

void PreviewPane::setSourceImage(const QImage &preview, const QString &fileName)
{
    m_hasImage = true;
    m_hasScene = false;
    m_busy = false;
    m_refined = false;
    m_error.clear();
    m_focusEditingEnabled = false;
    m_focusRect = QRectF();
    m_canvas->setFocusToolActive(false);
    {
        const QSignalBlocker blocker(m_focusButton);
        m_focusButton->setChecked(false);
    }

    m_toolbar->setVisible(true);
    m_canvas->setSourcePreview(preview, fileName);
    m_canvas->setFocusRect(QRectF());
    m_canvas->clearSheetScene();
    updateModeButtons();
    updateFocusUi();
    updateStatus();
}

void PreviewPane::clearSourceImage()
{
    m_hasImage = false;
    m_hasScene = false;
    m_busy = false;
    m_refined = false;
    m_focusEditingEnabled = false;
    m_focusRect = QRectF();
    m_error.clear();
    m_canvas->setFocusToolActive(false);

    m_toolbar->setVisible(false);
    m_canvas->clearSourcePreview();
    updateModeButtons();
    updateFocusUi();
    updateStatus();
}

void PreviewPane::setSheetScene(std::shared_ptr<const SheetScene> scene, bool refined)
{
    m_hasScene = scene != nullptr;
    m_refined = refined;
    m_error.clear();
    m_canvas->setSheetScene(std::move(scene), refined);
    updateStatus();
}

void PreviewPane::clearSheetScene()
{
    m_hasScene = false;
    m_refined = false;
    m_error.clear();
    m_canvas->clearSheetScene();
    updateStatus();
}

void PreviewPane::setPreviewBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    updateStatus();
}

void PreviewPane::setPreviewError(const QString &message)
{
    m_error = message;
    m_canvas->setErrorMessage(message);
    updateStatus();
}

void PreviewPane::setViewMode(PreviewMode mode)
{
    m_canvas->setViewMode(mode);
    updateModeButtons();
    updateFocusUi();
    updateStatus();
}

void PreviewPane::updateFocusUi()
{
    if (!m_hasImage || !m_focusEditingEnabled) {
        m_canvas->setFocusToolActive(false);
        const QSignalBlocker blocker(m_focusButton);
        m_focusButton->setChecked(false);
    } else {
        const QSignalBlocker blocker(m_focusButton);
        m_focusButton->setChecked(m_canvas->focusToolActive());
    }
    m_focusButton->setEnabled(m_hasImage && m_focusEditingEnabled);
    m_clearFocusButton->setEnabled(m_hasImage && m_focusEditingEnabled && !m_focusRect.isEmpty());
}

void PreviewPane::applyFocusToCanvas()
{
    m_canvas->setFocusRect((m_hasImage && m_focusEditingEnabled) ? m_focusRect : QRectF());
}

void PreviewPane::setFocusRect(const QRectF &normalizedRect)
{
    QRectF rect = normalizedRect.normalized();
    rect.setLeft(std::clamp(rect.left(), 0.0, 1.0));
    rect.setTop(std::clamp(rect.top(), 0.0, 1.0));
    rect.setRight(std::clamp(rect.right(), 0.0, 1.0));
    rect.setBottom(std::clamp(rect.bottom(), 0.0, 1.0));
    if (rect.width() < 0.02 || rect.height() < 0.02)
        rect = QRectF();
    m_focusRect = rect;
    applyFocusToCanvas();
    updateFocusUi();
    updateStatus();
}

void PreviewPane::setFocusEditingEnabled(bool enabled)
{
    m_focusEditingEnabled = enabled && m_hasImage;
    if (!m_focusEditingEnabled) {
        m_canvas->setFocusToolActive(false);
        const QSignalBlocker blocker(m_focusButton);
        m_focusButton->setChecked(false);
    }
    applyFocusToCanvas();
    updateFocusUi();
    updateStatus();
}

} // namespace pencil
