#pragma once

#include "core/Types.h"

namespace pencil {

// Choose one anchor per region, at the centre of a large inscribed circle. The radius is
// reduced for boundary simplification and pixel-grid uncertainty, so text that fits the
// returned radius stays inside the final vectors.
std::vector<LabelAnchor> placeLabels(const Segmentation &segmentation, const VectorDocument &document);

} // namespace pencil
