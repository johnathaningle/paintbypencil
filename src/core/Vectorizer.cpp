#include "core/Vectorizer.h"

#include "core/Labeler.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pencil {
namespace {

enum Direction : int {
    East = 0,
    South = 1,
    West = 2,
    North = 3,
};

struct HalfEdge {
    int from = 0;
    int to = 0;
    int region = 0;
    int twin = -1;
};

struct RawChain {
    std::vector<LatticePoint> points;
    int halfEdgeCount = 0;
};

class BoundaryContext
{
public:
    BoundaryContext(const Segmentation &segmentation)
        : m_width(segmentation.width)
        , m_height(segmentation.height)
        , m_stride(segmentation.width + 1)
        , m_labels(segmentation.regionAt)
    {
        build();
    }

    [[nodiscard]] int width() const { return m_width; }
    [[nodiscard]] int height() const { return m_height; }
    [[nodiscard]] int stride() const { return m_stride; }

    [[nodiscard]] int vertexId(int x, int y) const { return y * m_stride + x; }
    [[nodiscard]] LatticePoint pointOf(int vertex) const
    {
        return LatticePoint{vertex % m_stride, vertex / m_stride};
    }

    [[nodiscard]] int labelAt(int x, int y) const
    {
        if (x < 0 || y < 0 || x >= m_width || y >= m_height)
            return -1;
        return m_labels[static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width)
                        + static_cast<std::size_t>(x)];
    }

    // Number of boundary unit edges incident at a lattice vertex.
    [[nodiscard]] int degreeAt(int x, int y) const
    {
        const int nw = labelAt(x - 1, y - 1);
        const int ne = labelAt(x, y - 1);
        const int se = labelAt(x, y);
        const int sw = labelAt(x - 1, y);
        return (nw != ne ? 1 : 0) + (ne != se ? 1 : 0) + (se != sw ? 1 : 0) + (sw != nw ? 1 : 0);
    }

    [[nodiscard]] bool isJunctionVertex(int vertex) const
    {
        return degreeAt(vertex % m_stride, vertex / m_stride) != 2;
    }

    [[nodiscard]] int outgoingAt(int x, int y, int direction) const
    {
        switch (direction) {
        case East:
            if (x < m_width && y <= m_height)
                return m_hRight[static_cast<std::size_t>(y) * m_width + x];
            return -1;
        case South:
            if (y < m_height && x <= m_width)
                return m_vDown[static_cast<std::size_t>(y) * m_stride + x];
            return -1;
        case West:
            if (x > 0 && y <= m_height)
                return m_hLeft[static_cast<std::size_t>(y) * m_width + (x - 1)];
            return -1;
        case North:
            if (y > 0 && x <= m_width)
                return m_vUp[static_cast<std::size_t>(y - 1) * m_stride + x];
            return -1;
        default:
            return -1;
        }
    }

    [[nodiscard]] int nextHalfEdge(int h) const
    {
        const HalfEdge &edge = m_edges[static_cast<std::size_t>(h)];
        const int delta = edge.to - edge.from;
        int dir = East;
        if (delta == 1)
            dir = East;
        else if (delta == m_stride)
            dir = South;
        else if (delta == -1)
            dir = West;
        else
            dir = North;

        const LatticePoint p = pointOf(edge.to);
        const int reverse = (dir + 2) % 4;
        // Keeping the region on the left means taking the first outgoing edge clockwise
        // from the direction we came from: left turn, straight, right turn, back.
        for (int k = 1; k <= 4; ++k) {
            const int candidate = outgoingAt(p.x, p.y, (reverse + k) % 4);
            if (candidate >= 0)
                return candidate;
        }
        return -1;
    }

    [[nodiscard]] const std::vector<HalfEdge> &edges() const { return m_edges; }

    [[nodiscard]] std::vector<int> &chainId() { return m_chainId; }
    [[nodiscard]] std::vector<uint8_t> &chainForward() { return m_chainForward; }
    [[nodiscard]] std::vector<RawChain> &rawChains() { return m_rawChains; }
    [[nodiscard]] std::vector<std::vector<int>> &cycles() { return m_cycles; }

private:
    int addEdge(int from, int to, int region)
    {
        const int id = static_cast<int>(m_edges.size());
        m_edges.push_back(HalfEdge{from, to, region, -1});
        return id;
    }

    static void initialize(std::vector<int> &array, std::size_t size)
    {
        array.assign(size, -1);
    }

