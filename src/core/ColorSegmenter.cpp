#include "core/ColorSegmenter.h"

#include "core/Validation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <queue>
#include <utility>
#include <vector>

namespace pencil {
namespace {

constexpr int kMaxSamplePixels = 24000;
constexpr int kMeanShiftIterations = 20;
constexpr int kHistogramBins = 65536;

// Luminance is weighted more heavily than chroma so pencil-oriented regions follow facial
// planes and shading instead of small skin-temperature changes.
constexpr float kLightnessWeight = 1.6f;

// Importance-aware cleanup thresholds. Regions inside the focus rectangle keep much smaller
// areas and may be thinner; high-edge regions outside it get a partial exemption. Protected
// regions can remain unnumbered, but keep their outlines.
constexpr double kFocusFraction = 0.15;
constexpr double kFocusAreaFactor = 0.15;
constexpr double kHighDetailAreaFactor = 0.45;
constexpr double kFocusThicknessFactor = 0.25;
constexpr double kHighDetailThicknessFactor = 0.45;
constexpr float kHighDetailEdge = 9.0f;
constexpr int kFocusSamplePercent = 55;

struct LabBuffers {
    int width = 0;
    int height = 0;
    std::vector<float> L;
    std::vector<float> a;
    std::vector<float> b;
};

struct PixelRect {
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;

