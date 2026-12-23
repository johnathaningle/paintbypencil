#include "core/Validation.h"

#include <algorithm>
#include <cmath>

namespace pencil {
namespace {

template <typename T>
bool clampTo(T &value, T low, T high, T fallback)
{
    if (!std::isfinite(value))
        value = fallback;
    const T clamped = std::clamp(value, low, high);
    if (clamped != value) {
        value = clamped;
        return true;
    }
    return false;
}

} // namespace

bool validate(AlgorithmSettings &s)
{
    const AlgorithmSettings defaults;
    bool changed = false;
    if (s.segmentationMode != QLatin1String("color") && s.segmentationMode != QLatin1String("tone")) {
        s.segmentationMode = defaults.segmentationMode;
        changed = true;
    }
    changed |= clampTo(s.workingSize, kMinWorkingSize, kMaxWorkingSize, defaults.workingSize);
    changed |= clampTo(s.colorClusters, kMinColorClusters, kMaxColorClusters, defaults.colorClusters);
    changed |= clampTo(s.colorSmoothingPx, kMinColorSmoothingPx, kMaxColorSmoothingPx,
                       defaults.colorSmoothingPx);
    changed |= clampTo(s.blurSigma, kMinBlurSigma, kMaxBlurSigma, defaults.blurSigma);
    changed |= clampTo(s.contrastClipPercent, kMinContrastClipPercent, kMaxContrastClipPercent,
                       defaults.contrastClipPercent);
    changed |= clampTo(s.gamma, kMinGamma, kMaxGamma, defaults.gamma);
    changed |= clampTo(s.shadeLevels, kMinShadeLevels, kMaxShadeLevels, defaults.shadeLevels);
    changed |= clampTo(s.minRegionPercent, kMinRegionPercent, kMaxRegionPercent,
                       defaults.minRegionPercent);
    changed |= clampTo(s.boundaryTolerancePx, kMinBoundaryTolerancePx, kMaxBoundaryTolerancePx,
                       defaults.boundaryTolerancePx);
    return changed;
}

bool validate(OutputSettings &s)
{
    const OutputSettings defaults;
    bool changed = false;

    if (s.paper != QLatin1String("a4") && s.paper != QLatin1String("letter")) {
        s.paper = defaults.paper;
        changed = true;
    }
    if (s.orientation != QLatin1String("auto") && s.orientation != QLatin1String("portrait")
        && s.orientation != QLatin1String("landscape")) {
        s.orientation = defaults.orientation;
        changed = true;
    }
    changed |= clampTo(s.lineWidthMm, kMinLineWidthMm, kMaxLineWidthMm, defaults.lineWidthMm);
    return changed;
}

} // namespace pencil