    void build()
    {
        const std::size_t verticalCount = static_cast<std::size_t>(m_width + 1) * m_height;
        const std::size_t horizontalCount = static_cast<std::size_t>(m_width) * (m_height + 1);
        initialize(m_vDown, verticalCount);
        initialize(m_vUp, verticalCount);
        initialize(m_hRight, horizontalCount);
        initialize(m_hLeft, horizontalCount);

        // Vertical edge at x separates the west cell (left, x-1) from the east cell (right, x).
        // Travelling down puts the east cell on the visual left; travelling up puts the west
        // cell on the visual left.
        for (int x = 0; x <= m_width; ++x) {
            for (int y = 0; y < m_height; ++y) {
                const int west = labelAt(x - 1, y);
                const int east = labelAt(x, y);
                if (west == east)
                    continue;
                const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width + 1)
                                          + static_cast<std::size_t>(x);
                int down = -1;
                int up = -1;
                if (east >= 0) {
                    down = addEdge(vertexId(x, y), vertexId(x, y + 1), east);
                    m_vDown[index] = down;
                }
                if (west >= 0) {
                    up = addEdge(vertexId(x, y + 1), vertexId(x, y), west);
                    m_vUp[index] = up;
                }
                if (down >= 0 && up >= 0) {
                    m_edges[static_cast<std::size_t>(down)].twin = up;
                    m_edges[static_cast<std::size_t>(up)].twin = down;
                }
            }
        }

        // Horizontal edge at y separates the north cell (top, y-1) from the south cell
        // (bottom, y). Travelling right puts the top cell on the visual left; travelling left
        // puts the bottom cell on the visual left.
        for (int y = 0; y <= m_height; ++y) {
            for (int x = 0; x < m_width; ++x) {
                const int top = labelAt(x, y - 1);
                const int bottom = labelAt(x, y);
                if (top == bottom)
                    continue;
                const std::size_t index = static_cast<std::size_t>(y) * static_cast<std::size_t>(m_width)
                                          + static_cast<std::size_t>(x);
                int right = -1;
                int left = -1;
                if (top >= 0) {
                    right = addEdge(vertexId(x, y), vertexId(x + 1, y), top);
                    m_hRight[index] = right;
                }
                if (bottom >= 0) {
                    left = addEdge(vertexId(x + 1, y), vertexId(x, y), bottom);
                    m_hLeft[index] = left;
                }
                if (right >= 0 && left >= 0) {
                    m_edges[static_cast<std::size_t>(right)].twin = left;
                    m_edges[static_cast<std::size_t>(left)].twin = right;
                }
            }
        }

        const int edgeCount = static_cast<int>(m_edges.size());
        m_chainId.assign(static_cast<std::size_t>(edgeCount), -1);
        m_chainForward.assign(static_cast<std::size_t>(edgeCount), 0);
        std::vector<uint8_t> seen(static_cast<std::size_t>(edgeCount), 0);

        auto createChain = [&](const std::vector<int> &cycle, int begin, int end) {
            const int first = cycle[static_cast<std::size_t>(begin)];
            if (m_chainId[static_cast<std::size_t>(first)] != -1)
                return;

            const int chainIndex = static_cast<int>(m_rawChains.size());
            RawChain chain;
            chain.halfEdgeCount = end - begin + 1;
            chain.points.reserve(static_cast<std::size_t>(chain.halfEdgeCount) + 1);
            chain.points.push_back(pointOf(m_edges[static_cast<std::size_t>(first)].from));
            for (int i = begin; i <= end; ++i) {
                const int h = cycle[static_cast<std::size_t>(i)];
                chain.points.push_back(pointOf(m_edges[static_cast<std::size_t>(h)].to));
                m_chainId[static_cast<std::size_t>(h)] = chainIndex;
                m_chainForward[static_cast<std::size_t>(h)] = 1;
                const int twin = m_edges[static_cast<std::size_t>(h)].twin;
                if (twin >= 0) {
                    m_chainId[static_cast<std::size_t>(twin)] = chainIndex;
                    m_chainForward[static_cast<std::size_t>(twin)] = 0;
                }
            }
            m_rawChains.push_back(std::move(chain));
        };