    [[nodiscard]] bool valid() const { return x1 > x0 && y1 > y0; }
    [[nodiscard]] int width() const { return std::max(0, x1 - x0); }
    [[nodiscard]] int height() const { return std::max(0, y1 - y0); }
    [[nodiscard]] std::size_t pixelCount() const
    {
        return static_cast<std::size_t>(width()) * static_cast<std::size_t>(height());
    }
    [[nodiscard]] bool contains(int x, int y) const
    {
        return valid() && x >= x0 && x < x1 && y >= y0 && y < y1;
    }
};

PixelRect focusPixelRect(const AlgorithmSettings &settings, int width, int height)
{
    PixelRect rect;
    if (settings.focusWidth <= 0.0 || settings.focusHeight <= 0.0)
        return rect;
    rect.x0 = std::clamp(static_cast<int>(std::lround(settings.focusX * width)), 0, width);
    rect.y0 = std::clamp(static_cast<int>(std::lround(settings.focusY * height)), 0, height);
    rect.x1 = std::clamp(static_cast<int>(std::lround((settings.focusX + settings.focusWidth) * width)), 0, width);
    rect.y1 = std::clamp(static_cast<int>(std::lround((settings.focusY + settings.focusHeight) * height)), 0, height);
    if (rect.x1 <= rect.x0 || rect.y1 <= rect.y0)
        rect = PixelRect{};
    return rect;
}

float labCurve(float value)
{
    constexpr float epsilon = 216.0f / 24389.0f; // (6/29)^3
    if (value > epsilon) {
        // X, Y, and Z normalized by the D65 white stay below ~1.01 for sRGB input. A linearly
        // interpolated cube-root table is accurate to a small fraction of a Lab unit and much
        // faster than three cbrtf calls per pixel.
        constexpr int bins = 4096;
        constexpr float maxInput = 1.2f;
        static const std::array<float, bins + 1> table = [] {
            std::array<float, bins + 1> values{};
            for (int i = 0; i <= bins; ++i)
                values[static_cast<std::size_t>(i)] = std::cbrtf(maxInput * static_cast<float>(i) / static_cast<float>(bins));
            return values;
        }();
        if (value >= maxInput)
            return std::cbrtf(value);
        const float position = value * (static_cast<float>(bins) / maxInput);
        const int index = static_cast<int>(position);
        const float fraction = position - static_cast<float>(index);
        return table[static_cast<std::size_t>(index)]
               + (table[static_cast<std::size_t>(index) + 1] - table[static_cast<std::size_t>(index)]) * fraction;
    }
    return (841.0f / 108.0f) * value + 4.0f / 29.0f;
}

LabBuffers convertToLab(const ColorImage &image)
{
    LabBuffers lab;
    lab.width = image.width;
    lab.height = image.height;
    const std::size_t pixelCount = static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    lab.L.resize(pixelCount);
    lab.a.resize(pixelCount);
    lab.b.resize(pixelCount);

    float linear[256];
    for (int i = 0; i < 256; ++i) {
        const double c = static_cast<double>(i) / 255.0;
        linear[i] = static_cast<float>(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
    }

    const uint8_t *rgb = image.rgb.data();
    for (std::size_t p = 0; p < pixelCount; ++p) {
        const float r = linear[rgb[p * 3 + 0]];
        const float g = linear[rgb[p * 3 + 1]];
        const float b = linear[rgb[p * 3 + 2]];

        // sRGB D65 -> XYZ (normalized by the D65 reference white).
        const float x = (0.4124564f * r + 0.3575761f * g + 0.1804375f * b) / 0.95047f;
        const float y = 0.2126729f * r + 0.7151522f * g + 0.0721750f * b;
        const float z = (0.0193339f * r + 0.1191920f * g + 0.9503041f * b) / 1.08883f;

        const float fx = labCurve(x);
        const float fy = labCurve(y);
        const float fz = labCurve(z);
        lab.L[p] = 116.0f * fy - 16.0f;
        lab.a[p] = 500.0f * (fx - fy);
        lab.b[p] = 200.0f * (fy - fz);
    }
    return lab;
}

void boxMeanInPlace(std::vector<float> &data, std::vector<float> &scratch, int width, int height, int radius)
{
    if (radius <= 0)
        return;

    const double invWindow = 1.0 / static_cast<double>(2 * radius + 1);

    // Horizontal pass: data -> scratch.
    for (int y = 0; y < height; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k)
            sum += data[row + static_cast<std::size_t>(std::clamp(k, 0, width - 1))];
        scratch[row] = static_cast<float>(sum * invWindow);
        for (int x = 1; x < width; ++x) {
            int add;
            int remove;
            if (x > radius && x + radius < width) {
                add = x + radius;
                remove = x - radius - 1;
            } else {
                add = std::min(x + radius, width - 1);
                remove = std::clamp(x - radius - 1, 0, width - 1);
            }
            sum += static_cast<double>(data[row + static_cast<std::size_t>(add)])
                   - static_cast<double>(data[row + static_cast<std::size_t>(remove)]);
            scratch[row + static_cast<std::size_t>(x)] = static_cast<float>(sum * invWindow);
        }
    }

    // Vertical pass: scratch -> data.
    for (int x = 0; x < width; ++x) {
        double sum = 0.0;
        for (int k = -radius; k <= radius; ++k)
            sum += scratch[static_cast<std::size_t>(std::clamp(k, 0, height - 1)) * static_cast<std::size_t>(width)
                           + static_cast<std::size_t>(x)];
        data[static_cast<std::size_t>(x)] = static_cast<float>(sum * invWindow);
        for (int y = 1; y < height; ++y) {
            int add;
            int remove;
            if (y > radius && y + radius < height) {
                add = y + radius;
                remove = y - radius - 1;
            } else {
                add = std::min(y + radius, height - 1);
                remove = std::clamp(y - radius - 1, 0, height - 1);
            }
            sum += static_cast<double>(scratch[static_cast<std::size_t>(add) * static_cast<std::size_t>(width)
                                               + static_cast<std::size_t>(x)])
                   - static_cast<double>(scratch[static_cast<std::size_t>(remove) * static_cast<std::size_t>(width)
                                                 + static_cast<std::size_t>(x)]);
            data[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] =
                static_cast<float>(sum * invWindow);
        }
    }
}

void guidedFilterChannel(std::vector<float> &channel, int width, int height, int radius, float epsilon,
                         std::vector<float> &scratch1, std::vector<float> &scratch2, std::vector<float> &scratch3)
{
    const std::size_t count = channel.size();
    if (radius <= 0 || count == 0)
        return;

    // scratch1 = mean(I)
    scratch1 = channel;
    boxMeanInPlace(scratch1, scratch3, width, height, radius);

    // scratch2 = mean(I^2)
    for (std::size_t p = 0; p < count; ++p)
        scratch2[p] = channel[p] * channel[p];
    boxMeanInPlace(scratch2, scratch3, width, height, radius);

    // a = var / (var + eps), b = (1 - a) * mean(I)
    for (std::size_t p = 0; p < count; ++p) {
        const float variance = std::max(0.0f, scratch2[p] - scratch1[p] * scratch1[p]);
        const float a = variance / (variance + epsilon);
        scratch2[p] = a;
        scratch3[p] = (1.0f - a) * scratch1[p];
    }

    // Box-filter a and b; scratch1 is free after b has been computed.
    boxMeanInPlace(scratch2, scratch1, width, height, radius);
    boxMeanInPlace(scratch3, scratch1, width, height, radius);

    for (std::size_t p = 0; p < count; ++p)
        channel[p] = scratch2[p] * channel[p] + scratch3[p];
}

void smoothLab(LabBuffers &lab, double smoothingPx)
{
    if (smoothingPx <= 0.0)
        return;
    const int radius = std::clamp(static_cast<int>(std::ceil(smoothingPx)), 1, 8);
    const std::size_t count = lab.L.size();
    std::vector<float> scratch1(count);
    std::vector<float> scratch2(count);
    std::vector<float> scratch3(count);

    guidedFilterChannel(lab.L, lab.width, lab.height, radius, 16.0f, scratch1, scratch2, scratch3);
    guidedFilterChannel(lab.a, lab.width, lab.height, radius, 12.0f, scratch1, scratch2, scratch3);
    guidedFilterChannel(lab.b, lab.width, lab.height, radius, 12.0f, scratch1, scratch2, scratch3);

    for (std::size_t p = 0; p < count; ++p) {
        lab.L[p] = std::clamp(lab.L[p], 0.0f, 100.0f);
        lab.a[p] = std::clamp(lab.a[p], -128.0f, 127.0f);
        lab.b[p] = std::clamp(lab.b[p], -128.0f, 127.0f);
    }
}

struct LabValue {
    float L = 0.0f;
    float a = 0.0f;
    float b = 0.0f;
};

float distanceSquared(const LabValue &x, const LabValue &y)
{
    const float dL = (x.L - y.L) * kLightnessWeight;
    const float da = x.a - y.a;
    const float db = x.b - y.b;
    return dL * dL + da * da + db * db;
}

double meanColorDistanceSquared(double L1, double a1, double b1, double L2, double a2, double b2)
{
    const double dL = (L1 - L2) * static_cast<double>(kLightnessWeight);
    const double da = a1 - a2;
    const double db = b1 - b2;
    return dL * dL + da * da + db * db;
}

// Local Lab-lightness gradient magnitude. Used to protect fine, high-contrast features even
// when they lie outside the manual focus rectangle.
std::vector<float> computeEdgeStrength(const LabBuffers &lab)
{
    const int width = lab.width;
    const int height = lab.height;
    std::vector<float> edges(lab.L.size(), 0.0f);
    for (int y = 0; y < height; ++y) {
        const int ym = std::max(0, y - 1);
        const int yp = std::min(height - 1, y + 1);
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        const std::size_t rowUp = static_cast<std::size_t>(yp) * static_cast<std::size_t>(width);
        const std::size_t rowDown = static_cast<std::size_t>(ym) * static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            const int xm = std::max(0, x - 1);
            const int xp = std::min(width - 1, x + 1);
            const float gx = 0.5f * (lab.L[row + static_cast<std::size_t>(xp)] - lab.L[row + static_cast<std::size_t>(xm)]);
            const float gy = 0.5f * (lab.L[rowUp + static_cast<std::size_t>(x)] - lab.L[rowDown + static_cast<std::size_t>(x)]);
            edges[row + static_cast<std::size_t>(x)] = std::sqrt(gx * gx + gy * gy);
        }
    }
    return edges;
}

void restoreFocusDetail(LabBuffers &filtered, const LabBuffers &original, const PixelRect &focus)
{
    if (!focus.valid())
        return;
    for (int y = focus.y0; y < focus.y1; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(filtered.width);
        for (int x = focus.x0; x < focus.x1; ++x) {
            const std::size_t p = row + static_cast<std::size_t>(x);
            filtered.L[p] = original.L[p];
            filtered.a[p] = original.a[p];
            filtered.b[p] = original.b[p];
        }
    }
}

struct DeterministicRandom {
    uint64_t state;

