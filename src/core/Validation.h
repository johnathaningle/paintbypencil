#pragma once

#include "core/Types.h"

namespace pencil {

constexpr int kMinWorkingSize = 400;
constexpr int kMaxWorkingSize = 3000;
constexpr int kMinColorClusters = 6;
constexpr int kMaxColorClusters = 32;
constexpr double kMinColorSmoothingPx = 0.0;
constexpr double kMaxColorSmoothingPx = 4.0;
constexpr double kMinBlurSigma = 0.0;
constexpr double kMaxBlurSigma = 4.0;
constexpr double kMinContrastClipPercent = 0.0;
constexpr double kMaxContrastClipPercent = 5.0;
constexpr double kMinGamma = 0.4;
constexpr double kMaxGamma = 2.5;
constexpr int kMinShadeLevels = 3;
constexpr int kMaxShadeLevels = 12;
constexpr double kMinRegionPercent = 0.0;
constexpr double kMaxRegionPercent = 5.0;
constexpr double kMinBoundaryTolerancePx = 0.0;
constexpr double kMaxBoundaryTolerancePx = 3.0;
constexpr double kMinAntialiasPx = 0.0;
constexpr double kMaxAntialiasPx = 2.0;
constexpr double kMinLineWidthMm = 0.1;
constexpr double kMaxLineWidthMm = 1.0;

// Clamp values into their supported ranges and replace non-finite values with defaults.
// Returns true when anything had to be changed.
bool validate(AlgorithmSettings &settings);
bool validate(OutputSettings &settings);

} // namespace pencil