        for (int start = 0; start < edgeCount; ++start) {
            if (seen[static_cast<std::size_t>(start)])
                continue;

            std::vector<int> cycle;
            int cur = start;
            while (cur >= 0 && !seen[static_cast<std::size_t>(cur)]) {
                seen[static_cast<std::size_t>(cur)] = 1;
                cycle.push_back(cur);
                cur = nextHalfEdge(cur);
            }
            if (cycle.empty())
                continue;

            // Rotate the cycle to a junction so every chain occupies one contiguous run.
            std::size_t junctionPos = cycle.size();
            for (std::size_t i = 0; i < cycle.size(); ++i) {
                const int from = m_edges[static_cast<std::size_t>(cycle[i])].from;
                if (isJunctionVertex(from)) {
                    junctionPos = i;
                    break;
                }
            }
            if (junctionPos < cycle.size())
                std::rotate(cycle.begin(), cycle.begin() + static_cast<std::ptrdiff_t>(junctionPos), cycle.end());

            if (junctionPos == cycle.size()) {
                createChain(cycle, 0, static_cast<int>(cycle.size()) - 1);
            } else {
                int segmentStart = 0;
                for (int i = 1; i < static_cast<int>(cycle.size()); ++i) {
                    const int from = m_edges[static_cast<std::size_t>(cycle[static_cast<std::size_t>(i)])].from;
                    if (isJunctionVertex(from)) {
                        createChain(cycle, segmentStart, i - 1);
                        segmentStart = i;
                    }
                }
                createChain(cycle, segmentStart, static_cast<int>(cycle.size()) - 1);
            }
            m_cycles.push_back(std::move(cycle));
        }
    }

    int m_width = 0;
    int m_height = 0;
    int m_stride = 0;
    const std::vector<int> &m_labels;
    std::vector<HalfEdge> m_edges;
    std::vector<int> m_vDown;
    std::vector<int> m_vUp;
    std::vector<int> m_hRight;
    std::vector<int> m_hLeft;
    std::vector<int> m_chainId;
    std::vector<uint8_t> m_chainForward;
    std::vector<RawChain> m_rawChains;
    std::vector<std::vector<int>> m_cycles;
};

double pointSegmentDistanceSquared(const LatticePoint &p, const LatticePoint &a, const LatticePoint &b)
{
    const double vx = static_cast<double>(b.x - a.x);
    const double vy = static_cast<double>(b.y - a.y);
    const double wx = static_cast<double>(p.x - a.x);
    const double wy = static_cast<double>(p.y - a.y);
    const double lengthSquared = vx * vx + vy * vy;
    double t = 0.0;
    if (lengthSquared > 0.0)
        t = std::clamp((wx * vx + wy * vy) / lengthSquared, 0.0, 1.0);
    const double dx = wx - t * vx;
    const double dy = wy - t * vy;
    return dx * dx + dy * dy;
}

std::vector<LatticePoint> simplifyOpen(const std::vector<LatticePoint> &points, double tolerance)
{
    const std::size_t count = points.size();
    if (count <= 2)
        return points;

    std::vector<uint8_t> keep(count, 0);
    keep.front() = 1;
    keep.back() = 1;

    const double toleranceSquared = tolerance * tolerance;
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    stack.emplace_back(0, count - 1);

    while (!stack.empty()) {
        const auto [begin, end] = stack.back();
        stack.pop_back();
        if (end <= begin + 1)
            continue;

        double farthest = -1.0;
        std::size_t farthestIndex = begin;
        for (std::size_t i = begin + 1; i < end; ++i) {
            const double distance = pointSegmentDistanceSquared(points[i], points[begin], points[end]);
            if (distance > farthest) {
                farthest = distance;
                farthestIndex = i;
            }
        }
        if (farthest > toleranceSquared) {
            keep[farthestIndex] = 1;
            stack.emplace_back(begin, farthestIndex);
            stack.emplace_back(farthestIndex, end);
        }
    }

    std::vector<LatticePoint> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (keep[i])
            result.push_back(points[i]);
    }
    return result;
}