    explicit DeterministicRandom(uint64_t seed)
        : state(seed)
    {
    }

    uint64_t next()
    {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    double uniform()
    {
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }
};

void appendSamplesInRect(const LabBuffers &lab, const PixelRect &rect, std::size_t target,
                         std::vector<LabValue> &samples)
{
    const int rectWidth = rect.width();
    const std::size_t area = rect.pixelCount();
    if (target == 0 || area == 0)
        return;
    const std::size_t step = std::max<std::size_t>(1, area / target);
    for (std::size_t local = 0; local < area; local += step) {
        const int lx = static_cast<int>(local % static_cast<std::size_t>(rectWidth));
        const int ly = static_cast<int>(local / static_cast<std::size_t>(rectWidth));
        const std::size_t p = static_cast<std::size_t>(rect.y0 + ly) * static_cast<std::size_t>(lab.width)
                              + static_cast<std::size_t>(rect.x0 + lx);
        samples.push_back(LabValue{lab.L[p], lab.a[p], lab.b[p]});
    }
}

std::vector<LabValue> buildSamples(const LabBuffers &lab, const PixelRect &focus)
{
    const int width = lab.width;
    const int height = lab.height;
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<LabValue> samples;
    samples.reserve(static_cast<std::size_t>(kMaxSamplePixels) + 16);

    if (!focus.valid()) {
        appendSamplesInRect(lab, PixelRect{0, 0, width, height}, kMaxSamplePixels, samples);
    } else {
        // Reserve most of the sample budget for the focus rectangle so k-means++ places more
        // color groups on faces/details, while keeping a global sample for the surroundings.
        const std::size_t focusBudget = static_cast<std::size_t>(kMaxSamplePixels * kFocusSamplePercent / 100);
        const std::size_t globalBudget = static_cast<std::size_t>(kMaxSamplePixels) - focusBudget;
        appendSamplesInRect(lab, PixelRect{0, 0, width, height}, globalBudget, samples);
        appendSamplesInRect(lab, focus, focusBudget, samples);
    }

    if (samples.empty() && total > 0)
        samples.push_back(LabValue{lab.L[0], lab.a[0], lab.b[0]});
    return samples;
}

std::vector<LabValue> clusterColors(const std::vector<LabValue> &samples, int requestedClusters)
{
    if (samples.empty())
        return {};

    const int clusterCount = std::clamp(requestedClusters, 1, static_cast<int>(samples.size()));
    std::vector<LabValue> centroids(static_cast<std::size_t>(clusterCount));
    DeterministicRandom random(0x5EED1234A5A5ULL);
    centroids[0] = samples[static_cast<std::size_t>(random.next() % samples.size())];

    std::vector<double> minDistance(samples.size(), std::numeric_limits<double>::infinity());
    for (int k = 1; k < clusterCount; ++k) {
        double total = 0.0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const double d = static_cast<double>(distanceSquared(samples[i], centroids[static_cast<std::size_t>(k - 1)]));
            if (d < minDistance[i])
                minDistance[i] = d;
            total += minDistance[i];
        }
        if (total <= 1e-12) {
            centroids[static_cast<std::size_t>(k)] = centroids[static_cast<std::size_t>(k - 1)];
            continue;
        }
        const double target = random.uniform() * total;
        double cumulative = 0.0;
        std::size_t chosen = samples.size() - 1;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            cumulative += minDistance[i];
            if (cumulative >= target) {
                chosen = i;
                break;
            }
        }
        centroids[static_cast<std::size_t>(k)] = samples[chosen];
    }

