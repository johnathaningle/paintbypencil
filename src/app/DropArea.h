#pragma once

#include <QImage>
#include <QWidget>

class QDragEnterEvent;
class QDragLeaveEvent;
class QDropEvent;
class QMimeData;
class QPaintEvent;

namespace pencil {

// Central canvas. With no image it is a drop target; with an image it shows a scaled preview.
class DropArea : public QWidget
{
    Q_OBJECT

public:
    explicit DropArea(QWidget *parent = nullptr);

    void setPreview(const QImage &preview, const QString &fileName);
    void clearPreview();
    [[nodiscard]] bool hasPreview() const { return !m_preview.isNull(); }

signals:
    void fileDropped(const QString &path);

protected:
    void paintEvent(QPaintEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    static QString firstLocalFile(const QMimeData *mime);

    QImage m_preview;
    QString m_fileName;
    bool m_dragActive = false;
};

} // namespace pencil
