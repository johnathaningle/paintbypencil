#pragma once

#include "core/Types.h"

namespace pencil {

// Blur, stretch contrast, and apply gamma. Result values are in [0, 1].
std::vector<float> prepareTones(const GrayImage &image, const AlgorithmSettings &settings);

// Quantize, label, and absorb regions below the minimum area.
Segmentation segmentTones(int width, int height, const std::vector<float> &tones,
                          int shadeLevels, double minRegionPercent);

// Convenience: prepareTones followed by segmentTones.
Segmentation segmentImage(const GrayImage &image, const AlgorithmSettings &settings,
                          std::vector<float> *preparedTones = nullptr);

} // namespace pencil
