// SPDX-License-Identifier: GPL-3.0-or-later
// ViceHook drawPoly: normalized screen coordinates, closed path, even-odd fill.
// No graphics dependency, heap storage, pixel-height loop or user-size recursion.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace shvi::canvas_polygon {
struct Point { float x, y; };
inline constexpr int limit = 64;

inline bool valid(const float* xy, int count) noexcept {
    if (!xy || count < 3 || count > limit) return false;
    for (int i = 0; i < count * 2; ++i)
        if (!(std::abs(xy[i]) <= 1.e6f)) return false;
    return true;
}

namespace detail {
inline bool same(Point a, Point b) noexcept { return a.x == b.x && a.y == b.y; }
inline double turn(Point a, Point b, Point c) noexcept {
    return (double(b.x) - a.x) * (double(c.y) - a.y) -
           (double(b.y) - a.y) * (double(c.x) - a.x);
}
inline bool opposite(double a, double b) noexcept {
    return (a < 0 && b > 0) || (a > 0 && b < 0);
}
inline bool overlaps(float a, float b, float c, float d) noexcept {
    return (std::min)(a,b) <= (std::max)(c,d) && (std::min)(c,d) <= (std::max)(a,b);
}
inline bool touches(Point a, Point b, Point c, Point d) noexcept {
    if (!overlaps(a.x,b.x,c.x,d.x) || !overlaps(a.y,b.y,c.y,d.y)) return false;
    const auto ac = turn(a,b,c), ad = turn(a,b,d), ca = turn(c,d,a), cb = turn(c,d,b);
    return (!ac || !ad || opposite(ac,ad)) && (!ca || !cb || opposite(ca,cb));
}

// Remove consecutive duplicates and straight continuations. Retraced segments
// must survive: two traversals of any section cancel in the parity sweep.
inline int prepare(const float* xy, int count, Point* p) noexcept {
    int n = 0;
    for (int i = 0; i < count; ++i) {
        const Point next{xy[2*i],xy[2*i+1]};
        if (!n || !same(next,p[n-1])) p[n++] = next;
    }
    if (n > 1 && same(p[0],p[n-1])) --n;
    for (int i = 0; n >= 3 && i < n;) {
        const auto a = p[(i+n-1)%n], b = p[i], c = p[(i+1)%n];
        if (turn(a,b,c) == 0 && overlaps(a.x,c.x,b.x,b.x) && overlaps(a.y,c.y,b.y,b.y)) {
            --n;
            for (int j = i; j < n; ++j) p[j] = p[j+1];
            i = 0;
        } else ++i;
    }
    return n;
}

inline bool simple(Point* p, int n) noexcept {
    double area = 0;
    for (int i = 0; i < n; ++i) {
        const int next = (i+1)%n;
        if (turn(p[(i+n-1)%n],p[i],p[next]) == 0) return false;
        area += turn(p[0],p[i],p[next]);
        for (int j = i+2; j < n; ++j) {
            const int end = (j+1)%n;
            if (end != i && touches(p[i],p[next],p[j],p[end])) return false;
        }
    }
    // Positive area is clockwise in screen space. ImGui's AA fringe needs it.
    if (area < 0) std::reverse(p+1,p+n);
    return area != 0;
}

// All non-horizontal segments use the same lower-y to higher-y orientation.
struct Edge {
    Point a,b;
    double at(double y) const noexcept {
        if (y <= a.y) return a.x;
        if (y >= b.y) return b.x;
        return (double(a.x) * (double(b.y)-y) + double(b.x) * (y-double(a.y))) /
               (double(b.y)-a.y);
    }
};

template<class Triangle>
void strip(const Edge& l, const Edge& r, double top, double bottom, Triangle& emit) {
    const float y0 = float(top), y1 = float(bottom);
    if (!(y1 > y0)) return;
    auto span = [&](double y, float& a, float& b) {
        a = float(std::clamp(l.at(y),0.,1.));
        b = float(std::clamp(r.at(y),0.,1.));
        // Rounding at a shared vertex may leave a second, degenerate
        // triangle near x=0. Collapse spans within four ULPs at unit scale.
        if (double(b)-a <= 4*std::numeric_limits<double>::epsilon()) a = b = .5f*(a+b);
    };
    float x0,x1,x2,x3;
    span(top,x0,x1);
    span(bottom,x2,x3);
    if (x1 > x0) emit(Point{x0,y0},Point{x1,y0},Point{x3,y1});
    if (x3 > x2) emit(Point{x0,y0},Point{x3,y1},Point{x2,y1});
}

// Between consecutive vertex, edge-crossing and viewport-crossing heights,
// every inside interval is bounded by two fixed lines. Walk their order at
// the midpoint; identical and overlapping segments toggle parity twice.
// Emit a strip only when its boundary pair changes, not once per event.
template<class Triangle>
void sweep(const Point* p, int n, Triangle& emit) {
    constexpr int left = limit, right = limit+1;
    constexpr int maxCuts = 2 + limit + 2*limit + limit*(limit-1)/2;
    double cuts[maxCuts];
    cuts[0] = 0; cuts[1] = 1;
    int used = 2, count = 0;
    Edge edges[limit+2];
    edges[left] = {{0,0},{0,1}};
    edges[right] = {{1,0},{1,1}};
    for (int i = 0; i < n; ++i) {
        Point a = p[i], b = p[(i+1)%n];
        if (a.y > 0 && a.y < 1) cuts[used++] = a.y;
        if (a.y > b.y) std::swap(a,b);
        if (a.y == b.y || a.y >= 1 || b.y <= 0) continue;
        edges[count++] = {a,b};
    }
    if (count < 2) return;
    auto split = [&](const Edge& a, const Edge& b) {
        const double lo = (std::max)({0.,double(a.a.y),double(b.a.y)});
        const double hi = (std::min)({1.,double(a.b.y),double(b.b.y)});
        if (!(lo < hi)) return;
        const double d0 = a.at(lo)-b.at(lo), d1 = a.at(hi)-b.at(hi);
        if (opposite(d0,d1)) cuts[used++] = lo + (hi-lo)*(d0/(d0-d1));
    };
    for (int i = 0; i < count; ++i) {
        split(edges[i],edges[left]);
        split(edges[i],edges[right]);
        for (int j = 0; j < i; ++j) split(edges[i],edges[j]);
    }
    std::sort(cuts,cuts+used);
    used = int(std::unique(cuts,cuts+used)-cuts);

    struct Crossing { int id; double x; };
    Crossing order[limit];
    for (int i = 0; i < count; ++i) order[i].id = i;
    struct Run { int other = -1; double since = 0; };
    Run active[limit+1];
    for (int k = 0; k < used; ++k) {
        int end[limit+1];
        std::fill_n(end,limit+1,-1);
        if (k+1 < used) {
            const double y = (cuts[k]+cuts[k+1])*.5;
            int live = 0;
            // Adjacent bands typically differ by just one swap. Stable
            // insertion sorting reuses the previous band's ordering.
            for (int i = 0; i < count; ++i) {
                const int id = order[i].id;
                const auto& edge = edges[id];
                double x = (std::numeric_limits<double>::max)();
                if (edge.a.y <= y && y < edge.b.y) { x = edge.at(y); ++live; }
                int j = i;
                while (j && order[j-1].x > x) { order[j] = order[j-1]; --j; }
                order[j] = {id,x};
            }
            for (int i = 0; i+1 < live; i += 2) {
                const auto& a = order[i];
                const auto& b = order[i+1];
                if (a.x >= 1 || b.x <= 0 || !(a.x < b.x)) continue;
                end[a.x <= 0 ? left : a.id] = b.x >= 1 ? right : b.id;
            }
        }
        for (int i = 0; i <= limit; ++i) {
            auto& run = active[i];
            if (run.other == end[i]) continue;
            if (run.other >= 0) strip(edges[i],edges[run.other],run.since,cuts[k],emit);
            run = {end[i],cuts[k]};
        }
    }
}
} // namespace detail

// Both callbacks are synchronous. Simple receives clockwise vertex data for
// the existing antialiased fill. Triangle receives non-overlapping pieces in
// the unit viewport; draw them without antialiasing their internal edges.
// A valid, completely cancelled or degenerate path can emit no geometry.
template<class Simple, class Triangle>
bool fill(const float* xy, int count, Simple&& simple, Triangle&& triangle) {
    if (!valid(xy,count)) return false;
    Point points[limit];
    const int n = detail::prepare(xy,count,points);
    if (n < 3) return true;
    if (detail::simple(points,n)) simple(static_cast<const Point*>(points), n);
    else detail::sweep(points,n,triangle);
    return true;
}
} // namespace shvi::canvas_polygon
