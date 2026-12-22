#pragma once

#include "core/Types.h"

namespace pencil {

// Trace region boundaries as a shared boundary network, simplify each shared chain once,
// validate the result, and assemble region loops. Label anchors are also computed.
VectorDocument vectorizeSegmentation(const Segmentation &segmentation, double tolerancePx);

} // namespace pencil
