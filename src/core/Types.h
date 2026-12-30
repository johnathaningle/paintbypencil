#pragma once

#include <QString>

#include <cstdint>
#include <utility>
#include <vector>

namespace pencil {

struct AlgorithmSettings {
    QString segmentationMode = QStringLiteral("color"); // "color" | "tone"
    int workingSize = 1600;              // longest side of the working image, px
    int colorClusters = 16;              // color palette size for Color shapes, 6..32
    double colorSmoothingPx = 2.0;       // edge-preserving smoothing radius for Color shapes
    // Optional detail-focus rectangle in normalized image coordinates (0..1). Zero width or
    // height means no focus. This is image-specific and is not stored in the settings file.
    double focusX = 0.0;
    double focusY = 0.0;
    double focusWidth = 0.0;
    double focusHeight = 0.0;
    double blurSigma = 1.0;              // Gaussian pre-blur, Tone bands only, working px
    bool autoLevels = true;
    double contrastClipPercent = 0.5;    // clipped at each end before stretching
    double gamma = 1.0;
    int shadeLevels = 6;                 // 3..12
    double minRegionPercent = 0.16;      // % of working image area
    double boundaryTolerancePx = 0.7;    // RDP tolerance, working px
    double antialiasPx = 1.0;            // boundary anti-aliasing smoothing, working px; 0 disables
};

struct OutputSettings {
    QString paper = QStringLiteral("a4");              // "a4" | "letter"
    QString orientation = QStringLiteral("auto");      // "auto" | "portrait" | "landscape"
    double lineWidthMm = 0.25;
    bool includeReference = true;
    bool openAfterGenerate = true;
};

struct GrayImage {
    int width = 0;
    int height = 0;
    std::vector<float> pixels;           // row-major luminance in [0, 1]

    [[nodiscard]] bool empty() const noexcept { return width <= 0 || height <= 0 || pixels.empty(); }
};

struct ColorImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb;            // row-major sRGB bytes, 3 per pixel

    [[nodiscard]] bool empty() const noexcept { return width <= 0 || height <= 0 || rgb.empty(); }
};

struct Region {
    int area = 0;
    double meanTone = 0.0;
    double detail = 0.0;                 // automatic detail importance in [0, 1]
    int shade = 0;                       // 0-based shade code, output uses shade + 1
};

struct Segmentation {
    int width = 0;
    int height = 0;
    int shadeLevels = 0;
    std::vector<int> regionAt;           // region index per pixel
    std::vector<Region> regions;
};

struct LatticePoint {
    int x = 0;
    int y = 0;

    bool operator==(const LatticePoint &) const = default;
};

// Subpixel point used for anti-aliased segment outlines. Shared chains and region loops use
// the same smoothed curve so adjacent regions still meet exactly.
struct SmoothPoint {
    double x = 0.0;
    double y = 0.0;

    bool operator==(const SmoothPoint &) const = default;
};

struct BoundaryChain {
    std::vector<LatticePoint> points;    // shared between two regions, or against the outside
    std::vector<SmoothPoint> smoothPoints; // anti-aliased render path; empty when disabled
};

struct RegionGeometry {
    int shade = 0;
    int area = 0;
    double meanTone = 0.0;
    double detail = 0.0;                 // automatic detail importance in [0, 1]
    std::vector<std::vector<LatticePoint>> loops; // closed: first == last
    std::vector<std::vector<SmoothPoint>> smoothLoops; // anti-aliased render paths; empty when disabled
};

struct LabelAnchor {
    double x = 0.0;
    double y = 0.0;
    double radius = 0.0;                 // safe inscribed radius in working px; <= 0 means no anchor
};

struct VectorDocument {
    int width = 0;
    int height = 0;
    int shadeLevels = 0;
    double usedTolerancePx = 0.0;
    double antialiasPx = 0.0;
    std::vector<BoundaryChain> chains;
    std::vector<RegionGeometry> regions;
    std::vector<LabelAnchor> labels;     // parallel to regions
    // Per-region neighbours and shared boundary length, parallel to regions. Used by tone
    // assignment to keep local contrast without re-running segmentation.
    std::vector<std::vector<std::pair<int, int>>> adjacency;
};

} // namespace pencil
