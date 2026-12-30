#pragma once

#include <QImage>
#include <QSize>
#include <QString>

namespace pencil {

struct LoadedImage {
    QImage image;                        // decoded image, possibly bounded to maxDimension
    QSize originalSize;                  // dimensions reported by the reader before scaling
    QString error;
    bool downscaled = false;
};

// Load an image while keeping decoding memory bounded. Images whose longest side exceeds
// maxDimension (when positive) are decoded at that size, and the temporary Qt image
// allocation limit is raised only within a safe cap so large compressed photos do not fail
// with "exceeds the current allocation limit".
LoadedImage loadImageBounded(const QString &path, int maxDimension);

} // namespace pencil
