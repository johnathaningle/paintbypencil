#include "core/GrayImage.h"

#include "core/Validation.h"

#include <QColorSpace>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace pencil {

GrayImage makeWorkingGray(const QImage &source, int workingSize)
{
    GrayImage result;
    if (source.isNull())
        return result;

    const int limit = std::clamp(workingSize, kMinWorkingSize, kMaxWorkingSize);

    QImage coloured = source;
    if (coloured.colorSpace().isValid() && coloured.colorSpace() != QColorSpace::SRgb)
        coloured = coloured.convertedToColorSpace(QColorSpace::SRgb);

    // Drawing into an sRGB RGBX image flattens alpha onto white and gives a predictable
    // 8-bit layout regardless of the decoded pixel format.
    QImage flat(coloured.size(), QImage::Format_RGBX8888);
    flat.setColorSpace(QColorSpace::SRgb);
    flat.fill(Qt::white);
    {
        QPainter painter(&flat);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(0, 0, coloured);
    }

    QImage working = flat;
    const int longest = std::max(flat.width(), flat.height());
    if (longest > limit) {
        const double factor = static_cast<double>(limit) / static_cast<double>(longest);
        const int newWidth = std::max(1, static_cast<int>(std::lround(flat.width() * factor)));
        const int newHeight = std::max(1, static_cast<int>(std::lround(flat.height() * factor)));
        working = flat.scaled(newWidth, newHeight, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        working.setColorSpace(QColorSpace::SRgb);
    }

    result.width = working.width();
    result.height = working.height();
    const int count = result.width * result.height;
    result.pixels.resize(static_cast<std::size_t>(count));

    for (int y = 0; y < result.height; ++y) {
        const uchar *line = working.constScanLine(y);
        float *out = result.pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(result.width);
        for (int x = 0; x < result.width; ++x) {
            const double r = static_cast<double>(line[x * 4 + 0]);
            const double g = static_cast<double>(line[x * 4 + 1]);
            const double b = static_cast<double>(line[x * 4 + 2]);
            out[x] = static_cast<float>((0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0);
        }
    }
    return result;
}

} // namespace pencil
