#include "core/Labeler.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace pencil {
namespace {

bool pointInLoops(const std::vector<std::vector<LatticePoint>> &loops, double px, double py)
{
    bool inside = false;
    for (const auto &loop : loops) {
        if (loop.size() < 4)
            continue;
        for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
            const LatticePoint &a = loop[i];
            const LatticePoint &b = loop[i + 1];
            const double ay = static_cast<double>(a.y);
            const double by = static_cast<double>(b.y);
            if ((ay > py) != (by > py)) {
                const double ax = static_cast<double>(a.x);
                const double bx = static_cast<double>(b.x);
                const double crossingX = ax + (py - ay) * (bx - ax) / (by - ay);
                if (px < crossingX)
                    inside = !inside;
            }
        }
    }
    return inside;
}

} // namespace

std::vector<LabelAnchor> placeLabels(const Segmentation &segmentation, const VectorDocument &document)
{
    const int width = segmentation.width;
    const int height = segmentation.height;
    const int regionCount = static_cast<int>(segmentation.regions.size());
    std::vector<LabelAnchor> anchors(static_cast<std::size_t>(std::max(0, regionCount)));
    if (width <= 0 || height <= 0 || regionCount <= 0
        || segmentation.regionAt.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return anchors;
    }

    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const auto &regionAt = segmentation.regionAt;

    // Chamfer distance from each pixel centre to the nearest pixel on a region boundary.
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<float> distance(count, inf);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * width + x;
            const int region = regionAt[p];
            bool boundary = (x == 0 || x == width - 1 || y == 0 || y == height - 1);
            if (!boundary) {
                boundary = regionAt[p - 1] != region || regionAt[p + 1] != region
                           || regionAt[p - width] != region || regionAt[p + width] != region;
            }
            if (boundary)
                distance[p] = 0.0f;
        }
    }

    const float diagonal = static_cast<float>(std::sqrt(2.0));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * width + x;
            float d = distance[p];
            if (x > 0)
                d = std::min(d, distance[p - 1] + 1.0f);
            if (y > 0) {
                d = std::min(d, distance[p - width] + 1.0f);
                if (x > 0)
                    d = std::min(d, distance[p - width - 1] + diagonal);
                if (x + 1 < width)
                    d = std::min(d, distance[p - width + 1] + diagonal);
            }
            distance[p] = d;
        }
    }
    for (int y = height - 1; y >= 0; --y) {
        for (int x = width - 1; x >= 0; --x) {
            const std::size_t p = static_cast<std::size_t>(y) * width + x;
            float d = distance[p];
            if (x + 1 < width)
                d = std::min(d, distance[p + 1] + 1.0f);
            if (y + 1 < height) {
                d = std::min(d, distance[p + width] + 1.0f);
                if (x + 1 < width)
                    d = std::min(d, distance[p + width + 1] + diagonal);
                if (x > 0)
                    d = std::min(d, distance[p + width - 1] + diagonal);
            }
            distance[p] = d;
        }
    }

    std::vector<double> sumX(static_cast<std::size_t>(regionCount), 0.0);
    std::vector<double> sumY(static_cast<std::size_t>(regionCount), 0.0);
    std::vector<int> counts(static_cast<std::size_t>(regionCount), 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int region = regionAt[static_cast<std::size_t>(y) * width + x];
            if (region < 0 || region >= regionCount)
                continue;
            sumX[static_cast<std::size_t>(region)] += static_cast<double>(x) + 0.5;
            sumY[static_cast<std::size_t>(region)] += static_cast<double>(y) + 0.5;
            ++counts[static_cast<std::size_t>(region)];
        }
    }

    std::vector<float> bestDistance(static_cast<std::size_t>(regionCount), -1.0f);
    std::vector<double> bestCentroidScore(static_cast<std::size_t>(regionCount),
                                          std::numeric_limits<double>::infinity());
    std::vector<int> bestX(static_cast<std::size_t>(regionCount), -1);
    std::vector<int> bestY(static_cast<std::size_t>(regionCount), -1);

    std::vector<double> centroidX(static_cast<std::size_t>(regionCount), 0.0);
    std::vector<double> centroidY(static_cast<std::size_t>(regionCount), 0.0);
    for (int r = 0; r < regionCount; ++r) {
        if (counts[static_cast<std::size_t>(r)] > 0) {
            centroidX[static_cast<std::size_t>(r)] = sumX[static_cast<std::size_t>(r)] / counts[static_cast<std::size_t>(r)];
            centroidY[static_cast<std::size_t>(r)] = sumY[static_cast<std::size_t>(r)] / counts[static_cast<std::size_t>(r)];
        }
    }

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * width + x;
            const int region = regionAt[p];
            if (region < 0 || region >= regionCount)
                continue;
            const double cx = static_cast<double>(x) + 0.5;
            const double cy = static_cast<double>(y) + 0.5;
            const double dx = cx - centroidX[static_cast<std::size_t>(region)];
            const double dy = cy - centroidY[static_cast<std::size_t>(region)];
            const double score = dx * dx + dy * dy;
            const float d = distance[p];
            const std::size_t r = static_cast<std::size_t>(region);
            constexpr double epsilon = 1e-5;
            if (d > bestDistance[r] + epsilon
                || (std::abs(static_cast<double>(d) - static_cast<double>(bestDistance[r])) <= epsilon
                    && score < bestCentroidScore[r] - 1e-9)) {
                bestDistance[r] = d;
                bestCentroidScore[r] = score;
                bestX[r] = x;
                bestY[r] = y;
            }
        }
    }

    const double safety = 0.5 + std::max(0.0, document.usedTolerancePx) + 0.35;
    for (int r = 0; r < regionCount; ++r) {
        const std::size_t index = static_cast<std::size_t>(r);
        if (bestX[index] < 0 || index >= document.regions.size())
            continue;
        const double cx = static_cast<double>(bestX[index]) + 0.5;
        const double cy = static_cast<double>(bestY[index]) + 0.5;
        // Chamfer distance can slightly exceed true Euclidean distance, so shrink it by 8%
        // before subtracting the half-pixel, simplification, and rounding margins.
        double radius = static_cast<double>(bestDistance[index]) * 0.92 - safety;
        if (radius <= 0.5)
            continue;
        if (!pointInLoops(document.regions[index].loops, cx, cy))
            continue;
        anchors[index] = LabelAnchor{cx, cy, radius};
    }
    return anchors;
}

} // namespace pencil