std::vector<LatticePoint> simplifyClosed(const std::vector<LatticePoint> &points, double tolerance)
{
    // points.front() == points.back(); pick the farthest vertex as a second anchor so the
    // loop cannot collapse onto its starting point.
    const std::size_t count = points.size();
    if (count <= 4)
        return points;

    std::size_t farthestIndex = 1;
    double farthest = -1.0;
    for (std::size_t i = 1; i + 1 < count; ++i) {
        const double dx = static_cast<double>(points[i].x - points.front().x);
        const double dy = static_cast<double>(points[i].y - points.front().y);
        const double distance = dx * dx + dy * dy;
        if (distance > farthest) {
            farthest = distance;
            farthestIndex = i;
        }
    }

    std::vector<LatticePoint> first(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(farthestIndex) + 1);
    std::vector<LatticePoint> second(points.begin() + static_cast<std::ptrdiff_t>(farthestIndex), points.end());
    std::vector<LatticePoint> a = simplifyOpen(first, tolerance);
    std::vector<LatticePoint> b = simplifyOpen(second, tolerance);

    std::vector<LatticePoint> result = std::move(a);
    result.insert(result.end(), b.begin() + 1, b.end());

    // A closed chain needs at least three distinct corners.
    std::size_t distinct = 0;
    for (std::size_t i = 0; i + 1 < result.size(); ++i)
        ++distinct;
    if (distinct < 3)
        return points;
    return result;
}

std::vector<LatticePoint> simplifyChain(const std::vector<LatticePoint> &points, double tolerance)
{
    if (points.size() <= 2)
        return points;
    if (points.front() == points.back())
        return simplifyClosed(points, tolerance);
    return simplifyOpen(points, tolerance);
}

double smoothPointSegmentDistanceSquared(const SmoothPoint &p, const SmoothPoint &a, const SmoothPoint &b)
{
    const double vx = b.x - a.x;
    const double vy = b.y - a.y;
    const double wx = p.x - a.x;
    const double wy = p.y - a.y;
    const double lengthSquared = vx * vx + vy * vy;
    double t = 0.0;
    if (lengthSquared > 0.0)
        t = std::clamp((wx * vx + wy * vy) / lengthSquared, 0.0, 1.0);
    const double dx = wx - t * vx;
    const double dy = wy - t * vy;
    return dx * dx + dy * dy;
}

std::vector<SmoothPoint> simplifyOpenSmooth(const std::vector<SmoothPoint> &points, double tolerance)
{
    const std::size_t count = points.size();
    if (count <= 2)
        return points;
    std::vector<uint8_t> keep(count, 0);
    keep.front() = 1;
    keep.back() = 1;
    const double toleranceSquared = tolerance * tolerance;
    std::vector<std::pair<std::size_t, std::size_t>> stack;
    stack.emplace_back(0, count - 1);
    while (!stack.empty()) {
        const auto [begin, end] = stack.back();
        stack.pop_back();
        if (end <= begin + 1)
            continue;
        double farthest = -1.0;
        std::size_t farthestIndex = begin;
        for (std::size_t i = begin + 1; i < end; ++i) {
            const double distance = smoothPointSegmentDistanceSquared(points[i], points[begin], points[end]);
            if (distance > farthest) {
                farthest = distance;
                farthestIndex = i;
            }
        }
        if (farthest > toleranceSquared) {
            keep[farthestIndex] = 1;
            stack.emplace_back(begin, farthestIndex);
            stack.emplace_back(farthestIndex, end);
        }
    }
    std::vector<SmoothPoint> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (keep[i])
            result.push_back(points[i]);
    }
    return result;
}

std::vector<SmoothPoint> simplifyClosedSmooth(const std::vector<SmoothPoint> &points, double tolerance)
{
    const std::size_t count = points.size();
    if (count <= 4)
        return points;
    std::size_t farthestIndex = 1;
    double farthest = -1.0;
    for (std::size_t i = 1; i + 1 < count; ++i) {
        const double dx = points[i].x - points.front().x;
        const double dy = points[i].y - points.front().y;
        const double distance = dx * dx + dy * dy;
        if (distance > farthest) {
            farthest = distance;
            farthestIndex = i;
        }
    }
    std::vector<SmoothPoint> first(points.begin(), points.begin() + static_cast<std::ptrdiff_t>(farthestIndex) + 1);
    std::vector<SmoothPoint> second(points.begin() + static_cast<std::ptrdiff_t>(farthestIndex), points.end());
    std::vector<SmoothPoint> a = simplifyOpenSmooth(first, tolerance);
    std::vector<SmoothPoint> b = simplifyOpenSmooth(second, tolerance);
    std::vector<SmoothPoint> result = std::move(a);
    result.insert(result.end(), b.begin() + 1, b.end());
    if (result.size() < 4 || !(result.front() == result.back()))
        return points;
    return result;
}