    std::vector<int> assignment(samples.size(), -1);
    for (int iteration = 0; iteration < kMeanShiftIterations; ++iteration) {
        std::vector<double> sumL(static_cast<std::size_t>(clusterCount), 0.0);
        std::vector<double> sumA(static_cast<std::size_t>(clusterCount), 0.0);
        std::vector<double> sumB(static_cast<std::size_t>(clusterCount), 0.0);
        std::vector<int> counts(static_cast<std::size_t>(clusterCount), 0);
        bool assignmentChanged = false;

        for (std::size_t i = 0; i < samples.size(); ++i) {
            int best = 0;
            float bestDistance = distanceSquared(samples[i], centroids[0]);
            for (int k = 1; k < clusterCount; ++k) {
                const float d = distanceSquared(samples[i], centroids[static_cast<std::size_t>(k)]);
                if (d < bestDistance) {
                    bestDistance = d;
                    best = k;
                }
            }
            if (assignment[i] != best) {
                assignment[i] = best;
                assignmentChanged = true;
            }
            sumL[static_cast<std::size_t>(best)] += samples[i].L;
            sumA[static_cast<std::size_t>(best)] += samples[i].a;
            sumB[static_cast<std::size_t>(best)] += samples[i].b;
            ++counts[static_cast<std::size_t>(best)];
        }

        double maxShift = 0.0;
        bool reseeded = false;
        for (int k = 0; k < clusterCount; ++k) {
            const std::size_t index = static_cast<std::size_t>(k);
            if (counts[index] > 0) {
                const LabValue updated{static_cast<float>(sumL[index] / counts[index]),
                                       static_cast<float>(sumA[index] / counts[index]),
                                       static_cast<float>(sumB[index] / counts[index])};
                maxShift = std::max<double>(maxShift, std::sqrt(distanceSquared(updated, centroids[index])));
                centroids[index] = updated;
            }
        }

        // Give empty clusters the sample farthest from its current centroid. If every sample is
        // already on a centroid, extra clusters stay as harmless duplicates.
        for (int k = 0; k < clusterCount; ++k) {
            if (counts[static_cast<std::size_t>(k)] != 0)
                continue;
            double farthest = -1.0;
            std::size_t farthestIndex = samples.size();
            for (std::size_t i = 0; i < samples.size(); ++i) {
                const double d = static_cast<double>(distanceSquared(samples[i], centroids[static_cast<std::size_t>(assignment[i])]));
                if (d > farthest) {
                    farthest = d;
                    farthestIndex = i;
                }
            }
            if (farthestIndex < samples.size() && farthest > 1e-9) {
                centroids[static_cast<std::size_t>(k)] = samples[farthestIndex];
                reseeded = true;
            }
        }

        if (!assignmentChanged && !reseeded && maxShift < 1e-3)
            break;
    }
    return centroids;
}

void assignPalette(const LabBuffers &lab, const std::vector<LabValue> &centroids, std::vector<uint8_t> &palette)
{
    const std::size_t count = lab.L.size();
    palette.resize(count);
    const int clusterCount = static_cast<int>(centroids.size());
    for (std::size_t p = 0; p < count; ++p) {
        const LabValue value{lab.L[p], lab.a[p], lab.b[p]};
        int best = 0;
        float bestDistance = distanceSquared(value, centroids[0]);
        for (int k = 1; k < clusterCount; ++k) {
            const float d = distanceSquared(value, centroids[static_cast<std::size_t>(k)]);
            if (d < bestDistance - 1e-6f) {
                bestDistance = d;
                best = k;
            }
        }
        palette[p] = static_cast<uint8_t>(best);
    }
}

struct ConnectedComponent {
    int area = 0;
    double sumL = 0.0;
    double sumA = 0.0;
    double sumB = 0.0;
    double sumEdge = 0.0;
    int focusPixels = 0;
};

struct ComponentPass {
    std::vector<int> labels;
    std::vector<ConnectedComponent> components;
};

ComponentPass buildComponents(const std::vector<uint8_t> &palette, const LabBuffers &lab,
                               const std::vector<float> &edgeStrength, const PixelRect &focus)
{
    const int width = lab.width;
    const int height = lab.height;
    const int total = width * height;
    ComponentPass pass;
    pass.labels.assign(static_cast<std::size_t>(total), -1);

    std::vector<int> queue;
    queue.reserve(1024);
    for (int start = 0; start < total; ++start) {
        if (pass.labels[static_cast<std::size_t>(start)] != -1)
            continue;
        const int id = static_cast<int>(pass.components.size());
        const uint8_t paletteLabel = palette[static_cast<std::size_t>(start)];
        pass.labels[static_cast<std::size_t>(start)] = id;
        queue.clear();
        queue.push_back(start);

        ConnectedComponent component;
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int p = queue[head];
            const std::size_t index = static_cast<std::size_t>(p);
            ++component.area;
            component.sumL += lab.L[index];
            component.sumA += lab.a[index];
            component.sumB += lab.b[index];
            component.sumEdge += edgeStrength[index];

            const int x = p % width;
            const int y = p / width;
            if (focus.contains(x, y))
                ++component.focusPixels;
            const auto visit = [&](int neighbour) {
                const std::size_t ni = static_cast<std::size_t>(neighbour);
                if (pass.labels[ni] == -1 && palette[ni] == paletteLabel) {
                    pass.labels[ni] = id;
                    queue.push_back(neighbour);
                }
            };
            if (x > 0)
                visit(p - 1);
            if (x + 1 < width)
                visit(p + 1);
            if (y > 0)
                visit(p - width);
            if (y + 1 < height)
                visit(p + width);
        }
        pass.components.push_back(component);
    }
    return pass;
}

struct MergeNode {
    int parent = 0;
    int area = 0;
    double sumL = 0.0;
    double sumA = 0.0;
    double sumB = 0.0;
    double sumEdge = 0.0;
    int focusPixels = 0;
    std::map<int, int> adjacency;
};

