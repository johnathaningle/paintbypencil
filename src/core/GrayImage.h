#pragma once

#include "core/Types.h"

#include <QImage>

namespace pencil {

// Flatten transparency onto white, convert to sRGB, downsample so the longest side is at
// most workingSize, and compute Rec. 709 luma as normalized floats. Never upscales.
GrayImage makeWorkingGray(const QImage &source, int workingSize);

} // namespace pencil
