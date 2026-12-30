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

    // Normalize the optional focus rectangle. Values below the minimum usable size are
    // treated as "no focus" so stale coordinates never affect segmentation.
    constexpr double kMinFocusExtent = 0.02;
    double fx = std::isfinite(s.focusX) ? s.focusX : 0.0;
    double fy = std::isfinite(s.focusY) ? s.focusY : 0.0;
    double fw = std::isfinite(s.focusWidth) ? s.focusWidth : 0.0;
    double fh = std::isfinite(s.focusHeight) ? s.focusHeight : 0.0;
    fx = std::clamp(fx, 0.0, 1.0);
    fy = std::clamp(fy, 0.0, 1.0);
    fw = std::clamp(fw, 0.0, 1.0 - fx);
    fh = std::clamp(fh, 0.0, 1.0 - fy);
    if (fw < kMinFocusExtent || fh < kMinFocusExtent) {
        fx = 0.0;
        fy = 0.0;
        fw = 0.0;
        fh = 0.0;
    }
    if (fx != s.focusX || fy != s.focusY || fw != s.focusWidth || fh != s.focusHeight) {
        s.focusX = fx;
        s.focusY = fy;
        s.focusWidth = fw;
        s.focusHeight = fh;
        changed = true;
    }

    changed |= clampTo(s.blurSigma, kMinBlurSigma, kMaxBlurSigma, defaults.blurSigma);
    changed |= clampTo(s.contrastClipPercent, kMinContrastClipPercent, kMaxContrastClipPercent,
                       defaults.contrastClipPercent);
    changed |= clampTo(s.gamma, kMinGamma, kMaxGamma, defaults.gamma);
    changed |= clampTo(s.shadeLevels, kMinShadeLevels, kMaxShadeLevels, defaults.shadeLevels);
    changed |= clampTo(s.minRegionPercent, kMinRegionPercent, kMaxRegionPercent,
                       defaults.minRegionPercent);
    changed |= clampTo(s.boundaryTolerancePx, kMinBoundaryTolerancePx, kMaxBoundaryTolerancePx,
                       defaults.boundaryTolerancePx);
    changed |= clampTo(s.antialiasPx, kMinAntialiasPx, kMaxAntialiasPx, defaults.antialiasPx);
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
