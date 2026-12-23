#include "core/ColorImage.h"

#include "core/Validation.h"

#include <QColorSpace>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace pencil {

ColorImage makeWorkingColor(const QImage &source, int workingSize)
{
    ColorImage result;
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
    const std::size_t pixelCount = static_cast<std::size_t>(result.width) * static_cast<std::size_t>(result.height);
    result.rgb.resize(pixelCount * 3);

    for (int y = 0; y < result.height; ++y) {
        const uchar *line = working.constScanLine(y);
        uint8_t *out = result.rgb.data()
                       + static_cast<std::size_t>(y) * static_cast<std::size_t>(result.width) * 3;
        for (int x = 0; x < result.width; ++x) {
            out[x * 3 + 0] = line[x * 4 + 0];
            out[x * 3 + 1] = line[x * 4 + 1];
            out[x * 3 + 2] = line[x * 4 + 2];
        }
    }
    return result;
}

} // namespace pencil
