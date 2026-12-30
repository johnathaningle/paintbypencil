#pragma once

#include "core/Types.h"

namespace pencil {

// Color-shape segmentation: edge-preserving Lab smoothing, deterministic color clustering,
// 4-connected color regions, and area-based cleanup using Lab color distance. Region meanTone
// is stored as raw normalized CIELAB lightness until tone assignment gives shades and merges
// adjacent same-shade regions (or until applyColorTones() tones an existing document).
Segmentation segmentColorImage(const ColorImage &image, const AlgorithmSettings &settings);

// Assign final pencil shades using the same local tone adaptation, area-weighted auto-levels,
// contrast clipping, gamma, and shadeLevels as applyColorTones(), then merge adjacent regions
// that received the same shade into one maximal connected region.
Segmentation mergeColorRegionsByShade(const Segmentation &segmentation, const AlgorithmSettings &settings);

// Assign pencil shade codes to color-derived region geometry. Uses region-area-weighted
// auto-levels, contrast clipping, gamma, and shadeLevels. Does not modify geometry.
void applyColorTones(VectorDocument &document, const AlgorithmSettings &settings);

} // namespace pencil
