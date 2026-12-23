// A coarse 2D bucket grid for range queries (speed-up, 2026-12-21). Build it once per step from a list of points.
#pragma once
#include "sf/math.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace sf {

// Speed-up (2026-12-21): a coarse grid of one side's sensors, so each target only looks at sensors that could reach it.
// A query returns every point within R on each axis (a superset of the exact range check, which the caller still
// runs), cell by cell, so callers whose answer depends on visiting order must sort what it returns.
struct SensorGrid {
    double cell = 80, x0 = 0, y0 = 0;   // km
    int nx = 0, ny = 0; size_t n = 0;
    std::vector<int> start, idx;   // bucketed indices: cell c holds idx[start[c] .. start[c+1])
    std::vector<int> cellOf;
    template <class F> void build(size_t count, F posOf) {
        n = count; if (!n) { nx = ny = 0; return; }
        double x1 = -1e300, y1 = -1e300; x0 = y0 = 1e300;
        for (size_t i = 0; i < n; ++i) { Vec2 p = posOf(i); x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
        cell = 80;
        while ((x1 - x0) / cell * ((y1 - y0) / cell) > 4096) cell *= 2;   // keep the table small when the map is wide
        nx = int((x1 - x0) / cell) + 1; ny = int((y1 - y0) / cell) + 1;
        start.assign(size_t(nx * ny + 1), 0); cellOf.resize(n); idx.resize(n);
        for (size_t i = 0; i < n; ++i) { Vec2 p = posOf(i);
            int cx = std::min(nx - 1, int((p.x - x0) / cell)), cy = std::min(ny - 1, int((p.y - y0) / cell));
            cellOf[i] = cy * nx + cx; ++start[size_t(cellOf[i]) + 1]; }
        for (size_t c = 1; c < start.size(); ++c) start[c] += start[c - 1];
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (size_t i = 0; i < n; ++i) idx[size_t(fill[size_t(cellOf[i])]++)] = int(i);
    }
    // indices of points that may lie within R of p on each axis (a superset of the exact check, which still runs)
    void query(Vec2 p, double R, std::vector<int>& out) const {
        out.clear(); if (!n) return;
        if (!(R < 1e12)) { for (size_t i = 0; i < n; ++i) out.push_back(int(i)); return; }   // no useful bound
        R = R * (1 + 1e-6) + 1e-6;
        double fx0 = (p.x - R - x0) / cell, fx1 = (p.x + R - x0) / cell, fy0 = (p.y - R - y0) / cell, fy1 = (p.y + R - y0) / cell;
        if (!(fx1 >= 0 && fy1 >= 0 && fx0 < nx && fy0 < ny)) return;   // the box misses every point
        int cx0 = int(std::floor(std::max(fx0, 0.0))), cx1 = std::min(nx - 1, int(std::floor(std::min(fx1, double(nx)))));
        int cy0 = int(std::floor(std::max(fy0, 0.0))), cy1 = std::min(ny - 1, int(std::floor(std::min(fy1, double(ny)))));
        for (int cy = cy0; cy <= cy1; ++cy)
            for (int c = cy * nx + cx0, ce = cy * nx + cx1; c <= ce; ++c)
                for (int k = start[size_t(c)]; k < start[size_t(c) + 1]; ++k) out.push_back(idx[size_t(k)]);
    }
};

}  // namespace sf
