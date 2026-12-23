#pragma once

#include "core/Types.h"

#include <QImage>

namespace pencil {

// Flatten transparency onto white, convert to sRGB, and downsample so the longest side is at
// most workingSize. RGB bytes are sRGB-encoded and row-major. Never upscales.
ColorImage makeWorkingColor(const QImage &source, int workingSize);

} // namespace pencil
