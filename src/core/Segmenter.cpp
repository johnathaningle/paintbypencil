#include "core/Segmenter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace pencil {
namespace {

constexpr int kHistogramBins = 65536;

std::vector<float> blurImage(const std::vector<float> &input, int width, int height, double sigma)
{
    if (sigma <= 0.0 || input.empty())
        return input;

    const int radius = std::max(1, static_cast<int>(std::ceil(3.0 * sigma)));
    std::vector<double> kernel(static_cast<std::size_t>(2 * radius + 1));
    double total = 0.0;
    for (int i = -radius; i <= radius; ++i) {
        const double value = std::exp(-(static_cast<double>(i) * static_cast<double>(i))
                                      / (2.0 * sigma * sigma));
        kernel[static_cast<std::size_t>(i + radius)] = value;
        total += value;
    }
    for (double &value : kernel)
        value /= total;

    const std::size_t count = input.size();
    std::vector<float> horizontal(count);
    std::vector<float> output(count);

    for (int y = 0; y < height; ++y) {
        const float *row = input.data() + static_cast<std::size_t>(y) * width;
        float *dst = horizontal.data() + static_cast<std::size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            double sum = 0.0;
            for (int k = -radius; k <= radius; ++k) {
                const int sx = std::clamp(x + k, 0, width - 1);
                sum += kernel[static_cast<std::size_t>(k + radius)] * static_cast<double>(row[sx]);
            }
            dst[x] = static_cast<float>(sum);
        }
    }

    for (int y = 0; y < height; ++y) {
        float *dst = output.data() + static_cast<std::size_t>(y) * width;
        for (int x = 0; x < width; ++x) {
            double sum = 0.0;
            for (int k = -radius; k <= radius; ++k) {
                const int sy = std::clamp(y + k, 0, height - 1);
                sum += kernel[static_cast<std::size_t>(k + radius)]
                       * static_cast<double>(horizontal[static_cast<std::size_t>(sy) * width + x]);
            }
            dst[x] = static_cast<float>(sum);
        }
    }
    return output;
}

int quantize(double tone, int levels)
{
    const double clamped = std::clamp(tone, 0.0, 1.0);
    const long index = std::lround(clamped * static_cast<double>(levels - 1));
    return static_cast<int>(std::clamp<long>(index, 0, levels - 1));
}

struct ComponentStats {
    int area = 0;
    double sumTone = 0.0;
    int shade = 0;
};

struct ComponentPass {
    std::vector<int> labels;
    std::vector<ComponentStats> comps;
};

