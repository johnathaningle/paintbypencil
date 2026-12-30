#include "core/ImageLoader.h"

#include <QFileInfo>
#include <QImageReader>

#include <algorithm>
#include <cmath>
#include <limits>

namespace pencil {
namespace {

constexpr int kSafeAllocationLimitMb = 1024;

qint64 requestedAllocationBytes(const QSize &size)
{
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0)
        return 0;
    const qint64 width = size.width();
    const qint64 height = size.height();
    const qint64 maxValue = std::numeric_limits<qint64>::max();
    if (width > maxValue / height)
        return maxValue;
    const qint64 pixels = width * height;
    if (pixels > maxValue / 4)
        return maxValue;
    return pixels * 4; // RGBA/RGBX decoded image buffer
}

QImage scaleDown(const QImage &image, int maxDimension)
{
    if (maxDimension <= 0 || image.isNull())
        return image;
    const int longest = std::max(image.width(), image.height());
    if (longest <= maxDimension)
        return image;
    const double factor = static_cast<double>(maxDimension) / static_cast<double>(longest);
    const int width = std::max(1, static_cast<int>(std::lround(image.width() * factor)));
    const int height = std::max(1, static_cast<int>(std::lround(image.height() * factor)));
    return image.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

} // namespace

LoadedImage loadImageBounded(const QString &path, int maxDimension)
{
    LoadedImage result;
    const QFileInfo info(path);
    QImageReader reader(info.absoluteFilePath());
    reader.setAutoTransform(true);

    const QSize declared = reader.size();
    if (declared.isValid() && declared.width() > 0 && declared.height() > 0)
        result.originalSize = declared;

    if (declared.isValid() && maxDimension > 0) {
        const int longest = std::max(declared.width(), declared.height());
        if (longest > maxDimension) {
            const double factor = static_cast<double>(maxDimension) / static_cast<double>(longest);
            const int width = std::max(1, static_cast<int>(std::lround(declared.width() * factor)));
            const int height = std::max(1, static_cast<int>(std::lround(declared.height() * factor)));
            reader.setScaledSize(QSize(width, height));
            result.downscaled = true;
        }
    }

    // Qt rejects images whose decoded buffer exceeds its global allocation limit. Use the
    // scaled reader when possible, and allow the full decode only when it fits inside a
    // bounded safety cap. The global limit is restored immediately after the read.
    const int previousLimit = QImageReader::allocationLimit();
    bool changedLimit = false;
    if (previousLimit > 0 && declared.isValid()) {
        const qint64 bytes = requestedAllocationBytes(declared);
        const qint64 currentBytes = static_cast<qint64>(previousLimit) * 1024 * 1024;
        const qint64 capBytes = static_cast<qint64>(kSafeAllocationLimitMb) * 1024 * 1024;
        if (bytes > currentBytes && bytes <= capBytes) {
            const int requiredMb = static_cast<int>((bytes + 1024 * 1024 - 1) / (1024 * 1024)) + 1;
            if (requiredMb > previousLimit) {
                QImageReader::setAllocationLimit(std::min(requiredMb, kSafeAllocationLimitMb));
                changedLimit = true;
            }
        }
    }

    QImage image = reader.read();
    if (changedLimit)
        QImageReader::setAllocationLimit(previousLimit);

    if (image.isNull()) {
        result.error = reader.errorString().isEmpty() ? QStringLiteral("Unsupported or unreadable image file.")
                                                      : reader.errorString();
        return result;
    }

    if (!result.originalSize.isValid())
        result.originalSize = image.size();

    // Some handlers ignore setScaledSize; enforce the bound after decoding as well.
    if (maxDimension > 0 && std::max(image.width(), image.height()) > maxDimension) {
        image = scaleDown(image, maxDimension);
        result.downscaled = true;
    }

    result.image = std::move(image);
    return result;
}

} // namespace pencil