std::vector<SmoothPoint> simplifyChainSmooth(const std::vector<SmoothPoint> &points, double tolerance)
{
    if (points.size() <= 2)
        return points;
    if (points.front() == points.back())
        return simplifyClosedSmooth(points, tolerance);
    return simplifyOpenSmooth(points, tolerance);
}

// Anti-alias a dense lattice boundary with a few passes of endpoint-preserving binomial
// smoothing, then simplify the smooth curve. Shared chains use the same result for both
// neighbours, so region loops continue to meet exactly while stair-steps and pixel noise
// turn into subpixel curves. Keeping endpoints fixed preserves junction topology.
std::vector<SmoothPoint> smoothLatticeChain(const std::vector<LatticePoint> &points, double antialiasPx,
                                            double tolerance)
{
    if (points.size() < 3 || antialiasPx <= 0.0) {
        std::vector<SmoothPoint> direct;
        direct.reserve(points.size());
        for (const LatticePoint &p : points)
            direct.push_back(SmoothPoint{static_cast<double>(p.x), static_cast<double>(p.y)});
        return direct;
    }
    const bool closed = points.front() == points.back();
    std::vector<SmoothPoint> current(points.size());
    for (std::size_t i = 0; i < points.size(); ++i)
        current[i] = SmoothPoint{static_cast<double>(points[i].x), static_cast<double>(points[i].y)};
    std::vector<SmoothPoint> next(points.size());
    const int iterations = std::clamp(static_cast<int>(std::lround(antialiasPx * 3.0)), 1, 8);
    for (int iteration = 0; iteration < iterations; ++iteration) {
        if (closed) {
            const std::size_t unique = points.size() - 1;
            for (std::size_t i = 0; i < unique; ++i) {
                const SmoothPoint &prev = current[(i + unique - 1) % unique];
                const SmoothPoint &self = current[i];
                const SmoothPoint &nxt = current[(i + 1) % unique];
                next[i].x = 0.25 * prev.x + 0.5 * self.x + 0.25 * nxt.x;
                next[i].y = 0.25 * prev.y + 0.5 * self.y + 0.25 * nxt.y;
            }
            next[unique] = next[0];
        } else {
            next.front() = current.front();
            next.back() = current.back();
            for (std::size_t i = 1; i + 1 < points.size(); ++i) {
                next[i].x = 0.25 * current[i - 1].x + 0.5 * current[i].x + 0.25 * current[i + 1].x;
                next[i].y = 0.25 * current[i - 1].y + 0.5 * current[i].y + 0.25 * current[i + 1].y;
            }
        }
        current.swap(next);
    }
    return simplifyChainSmooth(current, tolerance);
}

struct Segment {
    LatticePoint a;
    LatticePoint b;
    int chain = 0;
    int fromVertex = 0;
    int toVertex = 0;
};

int64_t cross(const LatticePoint &a, const LatticePoint &b, const LatticePoint &c)
{
    return static_cast<int64_t>(b.x - a.x) * static_cast<int64_t>(c.y - a.y)
           - static_cast<int64_t>(b.y - a.y) * static_cast<int64_t>(c.x - a.x);
}

bool onSegment(const LatticePoint &a, const LatticePoint &b, const LatticePoint &p)
{
    return cross(a, b, p) == 0
           && p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x)
           && p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
}

bool segmentsIntersect(const LatticePoint &a, const LatticePoint &b, const LatticePoint &c,
                       const LatticePoint &d)
{
    const int64_t c1 = cross(a, b, c);
    const int64_t c2 = cross(a, b, d);
    const int64_t c3 = cross(c, d, a);
    const int64_t c4 = cross(c, d, b);
    if (((c1 > 0 && c2 < 0) || (c1 < 0 && c2 > 0)) && ((c3 > 0 && c4 < 0) || (c3 < 0 && c4 > 0)))
        return true;
    if (c1 == 0 && onSegment(a, b, c))
        return true;
    if (c2 == 0 && onSegment(a, b, d))
        return true;
    if (c3 == 0 && onSegment(c, d, a))
        return true;
    if (c4 == 0 && onSegment(c, d, b))
        return true;
    return false;
}