ComponentPass buildComponents(const std::vector<uint8_t> &shades, const std::vector<float> &tones,
                              int width, int height)
{
    ComponentPass pass;
    const int count = width * height;
    pass.labels.assign(static_cast<std::size_t>(count), -1);

    std::vector<int> queue;
    queue.reserve(1024);

    for (int start = 0; start < count; ++start) {
        if (pass.labels[static_cast<std::size_t>(start)] != -1)
            continue;

        const int id = static_cast<int>(pass.comps.size());
        const uint8_t shade = shades[static_cast<std::size_t>(start)];
        pass.labels[static_cast<std::size_t>(start)] = id;
        queue.clear();
        queue.push_back(start);

        int area = 0;
        double sum = 0.0;
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int p = queue[head];
            ++area;
            sum += static_cast<double>(tones[static_cast<std::size_t>(p)]);
            const int x = p % width;
            const int y = p / width;

            const auto visit = [&](int neighbour) {
                const std::size_t index = static_cast<std::size_t>(neighbour);
                if (pass.labels[index] == -1 && shades[index] == shade) {
                    pass.labels[index] = id;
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
        pass.comps.push_back(ComponentStats{area, sum, static_cast<int>(shade)});
    }
    return pass;
}

} // namespace

std::vector<float> prepareTones(const GrayImage &image, const AlgorithmSettings &settings)
{
    if (image.empty())
        return {};

    const int width = image.width;
    const int height = image.height;
    const std::size_t count = image.pixels.size();

    std::vector<float> tones = blurImage(image.pixels, width, height, settings.blurSigma);

    if (settings.autoLevels) {
        double minValue = 1.0;
        double maxValue = 0.0;
        std::vector<uint32_t> histogram(kHistogramBins, 0);
        auto binOf = [](float value) {
            const double clamped = std::clamp(static_cast<double>(value), 0.0, 1.0);
            const int bin = static_cast<int>(clamped * static_cast<double>(kHistogramBins - 1));
            return std::clamp(bin, 0, kHistogramBins - 1);
        };
        for (float value : tones) {
            const double clamped = std::clamp(static_cast<double>(value), 0.0, 1.0);
            minValue = std::min(minValue, clamped);
            maxValue = std::max(maxValue, clamped);
            ++histogram[static_cast<std::size_t>(binOf(value))];
        }

        int minBin = 0;
        while (minBin < kHistogramBins - 1 && histogram[static_cast<std::size_t>(minBin)] == 0)
            ++minBin;
        int maxBin = kHistogramBins - 1;
        while (maxBin > 0 && histogram[static_cast<std::size_t>(maxBin)] == 0)
            --maxBin;

        const double clip = std::clamp(settings.contrastClipPercent, 0.0, 45.0) / 100.0;
        double low = minValue;
        double high = maxValue;

        if (clip > 0.0) {
            const double lowTarget = clip * static_cast<double>(count);
            const double highTarget = (1.0 - clip) * static_cast<double>(count);

            int lowBin = minBin;
            int highBin = maxBin;
            {
                uint64_t cumulative = 0;
                for (int bin = 0; bin < kHistogramBins; ++bin) {
                    cumulative += histogram[static_cast<std::size_t>(bin)];
                    if (static_cast<double>(cumulative) > lowTarget) {
                        lowBin = bin;
                        break;
                    }
                }
            }
            {
                uint64_t cumulative = 0;
                for (int bin = 0; bin < kHistogramBins; ++bin) {
                    cumulative += histogram[static_cast<std::size_t>(bin)];
                    if (static_cast<double>(cumulative) >= highTarget) {
                        highBin = bin;
                        break;
                    }
                }
            }
            // Heavy clipping can collapse both percentiles onto the same dominant tone. In that
            // case preserve whatever contrast exists instead of flattening the image.
            if (lowBin >= highBin) {
                lowBin = minBin;
                highBin = maxBin;
            }
            low = static_cast<double>(lowBin) / static_cast<double>(kHistogramBins - 1);
            high = static_cast<double>(highBin) / static_cast<double>(kHistogramBins - 1);
        }

        if (high > low) {
            const double range = high - low;
            for (float &tone : tones) {
                const double normalized = (static_cast<double>(tone) - low) / range;
                tone = static_cast<float>(std::clamp(normalized, 0.0, 1.0));
            }
        }
    }

    if (settings.gamma != 1.0) {
        const double exponent = 1.0 / settings.gamma;
        for (float &tone : tones) {
            const double clamped = std::clamp(static_cast<double>(tone), 0.0, 1.0);
            tone = static_cast<float>(std::pow(clamped, exponent));
        }
    }
    return tones;
}

Segmentation segmentTones(int width, int height, const std::vector<float> &tones, int shadeLevels,
                          double minRegionPercent)
{
    Segmentation result;
    if (width <= 0 || height <= 0
        || tones.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height)
        || shadeLevels < 2) {
        return result;
    }

    result.width = width;
    result.height = height;
    result.shadeLevels = shadeLevels;

    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<uint8_t> shades(count);
    for (std::size_t p = 0; p < count; ++p)
        shades[p] = static_cast<uint8_t>(quantize(1.0 - static_cast<double>(tones[p]), shadeLevels));

    const double threshold = std::max(0.0, minRegionPercent) / 100.0
                             * static_cast<double>(count);

    ComponentPass pass;
    while (true) {
        pass = buildComponents(shades, tones, width, height);
        const int componentCount = static_cast<int>(pass.comps.size());
        if (componentCount <= 1 || threshold <= 0.0)
            break;

        std::vector<uint8_t> isSmall(static_cast<std::size_t>(componentCount), 0);
        bool anySmall = false;
        for (int i = 0; i < componentCount; ++i) {
            if (static_cast<double>(pass.comps[static_cast<std::size_t>(i)].area) < threshold) {
                isSmall[static_cast<std::size_t>(i)] = 1;
                anySmall = true;
            }
        }
        if (!anySmall)
            break;

        // Build compact neighbour lists for small regions only. Each boundary pixel pair adds
        // one entry to each adjacent small region; run lengths become shared border lengths.
        std::vector<uint32_t> offsets(static_cast<std::size_t>(componentCount) + 1, 0);

        auto countPair = [&](int a, int b) {
            if (a == b)
                return;
            if (isSmall[static_cast<std::size_t>(a)])
                ++offsets[static_cast<std::size_t>(a) + 1];
            if (isSmall[static_cast<std::size_t>(b)])
                ++offsets[static_cast<std::size_t>(b) + 1];
        };

        for (int y = 0; y < height; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * width;
            for (int x = 0; x < width; ++x) {
                const int a = pass.labels[row + x];
                if (x + 1 < width)
                    countPair(a, pass.labels[row + x + 1]);
                if (y + 1 < height)
                    countPair(a, pass.labels[row + width + x]);
            }
        }
        for (int i = 0; i < componentCount; ++i)
            offsets[static_cast<std::size_t>(i) + 1] += offsets[static_cast<std::size_t>(i)];

        std::vector<int> neighbours(offsets.back());
        std::vector<uint32_t> cursor = offsets;
        auto addPair = [&](int a, int b) {
            if (a == b)
                return;
            if (isSmall[static_cast<std::size_t>(a)])
                neighbours[cursor[static_cast<std::size_t>(a)]++] = b;
            if (isSmall[static_cast<std::size_t>(b)])
                neighbours[cursor[static_cast<std::size_t>(b)]++] = a;
        };
        for (int y = 0; y < height; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * width;
            for (int x = 0; x < width; ++x) {
                const int a = pass.labels[row + x];
                if (x + 1 < width)
                    addPair(a, pass.labels[row + x + 1]);
                if (y + 1 < height)
                    addPair(a, pass.labels[row + width + x]);
            }
        }

        std::vector<int> destination(static_cast<std::size_t>(componentCount), -1);
        for (int i = 0; i < componentCount; ++i) {
            if (!isSmall[static_cast<std::size_t>(i)])
                continue;

            auto begin = neighbours.begin() + offsets[static_cast<std::size_t>(i)];
            auto end = neighbours.begin() + offsets[static_cast<std::size_t>(i) + 1];
            std::sort(begin, end);

            const double ownTone = pass.comps[static_cast<std::size_t>(i)].sumTone
                                   / static_cast<double>(pass.comps[static_cast<std::size_t>(i)].area);
            int best = -1;
            double bestDiff = std::numeric_limits<double>::infinity();
            int bestShared = 0;

            for (auto it = begin; it != end;) {
                const int neighbour = *it;
                int shared = 0;
                while (it != end && *it == neighbour) {
                    ++shared;
                    ++it;
                }
                if (neighbour == i)
                    continue;
                const auto &other = pass.comps[static_cast<std::size_t>(neighbour)];
                const double otherTone = other.sumTone / static_cast<double>(other.area);
                const double diff = std::abs(ownTone - otherTone);
                constexpr double epsilon = 1e-12;
                if (best < 0 || diff < bestDiff - epsilon
                    || (std::abs(diff - bestDiff) <= epsilon
                        && (shared > bestShared || (shared == bestShared && neighbour < best)))) {
                    best = neighbour;
                    bestDiff = diff;
                    bestShared = shared;
                }
            }
            destination[static_cast<std::size_t>(i)] = best >= 0 ? best : i;
        }

        // Every small region points at its preferred neighbour. Resolve those pointers into
        // trees; any cycle is broken at the node where it closes, which becomes a survivor.
        std::vector<uint8_t> state(static_cast<std::size_t>(componentCount), 0);
        std::vector<int> rootOf(static_cast<std::size_t>(componentCount), -1);
        std::vector<int> path;
        bool mergedAny = false;

        for (int i = 0; i < componentCount; ++i) {
            if (!isSmall[static_cast<std::size_t>(i)] || state[static_cast<std::size_t>(i)] != 0)
                continue;

            path.clear();
            int cur = i;
            while (isSmall[static_cast<std::size_t>(cur)] && state[static_cast<std::size_t>(cur)] == 0) {
                state[static_cast<std::size_t>(cur)] = 1;
                path.push_back(cur);
                cur = destination[static_cast<std::size_t>(cur)];
            }

            int root = -1;
            if (!isSmall[static_cast<std::size_t>(cur)]) {
                root = cur;
            } else if (state[static_cast<std::size_t>(cur)] == 2) {
                root = rootOf[static_cast<std::size_t>(cur)];
            } else {
                // State 1: cur is on this path, so closing the cycle here makes it the root.
                destination[static_cast<std::size_t>(cur)] = cur;
                root = cur;
            }

            for (auto it = path.rbegin(); it != path.rend(); ++it) {
                const int node = *it;
                rootOf[static_cast<std::size_t>(node)] = root;
                state[static_cast<std::size_t>(node)] = 2;
                if (node != root)
                    mergedAny = true;
            }
        }

        if (!mergedAny)
            break;

        std::vector<int> areaAggregate(static_cast<std::size_t>(componentCount), 0);
        std::vector<double> sumAggregate(static_cast<std::size_t>(componentCount), 0.0);
        std::vector<int> compRoot(static_cast<std::size_t>(componentCount), -1);

        for (int i = 0; i < componentCount; ++i) {
            const int root = isSmall[static_cast<std::size_t>(i)] ? rootOf[static_cast<std::size_t>(i)] : i;
            compRoot[static_cast<std::size_t>(i)] = root;
            areaAggregate[static_cast<std::size_t>(root)] += pass.comps[static_cast<std::size_t>(i)].area;
            sumAggregate[static_cast<std::size_t>(root)] += pass.comps[static_cast<std::size_t>(i)].sumTone;
        }

        std::vector<uint8_t> rootShade(static_cast<std::size_t>(componentCount), 0);
        for (int i = 0; i < componentCount; ++i) {
            if (areaAggregate[static_cast<std::size_t>(i)] > 0) {
                const double mean = sumAggregate[static_cast<std::size_t>(i)]
                                    / static_cast<double>(areaAggregate[static_cast<std::size_t>(i)]);
                rootShade[static_cast<std::size_t>(i)] = static_cast<uint8_t>(quantize(1.0 - mean, shadeLevels));
            }
        }
        for (std::size_t p = 0; p < count; ++p) {
            const int root = compRoot[static_cast<std::size_t>(pass.labels[p])];
            shades[p] = rootShade[static_cast<std::size_t>(root)];
        }
    }

    result.regionAt = std::move(pass.labels);
    result.regions.reserve(pass.comps.size());
    for (const ComponentStats &component : pass.comps) {
        Region region;
        region.area = component.area;
        region.meanTone = component.sumTone / static_cast<double>(component.area);
        region.shade = component.shade;
        result.regions.push_back(region);
    }
    return result;
}

Segmentation segmentImage(const GrayImage &image, const AlgorithmSettings &settings,
                          std::vector<float> *preparedTones)
{
    std::vector<float> tones = prepareTones(image, settings);
    if (preparedTones)
        *preparedTones = tones;
    return segmentTones(image.width, image.height, tones, settings.shadeLevels,
                        settings.minRegionPercent);
}

} // namespace pencil