struct RegionWork {
    int area = 0;
    double sumL = 0.0;
    double sumA = 0.0;
    double sumB = 0.0;
    double sumEdge = 0.0;
    int focusPixels = 0;
};

std::vector<float> maxInscribedDistances(const std::vector<int> &regionAt, int width, int height, int regionCount)
{
    const std::size_t count = regionAt.size();
    const float infinity = std::numeric_limits<float>::infinity();
    std::vector<float> distance(count, infinity);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * static_cast<std::size_t>(width)
                                  + static_cast<std::size_t>(x);
            const int region = regionAt[p];
            bool boundary = (x == 0 || x == width - 1 || y == 0 || y == height - 1);
            if (!boundary) {
                boundary = regionAt[p - 1] != region || regionAt[p + 1] != region
                           || regionAt[p - static_cast<std::size_t>(width)] != region
                           || regionAt[p + static_cast<std::size_t>(width)] != region;
            }
            if (boundary)
                distance[p] = 0.0f;
        }
    }

    const float diagonal = static_cast<float>(std::sqrt(2.0));
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * static_cast<std::size_t>(width)
                                  + static_cast<std::size_t>(x);
            float d = distance[p];
            if (x > 0)
                d = std::min(d, distance[p - 1] + 1.0f);
            if (y > 0) {
                const std::size_t up = p - static_cast<std::size_t>(width);
                d = std::min(d, distance[up] + 1.0f);
                if (x > 0)
                    d = std::min(d, distance[up - 1] + diagonal);
                if (x + 1 < width)
                    d = std::min(d, distance[up + 1] + diagonal);
            }
            distance[p] = d;
        }
    }
    for (int y = height - 1; y >= 0; --y) {
        for (int x = width - 1; x >= 0; --x) {
            const std::size_t p = static_cast<std::size_t>(y) * static_cast<std::size_t>(width)
                                  + static_cast<std::size_t>(x);
            float d = distance[p];
            if (x + 1 < width)
                d = std::min(d, distance[p + 1] + 1.0f);
            if (y + 1 < height) {
                const std::size_t down = p + static_cast<std::size_t>(width);
                d = std::min(d, distance[down] + 1.0f);
                if (x + 1 < width)
                    d = std::min(d, distance[down + 1] + diagonal);
                if (x > 0)
                    d = std::min(d, distance[down - 1] + diagonal);
            }
            distance[p] = d;
        }
    }

    std::vector<float> maximum(static_cast<std::size_t>(std::max(0, regionCount)), -1.0f);
    for (std::size_t p = 0; p < count; ++p) {
        const int region = regionAt[p];
        if (region >= 0 && region < regionCount)
            maximum[static_cast<std::size_t>(region)] = std::max(maximum[static_cast<std::size_t>(region)], distance[p]);
    }
    return maximum;
}

} // namespace

