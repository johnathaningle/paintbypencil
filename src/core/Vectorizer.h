#pragma once

#include "core/Types.h"

namespace pencil {

// Trace region boundaries as a shared boundary network, simplify each shared chain once,
// validate the result, and assemble region loops. When antialiasPx is positive, a smoothed
// subpixel copy of each shared chain and loop is generated for anti-aliased rendering/export.
// Label anchors are also computed.
VectorDocument vectorizeSegmentation(const Segmentation &segmentation, double tolerancePx,
                                     double antialiasPx = 0.0);

} // namespace pencil
