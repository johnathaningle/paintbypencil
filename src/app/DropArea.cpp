#include "app/DropArea.h"

#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>

namespace pencil {

DropArea::DropArea(QWidget *parent)
    : QWidget(parent)
{
    setAcceptDrops(true);
    setMinimumSize(380, 320);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DropArea::setPreview(const QImage &preview, const QString &fileName)
{
    m_preview = preview;
    m_fileName = fileName;
    update();
}

void DropArea::clearPreview()
{
    m_preview = QImage();
    m_fileName.clear();
    update();
}

QString DropArea::firstLocalFile(const QMimeData *mime)
{
    if (!mime || !mime->hasUrls())
        return {};
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile()) {
            const QString path = url.toLocalFile();
            if (!path.isEmpty())
                return path;
        }
    }
    return {};
}

void DropArea::dragEnterEvent(QDragEnterEvent *event)
{
    if (!firstLocalFile(event->mimeData()).isEmpty()) {
        m_dragActive = true;
        event->acceptProposedAction();
        update();
    } else {
        event->ignore();
    }
}

void DropArea::dragMoveEvent(QDragMoveEvent *event)
{
    if (!firstLocalFile(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

void DropArea::dragLeaveEvent(QDragLeaveEvent *event)
{
    Q_UNUSED(event);
    m_dragActive = false;
    update();
}

void DropArea::dropEvent(QDropEvent *event)
{
    m_dragActive = false;
    const QString path = firstLocalFile(event->mimeData());
    if (path.isEmpty()) {
        event->ignore();
        update();
        return;
    }
    event->acceptProposedAction();
    update();
    emit fileDropped(path);
}

void DropArea::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF panel = QRectF(rect()).adjusted(10.0, 10.0, -10.0, -10.0);
    const QColor accent(47, 111, 94);
    const QColor ink(35, 39, 37);

    if (m_preview.isNull()) {
        QPainterPath shape;
        shape.addRoundedRect(panel, 14.0, 14.0);
        painter.fillPath(shape, m_dragActive ? QColor(235, 246, 241) : QColor(250, 250, 248));

        QPen border(m_dragActive ? accent : QColor(165, 169, 165), 2.0, Qt::DashLine);
        border.setDashPattern({6.0, 4.0});
        painter.setPen(border);
        painter.drawPath(shape);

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
        return;
    }

    QPainterPath shape;
    shape.addRoundedRect(panel, 14.0, 14.0);
    painter.fillPath(shape, QColor(244, 244, 241));
    painter.setPen(QPen(m_dragActive ? accent : QColor(208, 210, 206), m_dragActive ? 3.0 : 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(shape);

    constexpr double captionHeight = 30.0;
    const QRectF captionRect(panel.left() + 18.0, panel.bottom() - captionHeight - 6.0, panel.width() - 36.0,
                             captionHeight);
    const QRectF imageArea = panel.adjusted(18.0, 18.0, -18.0, -(captionHeight + 14.0));
    if (imageArea.width() > 8.0 && imageArea.height() > 8.0) {
        const QSize scaledSize = m_preview.size().scaled(imageArea.size().toSize(), Qt::KeepAspectRatio);
        const QImage scaled = m_preview.scaled(scaledSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        const QPointF topLeft(imageArea.center().x() - scaled.width() / 2.0,
                              imageArea.center().y() - scaled.height() / 2.0);
        const QRectF target(topLeft, QSizeF(scaled.size()));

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

    if (m_dragActive) {
        QFont pillFont = font();
        pillFont.setPointSizeF(10.0);
        pillFont.setWeight(QFont::DemiBold);
        painter.setFont(pillFont);
        const QString pillText = tr("Drop to replace image");
        const QFontMetricsF metrics(pillFont);
        const QSizeF pillSize(metrics.horizontalAdvance(pillText) + 28.0, metrics.height() + 16.0);
        const QRectF pill(panel.center().x() - pillSize.width() / 2.0, panel.top() + 20.0, pillSize.width(),
                          pillSize.height());
        QPainterPath pillPath;
        pillPath.addRoundedRect(pill, pill.height() / 2.0, pill.height() / 2.0);
        painter.fillPath(pillPath, accent);
        painter.setPen(Qt::white);
        painter.drawText(pill, Qt::AlignCenter, pillText);
    }
}

} // namespace pencil