bool segmentsConflict(const Segment &x, const Segment &y, const BoundaryContext &context)
{
    // Segment references the same chain only at shared endpoints (chains are simple); different
    // chains may meet only at a junction vertex.
    const auto allowedMeeting = [&](int vertex) {
        return x.chain == y.chain || context.isJunctionVertex(vertex);
    };

    if (cross(x.a, x.b, y.a) == 0 && cross(x.a, x.b, y.b) == 0) {
        const bool useX = std::abs(x.b.x - x.a.x) >= std::abs(x.b.y - x.a.y);
        const auto coord = [useX](const LatticePoint &p) { return useX ? p.x : p.y; };
        const int xLo = std::min(coord(x.a), coord(x.b));
        const int xHi = std::max(coord(x.a), coord(x.b));
        const int yLo = std::min(coord(y.a), coord(y.b));
        const int yHi = std::max(coord(y.a), coord(y.b));
        const int overlapLo = std::max(xLo, yLo);
        const int overlapHi = std::min(xHi, yHi);
        if (overlapLo > overlapHi)
            return false;
        if (overlapLo < overlapHi)
            return true; // positive-length collinear overlap

        // Touching at one collinear point.
        int shared = -1;
        if (x.fromVertex == y.fromVertex || x.fromVertex == y.toVertex)
            shared = x.fromVertex;
        else if (x.toVertex == y.fromVertex || x.toVertex == y.toVertex)
            shared = x.toVertex;
        return shared < 0 || !allowedMeeting(shared);
    }

    int shared = -1;
    if (x.fromVertex == y.fromVertex || x.fromVertex == y.toVertex)
        shared = x.fromVertex;
    else if (x.toVertex == y.fromVertex || x.toVertex == y.toVertex)
        shared = x.toVertex;

    if (shared >= 0) {
        // Two non-collinear straight segments sharing an endpoint cannot intersect elsewhere.
        return !allowedMeeting(shared);
    }
    return segmentsIntersect(x.a, x.b, y.a, y.b);
}

bool validateTopology(const std::vector<BoundaryChain> &chains, const BoundaryContext &context)
{
    const int width = context.width();
    const int height = context.height();
    const int stride = context.stride();

    std::vector<Segment> segments;
    for (int chainIndex = 0; chainIndex < static_cast<int>(chains.size()); ++chainIndex) {
        const auto &points = chains[static_cast<std::size_t>(chainIndex)].points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const LatticePoint a = points[i];
            const LatticePoint b = points[i + 1];
            if (a == b)
                return false;
            segments.push_back(Segment{a, b, chainIndex, a.y * stride + a.x, b.y * stride + b.x});
        }
    }
    if (segments.empty())
        return true;

    constexpr int cell = 32;
    const int cols = width / cell + 1;
    const int rows = height / cell + 1;
    std::vector<std::vector<int>> buckets(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows));

    for (int i = 0; i < static_cast<int>(segments.size()); ++i) {
        const Segment &s = segments[static_cast<std::size_t>(i)];
        const int x0 = std::min(s.a.x, s.b.x) / cell;
        const int x1 = std::max(s.a.x, s.b.x) / cell;
        const int y0 = std::min(s.a.y, s.b.y) / cell;
        const int y1 = std::max(s.a.y, s.b.y) / cell;
        for (int cy = y0; cy <= y1; ++cy) {
            for (int cx = x0; cx <= x1; ++cx)
                buckets[static_cast<std::size_t>(cy) * static_cast<std::size_t>(cols)
                        + static_cast<std::size_t>(cx)].push_back(i);
        }
    }

    std::unordered_set<uint64_t> tested;
    for (const std::vector<int> &bucket : buckets) {
        for (std::size_t i = 0; i < bucket.size(); ++i) {
            for (std::size_t j = i + 1; j < bucket.size(); ++j) {
                const uint32_t a = static_cast<uint32_t>(std::min(bucket[i], bucket[j]));
                const uint32_t b = static_cast<uint32_t>(std::max(bucket[i], bucket[j]));
                const uint64_t key = (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
                if (!tested.insert(key).second)
                    continue;
                const Segment &x = segments[static_cast<std::size_t>(a)];
                const Segment &y = segments[static_cast<std::size_t>(b)];
                const int xLo1 = std::min(x.a.x, x.b.x);
                const int xHi1 = std::max(x.a.x, x.b.x);
                const int xLo2 = std::min(y.a.x, y.b.x);
                const int xHi2 = std::max(y.a.x, y.b.x);
                if (xHi1 < xLo2 || xHi2 < xLo1)
                    continue;
                const int yLo1 = std::min(x.a.y, x.b.y);
                const int yHi1 = std::max(x.a.y, x.b.y);
                const int yLo2 = std::min(y.a.y, y.b.y);
                const int yHi2 = std::max(y.a.y, y.b.y);
                if (yHi1 < yLo2 || yHi2 < yLo1)
                    continue;
                if (segmentsConflict(x, y, context))
                    return false;
            }
        }
    }
    return true;
}

} // namespace