Segmentation segmentColorImage(const ColorImage &image, const AlgorithmSettings &settings)
{
    AlgorithmSettings alg = settings;
    validate(alg);

    Segmentation result;
    if (image.empty())
        return result;

    const int width = image.width;
    const int height = image.height;
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    result.width = width;
    result.height = height;
    result.shadeLevels = alg.shadeLevels;

    const PixelRect focus = focusPixelRect(alg, width, height);
    const bool focusActive = focus.valid();

    // Smooth outside the focus rectangle. Inside it, keep the original Lab samples so fine
    // facial detail is not blurred away; edges are measured from the smoothed copy.
    LabBuffers lab = convertToLab(image);
    std::vector<float> edgeStrength;
    if (focusActive && alg.colorSmoothingPx > 0.0) {
        LabBuffers filtered = lab;
        smoothLab(filtered, alg.colorSmoothingPx);
        edgeStrength = computeEdgeStrength(filtered);
        restoreFocusDetail(filtered, lab, focus);
        lab = std::move(filtered);
    } else {
        smoothLab(lab, alg.colorSmoothingPx);
        edgeStrength = computeEdgeStrength(lab);
    }

    const std::vector<LabValue> samples = buildSamples(lab, focus);
    const std::vector<LabValue> centroids = clusterColors(samples, alg.colorClusters);
    if (centroids.empty())
        return result;

    std::vector<uint8_t> palette;
    assignPalette(lab, centroids, palette);

    ComponentPass pass = buildComponents(palette, lab, edgeStrength, focus);
    const int componentCount = static_cast<int>(pass.components.size());

    // Build merge nodes and merge small regions by weighted Lab color distance. Unlike Tone
    // bands, adjacent regions are not merged just because they will share a pencil shade.
    const double baseAreaThreshold = std::max(0.0, alg.minRegionPercent) / 100.0 * static_cast<double>(count);
    std::vector<int> pixelComponent = pass.labels;
    std::vector<MergeNode> nodes(static_cast<std::size_t>(componentCount));
    for (int i = 0; i < componentCount; ++i) {
        const ConnectedComponent &component = pass.components[static_cast<std::size_t>(i)];
        MergeNode &node = nodes[static_cast<std::size_t>(i)];
        node.parent = i;
        node.area = component.area;
        node.sumL = component.sumL;
        node.sumA = component.sumA;
        node.sumB = component.sumB;
        node.sumEdge = component.sumEdge;
        node.focusPixels = component.focusPixels;
    }
    const auto addBoundary = [&](int a, int b) {
        if (a == b)
            return;
        ++nodes[static_cast<std::size_t>(a)].adjacency[b];
        ++nodes[static_cast<std::size_t>(b)].adjacency[a];
    };
    for (int y = 0; y < height; ++y) {
        const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
        for (int x = 0; x < width; ++x) {
            const int a = pixelComponent[row + static_cast<std::size_t>(x)];
            if (x + 1 < width)
                addBoundary(a, pixelComponent[row + static_cast<std::size_t>(x + 1)]);
            if (y + 1 < height)
                addBoundary(a, pixelComponent[row + static_cast<std::size_t>(x) + static_cast<std::size_t>(width)]);
        }
    }

    const auto findRoot = [&nodes](int node) {
        int root = node;
        while (nodes[static_cast<std::size_t>(root)].parent != root)
            root = nodes[static_cast<std::size_t>(root)].parent;
        int current = node;
        while (nodes[static_cast<std::size_t>(current)].parent != current) {
            const int next = nodes[static_cast<std::size_t>(current)].parent;
            nodes[static_cast<std::size_t>(current)].parent = root;
            current = next;
        }
        return root;
    };

    // Focus regions and high-edge regions are allowed to be smaller before area cleanup.
    const auto areaThresholdFor = [&](const MergeNode &node) {
        if (baseAreaThreshold <= 0.0 || node.area <= 0)
            return baseAreaThreshold;
        double factor = 1.0;
        if (focusActive && static_cast<double>(node.focusPixels) >= kFocusFraction * static_cast<double>(node.area))
            factor = std::min(factor, kFocusAreaFactor);
        if (node.sumEdge / static_cast<double>(node.area) >= static_cast<double>(kHighDetailEdge))
            factor = std::min(factor, kHighDetailAreaFactor);
        return baseAreaThreshold * factor;
    };

    if (baseAreaThreshold > 0.0 && componentCount > 1) {
        using QueueItem = std::pair<int, int>; // (area, node id)
        std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> queue;
        for (int i = 0; i < componentCount; ++i) {
            const MergeNode &node = nodes[static_cast<std::size_t>(i)];
            if (static_cast<double>(node.area) < areaThresholdFor(node))
                queue.emplace(node.area, i);
        }

        int rootCount = componentCount;
        const auto absorb = [&](int keep, int other) {
            MergeNode &keepNode = nodes[static_cast<std::size_t>(keep)];
            MergeNode &otherNode = nodes[static_cast<std::size_t>(other)];

            otherNode.parent = keep;
            keepNode.adjacency.erase(other);
            otherNode.adjacency.erase(keep);

            for (const auto &[neighbour, shared] : otherNode.adjacency) {
                MergeNode &neighbourNode = nodes[static_cast<std::size_t>(neighbour)];
                neighbourNode.adjacency.erase(other);
                neighbourNode.adjacency[keep] += shared;
                keepNode.adjacency[neighbour] += shared;
            }

            keepNode.area += otherNode.area;
            keepNode.sumL += otherNode.sumL;
            keepNode.sumA += otherNode.sumA;
            keepNode.sumB += otherNode.sumB;
            keepNode.sumEdge += otherNode.sumEdge;
            keepNode.focusPixels += otherNode.focusPixels;
            otherNode.area = 0;
            otherNode.sumL = 0.0;
            otherNode.sumA = 0.0;
            otherNode.sumB = 0.0;
            otherNode.sumEdge = 0.0;
            otherNode.focusPixels = 0;
            otherNode.adjacency.clear();
        };

        while (rootCount > 1 && !queue.empty()) {
            const auto [queuedArea, id] = queue.top();
            queue.pop();
            MergeNode &node = nodes[static_cast<std::size_t>(id)];
            if (node.parent != id)
                continue;
            if (static_cast<double>(node.area) >= areaThresholdFor(node))
                continue;
            if (node.adjacency.empty())
                continue;
            Q_UNUSED(queuedArea);

            const double ownL = node.sumL / static_cast<double>(node.area);
            const double ownA = node.sumA / static_cast<double>(node.area);
            const double ownB = node.sumB / static_cast<double>(node.area);

            int best = -1;
            double bestDistance = std::numeric_limits<double>::infinity();
            int bestShared = 0;
            for (const auto &[neighbour, shared] : node.adjacency) {
                if (neighbour == id || nodes[static_cast<std::size_t>(neighbour)].parent != neighbour)
                    continue;
                const MergeNode &other = nodes[static_cast<std::size_t>(neighbour)];
                if (other.area <= 0)
                    continue;
                const double distance = meanColorDistanceSquared(
                    ownL, ownA, ownB, other.sumL / static_cast<double>(other.area),
                    other.sumA / static_cast<double>(other.area), other.sumB / static_cast<double>(other.area));
                constexpr double epsilon = 1e-12;
                if (best < 0 || distance < bestDistance - epsilon
                    || (std::abs(distance - bestDistance) <= epsilon
                        && (shared > bestShared || (shared == bestShared && neighbour < best)))) {
                    best = neighbour;
                    bestDistance = distance;
                    bestShared = shared;
                }
            }
            if (best < 0)
                continue;

            absorb(best, id);
            --rootCount;
            if (static_cast<double>(nodes[static_cast<std::size_t>(best)].area)
                < areaThresholdFor(nodes[static_cast<std::size_t>(best)])) {
                queue.emplace(nodes[static_cast<std::size_t>(best)].area, best);
            }
        }
    }

    std::vector<int> rootToRegion(static_cast<std::size_t>(componentCount), -1);
    result.regionAt.resize(count);
    std::vector<RegionWork> work;
    work.reserve(static_cast<std::size_t>(componentCount));
    for (std::size_t p = 0; p < count; ++p) {
        const int root = findRoot(pixelComponent[p]);
        int &regionIndex = rootToRegion[static_cast<std::size_t>(root)];
        if (regionIndex < 0) {
            regionIndex = static_cast<int>(work.size());
            const MergeNode &node = nodes[static_cast<std::size_t>(root)];
            work.push_back(RegionWork{node.area, node.sumL, node.sumA, node.sumB, node.sumEdge, node.focusPixels});
        }
        result.regionAt[p] = regionIndex;
    }

    // Drawability cleanup: merge slivers unless they are focus or high-detail regions, which
    // are allowed to be thinner so eyes, lips, glasses, and similar features survive.
    const double baseThicknessThresholdPx = 0.012 * static_cast<double>(std::max(width, height));
    const auto thicknessThresholdFor = [&](const RegionWork &region) {
        if (region.area <= 0)
            return baseThicknessThresholdPx;
        double factor = 1.0;
        if (focusActive && static_cast<double>(region.focusPixels) >= kFocusFraction * static_cast<double>(region.area))
            factor = std::min(factor, kFocusThicknessFactor);
        if (region.sumEdge / static_cast<double>(region.area) >= static_cast<double>(kHighDetailEdge))
            factor = std::min(factor, kHighDetailThicknessFactor);
        return baseThicknessThresholdPx * factor;
    };

    for (int passIndex = 0; passIndex < 10; ++passIndex) {
        const int regionCount = static_cast<int>(work.size());
        if (regionCount <= 1)
            break;

        std::vector<std::map<int, int>> adjacency(static_cast<std::size_t>(regionCount));
        const auto addAdjacency = [&](int a, int b) {
            if (a == b)
                return;
            ++adjacency[static_cast<std::size_t>(a)][b];
            ++adjacency[static_cast<std::size_t>(b)][a];
        };
        for (int y = 0; y < height; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            for (int x = 0; x < width; ++x) {
                const int a = result.regionAt[row + static_cast<std::size_t>(x)];
                if (x + 1 < width)
                    addAdjacency(a, result.regionAt[row + static_cast<std::size_t>(x + 1)]);
                if (y + 1 < height)
                    addAdjacency(a, result.regionAt[row + static_cast<std::size_t>(x) + static_cast<std::size_t>(width)]);
            }
        }

        const std::vector<float> maxDistance = maxInscribedDistances(result.regionAt, width, height, regionCount);
        std::vector<uint8_t> thin(static_cast<std::size_t>(regionCount), 0);
        bool anyThin = false;
        for (int i = 0; i < regionCount; ++i) {
            if (static_cast<double>(maxDistance[static_cast<std::size_t>(i)]) < thicknessThresholdFor(work[static_cast<std::size_t>(i)])) {
                thin[static_cast<std::size_t>(i)] = 1;
                anyThin = true;
            }
        }
        if (!anyThin)
            break;

        std::vector<int> destination(static_cast<std::size_t>(regionCount), -1);
        for (int i = 0; i < regionCount; ++i) {
            if (!thin[static_cast<std::size_t>(i)])
                continue;
            const RegionWork &own = work[static_cast<std::size_t>(i)];
            const double ownL = own.sumL / static_cast<double>(std::max(1, own.area));
            const double ownA = own.sumA / static_cast<double>(std::max(1, own.area));
            const double ownB = own.sumB / static_cast<double>(std::max(1, own.area));

            int best = -1;
            double bestDistance = std::numeric_limits<double>::infinity();
            int bestShared = 0;
            for (const auto &[neighbour, shared] : adjacency[static_cast<std::size_t>(i)]) {
                const RegionWork &other = work[static_cast<std::size_t>(neighbour)];
                if (other.area <= 0)
                    continue;
                const double distance = meanColorDistanceSquared(
                    ownL, ownA, ownB, other.sumL / static_cast<double>(other.area),
                    other.sumA / static_cast<double>(other.area), other.sumB / static_cast<double>(other.area));
                constexpr double epsilon = 1e-12;
                if (best < 0 || distance < bestDistance - epsilon
                    || (std::abs(distance - bestDistance) <= epsilon
                        && (shared > bestShared || (shared == bestShared && neighbour < best)))) {
                    best = neighbour;
                    bestDistance = distance;
                    bestShared = shared;
                }
            }
            destination[static_cast<std::size_t>(i)] = best >= 0 ? best : i;
        }

        // Resolve chains/cycles of thin-to-thin destinations; a cycle survivor remains thin
        // this pass and is reconsidered after its neighbors have been absorbed.
        std::vector<uint8_t> state(static_cast<std::size_t>(regionCount), 0);
        std::vector<int> rootOf(static_cast<std::size_t>(regionCount), -1);
        std::vector<int> path;
        for (int i = 0; i < regionCount; ++i) {
            if (!thin[static_cast<std::size_t>(i)] || state[static_cast<std::size_t>(i)] != 0)
                continue;

            path.clear();
            int current = i;
            while (thin[static_cast<std::size_t>(current)] && state[static_cast<std::size_t>(current)] == 0) {
                state[static_cast<std::size_t>(current)] = 1;
                path.push_back(current);
                current = destination[static_cast<std::size_t>(current)];
            }

            int root = current;
            if (thin[static_cast<std::size_t>(current)]) {
                if (state[static_cast<std::size_t>(current)] == 2) {
                    root = rootOf[static_cast<std::size_t>(current)];
                } else {
                    destination[static_cast<std::size_t>(current)] = current;
                    root = current;
                }
            }
            for (auto it = path.rbegin(); it != path.rend(); ++it) {
                rootOf[static_cast<std::size_t>(*it)] = root;
                state[static_cast<std::size_t>(*it)] = 2;
            }
        }

        std::vector<RegionWork> aggregated(static_cast<std::size_t>(regionCount));
        for (int i = 0; i < regionCount; ++i) {
            const int root = thin[static_cast<std::size_t>(i)] ? rootOf[static_cast<std::size_t>(i)] : i;
            RegionWork &target = aggregated[static_cast<std::size_t>(root)];
            target.area += work[static_cast<std::size_t>(i)].area;
            target.sumL += work[static_cast<std::size_t>(i)].sumL;
            target.sumA += work[static_cast<std::size_t>(i)].sumA;
            target.sumB += work[static_cast<std::size_t>(i)].sumB;
            target.sumEdge += work[static_cast<std::size_t>(i)].sumEdge;
            target.focusPixels += work[static_cast<std::size_t>(i)].focusPixels;
        }

        std::vector<int> rootToNew(static_cast<std::size_t>(regionCount), -1);
        std::vector<RegionWork> nextWork;
        nextWork.reserve(static_cast<std::size_t>(regionCount));
        for (std::size_t p = 0; p < count; ++p) {
            const int oldRegion = result.regionAt[p];
            const int root = thin[static_cast<std::size_t>(oldRegion)] ? rootOf[static_cast<std::size_t>(oldRegion)]
                                                                       : oldRegion;
            int &newIndex = rootToNew[static_cast<std::size_t>(root)];
            if (newIndex < 0) {
                newIndex = static_cast<int>(nextWork.size());
                nextWork.push_back(aggregated[static_cast<std::size_t>(root)]);
            }
            result.regionAt[p] = newIndex;
        }
        work = std::move(nextWork);
    }

    result.regions.reserve(work.size());
    for (const RegionWork &item : work) {
        Region region;
        region.area = item.area;
        region.meanTone = std::clamp((item.sumL / static_cast<double>(std::max(1, item.area))) / 100.0, 0.0, 1.0);
        region.shade = 0;
        result.regions.push_back(region);
    }
    return result;
}