VectorDocument vectorizeSegmentation(const Segmentation &segmentation, double tolerancePx,
                                     double antialiasPx)
{
    VectorDocument doc;
    if (segmentation.width <= 0 || segmentation.height <= 0 || segmentation.regions.empty())
        return doc;

    doc.width = segmentation.width;
    doc.height = segmentation.height;
    doc.shadeLevels = segmentation.shadeLevels;
    doc.regions.resize(segmentation.regions.size());
    for (std::size_t i = 0; i < segmentation.regions.size(); ++i) {
        doc.regions[i].shade = segmentation.regions[i].shade;
        doc.regions[i].area = segmentation.regions[i].area;
        doc.regions[i].meanTone = segmentation.regions[i].meanTone;
        doc.regions[i].detail = segmentation.regions[i].detail;
    }

    // Shared boundary lengths between adjacent regions, used for local tone adaptation.
    doc.adjacency.resize(doc.regions.size());
    if (segmentation.regionAt.size() >= static_cast<std::size_t>(segmentation.width)
                                          * static_cast<std::size_t>(segmentation.height)
        && segmentation.width > 0 && segmentation.height > 0) {
        std::vector<std::map<int, int>> maps(doc.regions.size());
        const int width = segmentation.width;
        const int height = segmentation.height;
        const auto add = [&](int a, int b) {
            if (a == b || a < 0 || b < 0 || a >= static_cast<int>(maps.size())
                || b >= static_cast<int>(maps.size()))
                return;
            ++maps[static_cast<std::size_t>(a)][b];
            ++maps[static_cast<std::size_t>(b)][a];
        };
        for (int y = 0; y < height; ++y) {
            const std::size_t row = static_cast<std::size_t>(y) * static_cast<std::size_t>(width);
            for (int x = 0; x < width; ++x) {
                const int a = segmentation.regionAt[row + static_cast<std::size_t>(x)];
                if (x + 1 < width)
                    add(a, segmentation.regionAt[row + static_cast<std::size_t>(x + 1)]);
                if (y + 1 < height)
                    add(a, segmentation.regionAt[row + static_cast<std::size_t>(x) + static_cast<std::size_t>(width)]);
            }
        }
        for (std::size_t i = 0; i < maps.size(); ++i) {
            doc.adjacency[i].reserve(maps[i].size());
            for (const auto &[neighbour, shared] : maps[i])
                doc.adjacency[i].emplace_back(neighbour, shared);
        }
    }

    BoundaryContext context(segmentation);
    const std::vector<RawChain> &raw = context.rawChains();

    std::vector<BoundaryChain> rawChains(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i)
        rawChains[i].points = raw[i].points;

    const double requested = std::max(0.0, tolerancePx);
    double tryTolerance = std::min(requested, 64.0);
    std::vector<BoundaryChain> finalChains = rawChains;
    double usedTolerance = 0.0;
    bool accepted = false;

    for (int attempt = 0; attempt < 16; ++attempt) {
        std::vector<BoundaryChain> candidate(rawChains.size());
        for (std::size_t i = 0; i < rawChains.size(); ++i)
            candidate[i].points = simplifyChain(rawChains[i].points, tryTolerance);

        if (validateTopology(candidate, context)) {
            finalChains = std::move(candidate);
            usedTolerance = tryTolerance;
            accepted = true;
            break;
        }
        if (tryTolerance <= 0.0)
            break;
        tryTolerance *= 0.5;
        if (tryTolerance < 0.125)
            tryTolerance = 0.0;
    }
    if (!accepted)
        usedTolerance = 0.0;

    const double requestedAntialias = std::max(0.0, antialiasPx);
    const bool smoothEnabled = requestedAntialias > 0.0;
    std::vector<std::vector<SmoothPoint>> smoothChains;
    if (smoothEnabled) {
        smoothChains.resize(rawChains.size());
        for (std::size_t i = 0; i < rawChains.size(); ++i)
            smoothChains[i] = smoothLatticeChain(rawChains[i].points, requestedAntialias, usedTolerance);
    }

    doc.chains = finalChains;
    doc.usedTolerancePx = usedTolerance;
    doc.antialiasPx = smoothEnabled ? requestedAntialias : 0.0;
    if (smoothEnabled) {
        for (std::size_t i = 0; i < doc.chains.size() && i < smoothChains.size(); ++i)
            doc.chains[i].smoothPoints = smoothChains[i];
    }

    const auto &edges = context.edges();
    const auto &chainId = context.chainId();
    const auto &chainForward = context.chainForward();
    const auto &cycles = context.cycles();
    const std::size_t halfEdgeCount = edges.size();
    const std::size_t rawChainCount = raw.size();
    std::vector<int> chainUnitLength(rawChainCount, 0);
    for (std::size_t i = 0; i < rawChainCount; ++i)
        chainUnitLength[i] = raw[i].halfEdgeCount;

    // Assemble each region's loops (outer boundaries and holes) from the simplified chains.
    for (const std::vector<int> &cycle : cycles) {
        if (cycle.empty())
            continue;
        const int region = edges[static_cast<std::size_t>(cycle[0])].region;
        if (region < 0 || region >= static_cast<int>(doc.regions.size()))
            continue;

        std::vector<LatticePoint> loop;
        std::vector<SmoothPoint> smoothLoop;
        std::size_t position = 0;
        bool valid = true;
        while (position < cycle.size()) {
            const int h = cycle[position];
            if (h < 0 || static_cast<std::size_t>(h) >= halfEdgeCount) {
                valid = false;
                break;
            }
            const int cid = chainId[static_cast<std::size_t>(h)];
            if (cid < 0 || cid >= static_cast<int>(rawChainCount)) {
                valid = false;
                break;
            }
            const int length = chainUnitLength[static_cast<std::size_t>(cid)];
            if (length <= 0 || position + static_cast<std::size_t>(length) > cycle.size()) {
                valid = false;
                break;
            }
            const std::vector<LatticePoint> &chainPoints = finalChains[static_cast<std::size_t>(cid)].points;
            if (chainForward[static_cast<std::size_t>(h)]) {
                const std::size_t offset = loop.empty() ? 0 : 1;
                loop.insert(loop.end(), chainPoints.begin() + static_cast<std::ptrdiff_t>(offset),
                            chainPoints.end());
                if (smoothEnabled) {
                    const std::vector<SmoothPoint> &curve = smoothChains[static_cast<std::size_t>(cid)];
                    const std::size_t smoothOffset = smoothLoop.empty() ? 0 : 1;
                    if (curve.size() <= smoothOffset) {
                        valid = false;
                        break;
                    }
                    smoothLoop.insert(smoothLoop.end(), curve.begin() + static_cast<std::ptrdiff_t>(smoothOffset),
                                      curve.end());
                }
            } else {
                if (chainPoints.empty()) {
                    valid = false;
                    break;
                }
                // In reverse, the face traverses chainPoints.back() ... chainPoints.front().
                // When a loop is already in progress, its first point is the endpoint we are
                // already standing on, so skip it and append the rest down to index 0.
                const std::size_t skip = loop.empty() ? 0 : 1;
                if (chainPoints.size() <= skip) {
                    valid = false;
                    break;
                }
                const std::size_t firstIndex = chainPoints.size() - 1 - skip;
                for (std::size_t i = firstIndex + 1; i > 0; --i)
                    loop.push_back(chainPoints[i - 1]);
                if (smoothEnabled) {
                    const std::vector<SmoothPoint> &curve = smoothChains[static_cast<std::size_t>(cid)];
                    const std::size_t smoothSkip = smoothLoop.empty() ? 0 : 1;
                    if (curve.size() <= smoothSkip) {
                        valid = false;
                        break;
                    }
                    const std::size_t smoothFirst = curve.size() - 1 - smoothSkip;
                    for (std::size_t i = smoothFirst + 1; i > 0; --i)
                        smoothLoop.push_back(curve[i - 1]);
                }
            }
            position += static_cast<std::size_t>(length);
        }
        if (valid && loop.size() >= 4 && loop.front() == loop.back()) {
            doc.regions[static_cast<std::size_t>(region)].loops.push_back(std::move(loop));
            if (smoothEnabled && smoothLoop.size() >= 4 && smoothLoop.front() == smoothLoop.back())
                doc.regions[static_cast<std::size_t>(region)].smoothLoops.push_back(std::move(smoothLoop));
        }
    }

    doc.labels = placeLabels(segmentation, doc);
    return doc;
}

} // namespace pencil