void applyColorTones(VectorDocument &document, const AlgorithmSettings &settings)
{
    AlgorithmSettings alg = settings;
    validate(alg);
    document.shadeLevels = alg.shadeLevels;
    if (document.regions.empty())
        return;

    std::vector<double> histogram(kHistogramBins, 0.0);
    double totalWeight = 0.0;
    double minValue = 1.0;
    double maxValue = 0.0;
    for (const RegionGeometry &region : document.regions) {
        const double value = std::clamp(region.meanTone, 0.0, 1.0);
        minValue = std::min(minValue, value);
        maxValue = std::max(maxValue, value);
        const int bin = std::clamp(static_cast<int>(value * (kHistogramBins - 1)), 0, kHistogramBins - 1);
        const double weight = static_cast<double>(std::max(1, region.area));
        histogram[static_cast<std::size_t>(bin)] += weight;
        totalWeight += weight;
    }

    double low = 0.0;
    double high = 1.0;
    if (alg.autoLevels) {
        int minBin = 0;
        while (minBin < kHistogramBins - 1 && histogram[static_cast<std::size_t>(minBin)] == 0.0)
            ++minBin;
        int maxBin = kHistogramBins - 1;
        while (maxBin > 0 && histogram[static_cast<std::size_t>(maxBin)] == 0.0)
            --maxBin;

        const double clip = std::clamp(alg.contrastClipPercent, 0.0, 45.0) / 100.0;
        low = minValue;
        high = maxValue;
        if (clip > 0.0) {
            const double lowTarget = clip * totalWeight;
            const double highTarget = (1.0 - clip) * totalWeight;
            int lowBin = minBin;
            int highBin = maxBin;
            {
                double cumulative = 0.0;
                for (int bin = 0; bin < kHistogramBins; ++bin) {
                    cumulative += histogram[static_cast<std::size_t>(bin)];
                    if (cumulative > lowTarget) {
                        lowBin = bin;
                        break;
                    }
                }
            }
            {
                double cumulative = 0.0;
                for (int bin = 0; bin < kHistogramBins; ++bin) {
                    cumulative += histogram[static_cast<std::size_t>(bin)];
                    if (cumulative >= highTarget) {
                        highBin = bin;
                        break;
                    }
                }
            }
            if (lowBin < highBin) {
                low = static_cast<double>(lowBin) / static_cast<double>(kHistogramBins - 1);
                high = static_cast<double>(highBin) / static_cast<double>(kHistogramBins - 1);
            }
        }
        if (high <= low) {
            low = 0.0;
            high = 1.0;
        }
    }

    const double range = high - low;
    const double exponent = 1.0 / alg.gamma;
    for (RegionGeometry &region : document.regions) {
        double tone = std::clamp((std::clamp(region.meanTone, 0.0, 1.0) - low) / range, 0.0, 1.0);
        if (alg.gamma != 1.0)
            tone = std::pow(tone, exponent);
        // Light tones map to low shade codes (bare paper / light pencils); dark tones map to
        // high shade codes (dark pencils / black).
        const long shade = std::lround((1.0 - tone) * static_cast<double>(alg.shadeLevels - 1));
        region.shade = static_cast<int>(std::clamp<long>(shade, 0, alg.shadeLevels - 1));
    }
}

} // namespace pencil
