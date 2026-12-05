// Coastr core engine. Mirrors the Python reference implementation step by step.
// Pipeline: picture -> ink field -> fit to plate -> resampled field -> marching squares loops ->
// simplify / clean / nudge -> contour tree -> watertight mesh (plate + relief + optional handle) -> export.

#include "coastr.h"
#include "earcut.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using coastr::Earcut;
using coastr::Vec2;

namespace {

typedef std::vector<Vec2> Loop;

const double kPi = 3.14159265358979323846;
const double kMinRimMM = 0.5;    // smallest distance between artwork and plate edge
const double kJitterMM = 2e-4;   // vertex nudge that removes exact coordinate ties
const double kMaxGridSide = 2600.0;

// ------------------------------------------------------------------------------------------------
// Shapes
// ------------------------------------------------------------------------------------------------
struct Dims {
    int kind;  // 0 circle, 1 rectangle (optionally rounded), 2 hexagon
    double R, hw, hh, r, a;
};

const double kHexN[3][2] = {{0.8660254037844387, 0.5}, {0.0, 1.0}, {-0.8660254037844387, 0.5}};

Dims shapeDims(const CoastrParams& p, double inset) {
    Dims d;
    d.kind = 0;
    d.R = d.hw = d.hh = d.r = d.a = 0.0;
    switch (p.shape) {
        case 0:
            d.kind = 0;
            d.R = p.width / 2.0 - inset;
            break;
        case 1:
            d.kind = 1;
            d.hw = d.hh = p.width / 2.0 - inset;
            d.r = 0.0;
            break;
        case 2: {
            d.kind = 1;
            d.hw = d.hh = p.width / 2.0 - inset;
            double r = std::min(p.corner_radius, p.width / 2.0) - inset;
            d.r = r > 0.0 ? r : 0.0;
            break;
        }
        case 3:
            d.kind = 1;
            d.hw = p.width / 2.0 - inset;
            d.hh = p.height / 2.0 - inset;
            d.r = 0.0;
            break;
        default:
            d.kind = 2;
            d.a = p.width / 2.0 - inset;
            break;
    }
    return d;
}

bool dimsValid(const Dims& d) {
    if (d.kind == 0) return d.R > 0.0;
    if (d.kind == 2) return d.a > 0.0;
    return d.hw > 0.0 && d.hh > 0.0;
}

bool insideDims(const Dims& d, double x, double y) {
    if (d.kind == 0) return std::sqrt(x * x + y * y) <= d.R;
    if (d.kind == 2) {
        double m = 0.0;
        for (int i = 0; i < 3; i++) m = std::max(m, std::fabs(x * kHexN[i][0] + y * kHexN[i][1]));
        return m <= d.a;
    }
    if (d.r <= 1e-6) return std::fabs(x) <= d.hw && std::fabs(y) <= d.hh;
    double qx = std::fabs(x) - (d.hw - d.r);
    double qy = std::fabs(y) - (d.hh - d.r);
    double dist = std::sqrt(std::max(qx, 0.0) * std::max(qx, 0.0) + std::max(qy, 0.0) * std::max(qy, 0.0)) +
                  std::min(std::max(qx, qy), 0.0) - d.r;
    return dist <= 0.0;
}

// gauge(v) <= 1  <=>  v inside the shape (rounded squares use their bounding rectangle)
double gaugeDims(const Dims& d, double vx, double vy) {
    if (d.kind == 0) return std::sqrt(vx * vx + vy * vy) / d.R;
    if (d.kind == 2) {
        double m = 0.0;
        for (int i = 0; i < 3; i++) m = std::max(m, std::fabs(vx * kHexN[i][0] + vy * kHexN[i][1]));
        return m / d.a;
    }
    return std::max(std::fabs(vx) / d.hw, std::fabs(vy) / d.hh);
}

Loop footprintPolygon(const CoastrParams& p, double inset = 0.0) {
    Dims d = shapeDims(p, inset);
    Loop pts;
    if (d.kind == 0) {
        const int n = 720;
        for (int k = 0; k < n; k++) {
            double a = 2.0 * kPi * k / n;
            Vec2 v = {d.R * std::cos(a), d.R * std::sin(a)};
            pts.push_back(v);
        }
        return pts;
    }
    if (d.kind == 2) {
        double R = d.a / std::cos(30.0 * kPi / 180.0);
        for (int k = 0; k < 6; k++) {
            double a = 60.0 * k * kPi / 180.0;
            Vec2 v = {R * std::cos(a), R * std::sin(a)};
            pts.push_back(v);
        }
        return pts;
    }
    if (d.r <= 1e-6) {
        Vec2 a = {-d.hw, -d.hh}, b = {d.hw, -d.hh}, c = {d.hw, d.hh}, e = {-d.hw, d.hh};
        pts.push_back(a);
        pts.push_back(b);
        pts.push_back(c);
        pts.push_back(e);
        return pts;
    }
    const int seg = 32;
    const double cx[4] = {d.hw - d.r, d.hw - d.r, -d.hw + d.r, -d.hw + d.r};
    const double cy[4] = {-d.hh + d.r, d.hh - d.r, d.hh - d.r, -d.hh + d.r};
    const double a0[4] = {-90.0, 0.0, 90.0, 180.0};
    for (int q = 0; q < 4; q++) {
        for (int k = 0; k <= seg; k++) {
            double a = (a0[q] + 90.0 * k / seg) * kPi / 180.0;
            Vec2 v = {cx[q] + d.r * std::cos(a), cy[q] + d.r * std::sin(a)};
            pts.push_back(v);
        }
    }
    return pts;
}

Loop circlePoints(double r, int n) {
    Loop pts;
    for (int k = 0; k < n; k++) {
        double a = 2.0 * kPi * k / n;
        Vec2 v = {r * std::cos(a), r * std::sin(a)};
        pts.push_back(v);
    }
    return pts;
}

// ------------------------------------------------------------------------------------------------
// Fit and field
// ------------------------------------------------------------------------------------------------
struct Fit {
    double scale;  // mm per source pixel
    double ccol;
    double crow;
    double marginEff;
    bool ok;
};

Fit computeFit(const float* ink, int w, int h, const CoastrParams& p) {
    Fit f;
    f.scale = 1.0;
    f.ccol = w / 2.0;
    f.crow = h / 2.0;
    f.marginEff = std::max(std::max(p.margin, kMinRimMM), p.nozzle);
    f.ok = false;
    const float thr = static_cast<float>(p.threshold);
    int minR = h, maxR = -1, minC = w, maxC = -1;
    for (int r = 0; r < h; r++) {
        const float* row = ink + static_cast<size_t>(r) * w;
        for (int c = 0; c < w; c++) {
            if (row[c] > thr) {
                if (r < minR) minR = r;
                if (r > maxR) maxR = r;
                if (c < minC) minC = c;
                if (c > maxC) maxC = c;
            }
        }
    }
    if (maxR < 0) return f;
    f.crow = (minR + maxR) / 2.0;
    f.ccol = (minC + maxC) / 2.0;
    Dims d = shapeDims(p, f.marginEff);
    if (!dimsValid(d)) return f;
    double gmax = 0.0;
    for (int r = minR; r <= maxR; r++) {
        const float* row = ink + static_cast<size_t>(r) * w;
        double vy = -(r - f.crow);
        for (int c = minC; c <= maxC; c++) {
            if (row[c] > thr) {
                double g = gaugeDims(d, c - f.ccol, vy);
                if (g > gmax) gmax = g;
            }
        }
    }
    if (gmax <= 0.0) return f;
    f.scale = 1.0 / gmax;
    f.ok = true;
    return f;
}

// True when artwork (shifted by the offset) lies outside the margin shape and will be cut off.
bool artworkClipped(const float* ink, int w, int h, const CoastrParams& p, const Fit& fit, double ox, double oy) {
    // allow about one source pixel of slack: the cut line sits up to a pixel beyond the pixel centre
    Dims d = shapeDims(p, fit.marginEff - (1.5 * fit.scale + 0.02));
    if (!dimsValid(d)) return true;
    const float thr = static_cast<float>(p.threshold);
    const double sign = p.mirror ? -1.0 : 1.0;
    for (int r = 0; r < h; r++) {
        const float* row = ink + static_cast<size_t>(r) * w;
        double Y = oy - (r - fit.crow) * fit.scale;
        for (int c = 0; c < w; c++) {
            if (row[c] > thr) {
                double X = ox + sign * (c - fit.ccol) * fit.scale;
                if (!insideDims(d, X, Y)) return true;
            }
        }
    }
    return false;
}

inline double bilinear(const float* img, int w, int h, double col, double row) {
    if (col < -1.0 || col > static_cast<double>(w) || row < -1.0 || row > static_cast<double>(h)) return 0.0;
    double fc0 = std::floor(col);
    double fr0 = std::floor(row);
    int c0 = static_cast<int>(fc0);
    int r0 = static_cast<int>(fr0);
    double fc = col - fc0;
    double fr = row - fr0;
    double v[4];
    for (int k = 0; k < 4; k++) {
        int rr = r0 + (k >> 1);
        int cc = c0 + (k & 1);
        v[k] = (rr >= 0 && rr < h && cc >= 0 && cc < w) ? static_cast<double>(img[static_cast<size_t>(rr) * w + cc]) : 0.0;
    }
    return v[0] * (1 - fc) * (1 - fr) + v[1] * fc * (1 - fr) + v[2] * (1 - fc) * fr + v[3] * fc * fr;
}

struct Grid {
    int nx, ny;
    double h, x0, y0;
    std::vector<float> F;  // row index increases with +y; > 0 means artwork
};

void plateExtent(const CoastrParams& p, double* W, double* H) {
    Dims d = shapeDims(p, 0.0);
    if (d.kind == 0) {
        *W = *H = 2.0 * d.R;
    } else if (d.kind == 2) {
        *W = 2.0 * d.a / std::cos(30.0 * kPi / 180.0);
        *H = 2.0 * d.a;
    } else {
        *W = 2.0 * d.hw;
        *H = 2.0 * d.hh;
    }
}

Grid buildField(const float* ink, int w, int hgt, const CoastrParams& p, const Fit& fit, double ox, double oy) {
    Grid g;
    double W, H;
    plateExtent(p, &W, &H);
    double h = 1.0 / p.px_per_mm;
    h = std::max(h, std::max(W, H) / kMaxGridSide);
    g.h = h;
    g.nx = static_cast<int>(std::ceil(W / h)) + 5;
    g.ny = static_cast<int>(std::ceil(H / h)) + 5;
    g.x0 = -(g.nx - 1) / 2.0 * h;
    g.y0 = -(g.ny - 1) / 2.0 * h;
    g.F.assign(static_cast<size_t>(g.nx) * g.ny, -1.0f);
    Dims inset = shapeDims(p, fit.marginEff);
    const float thr = static_cast<float>(p.threshold);
    for (int r = 1; r < g.ny - 1; r++) {
        double Y = g.y0 + r * h;
        double row = fit.crow - (Y - oy) / fit.scale;
        for (int c = 1; c < g.nx - 1; c++) {
            double X = g.x0 + c * h;
            if (!insideDims(inset, X, Y)) continue;
            double vx = (X - ox) / fit.scale;
            if (p.mirror) vx = -vx;
            double col = fit.ccol + vx;
            float a = static_cast<float>(bilinear(ink, w, hgt, col, row)) - thr;
            // values within 1e-4 of the threshold (flat gray exactly at the cut level) count as "not artwork"
            if (std::fabs(a) < 1e-4f) a = -1e-4f;
            g.F[static_cast<size_t>(r) * g.nx + c] = a;
        }
    }
    return g;
}

// ------------------------------------------------------------------------------------------------
// Marching squares: closed loops with the artwork on the left (outer loops counter-clockwise)
// ------------------------------------------------------------------------------------------------
std::vector<Loop> marchingSquares(const Grid& g) {
    const int nx = g.nx;
    const int ny = g.ny;
    const std::vector<float>& F = g.F;
    std::vector<int32_t> nxt(static_cast<size_t>(2) * nx * ny, -1);

    for (int r = 0; r < ny - 1; r++) {
        for (int c = 0; c < nx - 1; c++) {
            float fBL = F[static_cast<size_t>(r) * nx + c];
            float fBR = F[static_cast<size_t>(r) * nx + c + 1];
            float fTR = F[static_cast<size_t>(r + 1) * nx + c + 1];
            float fTL = F[static_cast<size_t>(r + 1) * nx + c];
            int vBL = fBL > 0.0f ? 1 : 0;
            int vBR = fBR > 0.0f ? 1 : 0;
            int vTR = fTR > 0.0f ? 1 : 0;
            int vTL = fTL > 0.0f ? 1 : 0;
            int code = vBL | (vBR << 1) | (vTR << 2) | (vTL << 3);
            if (code == 0 || code == 15) continue;
            // perimeter counter-clockwise: bottom (BL->BR), right (BR->TR), top (TR->TL), left (TL->BL)
            int32_t ids[4] = {2 * (r * nx + c), 2 * (r * nx + c + 1) + 1, 2 * ((r + 1) * nx + c), 2 * (r * nx + c) + 1};
            int fromIn[4] = {vBL, vBR, vTR, vTL};
            int toIn[4] = {vBR, vTR, vTL, vBL};
            int starts[2] = {0, 0};
            int ends[2] = {0, 0};
            int ns = 0, ne = 0, ncross = 0;
            for (int i = 0; i < 4; i++) {
                if (fromIn[i] != toIn[i]) {
                    ncross++;
                    if (fromIn[i] == 1) {
                        starts[ns++] = i;
                    } else {
                        ends[ne++] = i;
                    }
                }
            }
            if (ncross == 2) {
                nxt[ids[starts[0]]] = ids[ends[0]];
            } else if (ncross == 4) {
                double center = (static_cast<double>(fBL) + fBR + fTR + fTL) / 4.0;
                for (int k = 0; k < ns; k++) {
                    int s = starts[k];
                    int bestNext = -1, bestNextD = 99, bestPrev = -1, bestPrevD = 99;
                    for (int j = 0; j < ne; j++) {
                        int e = ends[j];
                        int dn = (e - s + 4) % 4;
                        int dp = (s - e + 4) % 4;
                        if (dn != 0 && dn < bestNextD) {
                            bestNextD = dn;
                            bestNext = e;
                        }
                        if (dp < bestPrevD) {
                            bestPrevD = dp;
                            bestPrev = e;
                        }
                    }
                    int e = center > 0.0 ? bestNext : bestPrev;
                    if (e >= 0) nxt[ids[s]] = ids[e];
                }
            }
        }
    }

    std::vector<Loop> loops;
    std::vector<uint8_t> seen(nxt.size(), 0);
    for (size_t start = 0; start < nxt.size(); start++) {
        if (nxt[start] < 0 || seen[start]) continue;
        Loop loop;
        int32_t cur = static_cast<int32_t>(start);
        bool closed = true;
        while (!seen[cur]) {
            seen[cur] = 1;
            // crossing position
            int32_t k = cur / 2;
            int r = k / nx;
            int c = k % nx;
            Vec2 pt;
            if (cur % 2 == 0) {
                double f0 = F[static_cast<size_t>(r) * nx + c];
                double f1 = F[static_cast<size_t>(r) * nx + c + 1];
                double t = f0 / (f0 - f1);
                pt.x = g.x0 + (c + t) * g.h;
                pt.y = g.y0 + r * g.h;
            } else {
                double f0 = F[static_cast<size_t>(r) * nx + c];
                double f1 = F[static_cast<size_t>(r + 1) * nx + c];
                double t = f0 / (f0 - f1);
                pt.x = g.x0 + c * g.h;
                pt.y = g.y0 + (r + t) * g.h;
            }
            loop.push_back(pt);
            int32_t n = nxt[cur];
            if (n < 0) {
                closed = false;
                break;
            }
            cur = n;
        }
        if (closed && cur == static_cast<int32_t>(start) && loop.size() >= 3) loops.push_back(loop);
    }
    return loops;
}

double signedAreaOf(const Loop& pts) {
    double s = 0.0;
    size_t n = pts.size();
    for (size_t i = 0; i < n; i++) {
        const Vec2& a = pts[i];
        const Vec2& b = pts[(i + 1) % n];
        s += a.x * b.y - b.x * a.y;
    }
    return s / 2.0;
}

// ------------------------------------------------------------------------------------------------
// Simplify (Ramer-Douglas-Peucker on a closed loop), clean, jitter
// ------------------------------------------------------------------------------------------------
std::vector<int> rdpOpen(const Loop& pts, double eps) {
    int n = static_cast<int>(pts.size());
    std::vector<uint8_t> keep(n, 0);
    keep[0] = 1;
    keep[n - 1] = 1;
    std::vector<std::pair<int, int> > stack;
    stack.push_back(std::make_pair(0, n - 1));
    while (!stack.empty()) {
        std::pair<int, int> ab = stack.back();
        stack.pop_back();
        int a = ab.first, b = ab.second;
        if (b <= a + 1) continue;
        double ax = pts[a].x, ay = pts[a].y, bx = pts[b].x, by = pts[b].y;
        double dx = bx - ax, dy = by - ay;
        double L2 = dx * dx + dy * dy;
        double L = std::sqrt(L2);
        double dmax = -1.0;
        int idx = -1;
        for (int i = a + 1; i < b; i++) {
            double px = pts[i].x, py = pts[i].y;
            double d;
            if (L2 == 0.0)
                d = std::sqrt((px - ax) * (px - ax) + (py - ay) * (py - ay));
            else
                d = std::fabs(dx * (py - ay) - dy * (px - ax)) / L;
            if (d > dmax) {
                dmax = d;
                idx = i;
            }
        }
        if (dmax > eps) {
            keep[idx] = 1;
            stack.push_back(std::make_pair(a, idx));
            stack.push_back(std::make_pair(idx, b));
        }
    }
    std::vector<int> out;
    for (int i = 0; i < n; i++)
        if (keep[i]) out.push_back(i);
    return out;
}

Loop simplifyLoop(const Loop& pts, double eps) {
    int n = static_cast<int>(pts.size());
    if (n <= 4) return pts;
    int i1 = 0;
    double best = -1.0;
    for (int i = 0; i < n; i++) {
        double dx = pts[i].x - pts[0].x;
        double dy = pts[i].y - pts[0].y;
        double d = dx * dx + dy * dy;
        if (d > best) {
            best = d;
            i1 = i;
        }
    }
    Loop a(pts.begin(), pts.begin() + i1 + 1);
    Loop b(pts.begin() + i1, pts.end());
    b.push_back(pts[0]);
    std::vector<int> ka = rdpOpen(a, eps);
    std::vector<int> kb = rdpOpen(b, eps);
    Loop out;
    for (size_t i = 0; i + 1 < ka.size(); i++) out.push_back(a[ka[i]]);
    for (size_t i = 0; i + 1 < kb.size(); i++) out.push_back(b[kb[i]]);
    if (out.size() >= 3) return out;
    return pts;
}

// Remove duplicate and (nearly) collinear vertices.
Loop cleanLoop(const Loop& pts, double tol) {
    Loop out = pts;
    bool changed = true;
    while (changed && out.size() >= 3) {
        changed = false;
        size_t n = out.size();
        Loop keep;
        for (size_t i = 0; i < n; i++) {
            Vec2 a = keep.empty() ? out[(i + n - 1) % n] : keep.back();
            Vec2 b = out[i];
            Vec2 c = out[(i + 1) % n];
            double abx = c.x - a.x, aby = c.y - a.y;
            double L = std::sqrt(abx * abx + aby * aby);
            double d;
            if (L == 0.0)
                d = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
            else
                d = std::fabs(abx * (b.y - a.y) - aby * (b.x - a.x)) / L;
            if (d <= tol) {
                changed = true;
                continue;
            }
            keep.push_back(b);
        }
        out = keep;
    }
    return out;
}

double hash01(uint32_t i, uint32_t j) {
    uint32_t x = (i * 73856093u) ^ (j * 19349663u) ^ 0x9E3779B9u;
    x ^= x >> 16;
    x *= 0x45D9F3Bu;
    x ^= x >> 16;
    x *= 0x45D9F3Bu;
    x ^= x >> 16;
    return static_cast<double>(x) / 4294967295.0;
}

// Nudge every vertex by at most kJitterMM so exact coordinate ties cannot make bridge edges collinear.
Loop jitterLoop(const Loop& pts, uint32_t seed) {
    Loop out;
    out.reserve(pts.size());
    for (size_t k = 0; k < pts.size(); k++) {
        double dx = (hash01(seed * 2u + 1u, static_cast<uint32_t>(k)) * 2.0 - 1.0) * kJitterMM;
        double dy = (hash01(seed * 2u + 2u, static_cast<uint32_t>(k)) * 2.0 - 1.0) * kJitterMM;
        Vec2 v = {pts[k].x + dx, pts[k].y + dy};
        out.push_back(v);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------
// Contour tree
// ------------------------------------------------------------------------------------------------
struct Contour {
    Loop pts;
    double area;  // signed: > 0 artwork outline (counter-clockwise), < 0 hole in artwork
    double bx0, by0, bx1, by1;
    int parent;  // -1 = plate outline
    int src;     // index of the raw loop this came from
    std::vector<int> children;
};

bool pointInPoly(double px, double py, const Loop& poly) {
    bool inside = false;
    size_t n = poly.size();
    size_t j = n - 1;
    for (size_t i = 0; i < n; i++) {
        double xi = poly[i].x, yi = poly[i].y, xj = poly[j].x, yj = poly[j].y;
        if (((yi > py) != (yj > py)) && (px < (xj - xi) * (py - yi) / (yj - yi) + xi)) inside = !inside;
        j = i;
    }
    return inside;
}

std::vector<Contour> buildContours(const std::vector<Loop>& loops, double minArea) {
    std::vector<Contour> cs;
    for (size_t li = 0; li < loops.size(); li++) {
        const Loop& lp = loops[li];
        if (lp.size() < 3) continue;
        double a = signedAreaOf(lp);
        if (std::fabs(a) < minArea) continue;
        Contour c;
        c.pts = lp;
        c.area = a;
        c.bx0 = c.by0 = std::numeric_limits<double>::infinity();
        c.bx1 = c.by1 = -std::numeric_limits<double>::infinity();
        for (size_t k = 0; k < lp.size(); k++) {
            c.bx0 = std::min(c.bx0, lp[k].x);
            c.bx1 = std::max(c.bx1, lp[k].x);
            c.by0 = std::min(c.by0, lp[k].y);
            c.by1 = std::max(c.by1, lp[k].y);
        }
        c.parent = -1;
        c.src = static_cast<int>(li);
        cs.push_back(c);
    }
    std::vector<int> order(cs.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = static_cast<int>(i);
    std::stable_sort(order.begin(), order.end(), [&cs](int a, int b) { return std::fabs(cs[a].area) > std::fabs(cs[b].area); });
    for (size_t oi = 0; oi < order.size(); oi++) {
        int i = order[oi];
        double px = cs[i].pts[0].x, py = cs[i].pts[0].y;
        int best = -1;
        double bestArea = 0.0;
        for (size_t oj = 0; oj < oi; oj++) {
            int j = order[oj];
            const Contour& cj = cs[j];
            if (!(cj.bx0 <= px && px <= cj.bx1 && cj.by0 <= py && py <= cj.by1)) continue;
            if (std::fabs(cj.area) <= std::fabs(cs[i].area)) continue;
            if (pointInPoly(px, py, cj.pts)) {
                if (best < 0 || std::fabs(cj.area) < bestArea) {
                    best = j;
                    bestArea = std::fabs(cj.area);
                }
            }
        }
        cs[i].parent = best;
    }
    for (size_t i = 0; i < cs.size(); i++)
        if (cs[i].parent >= 0) cs[cs[i].parent].children.push_back(static_cast<int>(i));
    return cs;
}

// ------------------------------------------------------------------------------------------------
// Crossing detection (used to make sure simplified outlines never cross each other)
// ------------------------------------------------------------------------------------------------
bool segmentsCross(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    double o1 = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    double o2 = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
    double o3 = (d.x - c.x) * (a.y - c.y) - (d.y - c.y) * (a.x - c.x);
    double o4 = (d.x - c.x) * (b.y - c.y) - (d.y - c.y) * (b.x - c.x);
    return (o1 * o2 < 0) && (o3 * o4 < 0);
}

// Returns the sorted, unique indices of loops that take part in a crossing.
std::vector<int> crossingLoops(const std::vector<const Loop*>& loops) {
    struct Seg {
        int loop, idx;
        Vec2 a, b;
    };
    std::vector<Seg> segs;
    for (size_t li = 0; li < loops.size(); li++) {
        const Loop& lp = *loops[li];
        size_t n = lp.size();
        for (size_t i = 0; i < n; i++) {
            Seg s;
            s.loop = static_cast<int>(li);
            s.idx = static_cast<int>(i);
            s.a = lp[i];
            s.b = lp[(i + 1) % n];
            segs.push_back(s);
        }
    }
    const double cell = 1.0;
    std::unordered_map<int64_t, std::vector<int> > grid;
    for (size_t si = 0; si < segs.size(); si++) {
        const Seg& s = segs[si];
        double x0 = std::min(s.a.x, s.b.x), x1 = std::max(s.a.x, s.b.x);
        double y0 = std::min(s.a.y, s.b.y), y1 = std::max(s.a.y, s.b.y);
        int gx0 = static_cast<int>(std::floor(x0 / cell)), gx1 = static_cast<int>(std::floor(x1 / cell));
        int gy0 = static_cast<int>(std::floor(y0 / cell)), gy1 = static_cast<int>(std::floor(y1 / cell));
        for (int gx = gx0; gx <= gx1; gx++)
            for (int gy = gy0; gy <= gy1; gy++) {
                int64_t key = (static_cast<int64_t>(gx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(gy));
                grid[key].push_back(static_cast<int>(si));
            }
    }
    std::unordered_set<uint64_t> seen;
    std::unordered_set<int> bad;
    for (std::unordered_map<int64_t, std::vector<int> >::const_iterator it = grid.begin(); it != grid.end(); ++it) {
        const std::vector<int>& lst = it->second;
        for (size_t ii = 0; ii < lst.size(); ii++) {
            for (size_t jj = ii + 1; jj < lst.size(); jj++) {
                int s1 = std::min(lst[ii], lst[jj]);
                int s2 = std::max(lst[ii], lst[jj]);
                uint64_t key = (static_cast<uint64_t>(s1) << 32) | static_cast<uint64_t>(s2);
                if (!seen.insert(key).second) continue;
                const Seg& A = segs[s1];
                const Seg& B = segs[s2];
                if (A.loop == B.loop) {
                    int n = static_cast<int>(loops[A.loop]->size());
                    int di = std::abs(A.idx - B.idx);
                    if (di <= 1 || di == n - 1) continue;
                }
                if (segmentsCross(A.a, A.b, B.a, B.b)) {
                    bad.insert(A.loop);
                    bad.insert(B.loop);
                }
            }
        }
    }
    std::vector<int> out(bad.begin(), bad.end());
    std::sort(out.begin(), out.end());
    return out;
}

// ------------------------------------------------------------------------------------------------
// Mesh construction
// ------------------------------------------------------------------------------------------------
struct MeshBuilder {
    std::vector<double> V;  // x,y,z per vertex
    std::vector<int> T;     // 3 indices per triangle

    int vert(double x, double y, double z) {
        V.push_back(x);
        V.push_back(y);
        V.push_back(z);
        return static_cast<int>(V.size() / 3) - 1;
    }
    std::vector<int> ring(const Loop& pts, double z) {
        std::vector<int> ids;
        ids.reserve(pts.size());
        for (size_t i = 0; i < pts.size(); i++) ids.push_back(vert(pts[i].x, pts[i].y, z));
        return ids;
    }
    void tri(int a, int b, int c) {
        T.push_back(a);
        T.push_back(b);
        T.push_back(c);
    }
    // Triangulate a polygon with holes. up = true gives a +z normal, false a -z normal.
    void fill(const std::vector<Loop>& ringsPts, const std::vector<std::vector<int> >& ringsIds, bool up) {
        std::vector<int> flat;
        for (size_t i = 0; i < ringsIds.size(); i++) flat.insert(flat.end(), ringsIds[i].begin(), ringsIds[i].end());
        std::vector<int> t = Earcut::triangulate(ringsPts);
        for (size_t k = 0; k + 2 < t.size(); k += 3) {
            int a = flat[t[k]], b = flat[t[k + 1]], c = flat[t[k + 2]];
            double ax = V[3 * a], ay = V[3 * a + 1];
            double bx = V[3 * b], by = V[3 * b + 1];
            double cx = V[3 * c], cy = V[3 * c + 1];
            double ar = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
            bool ccw = ar > 0.0;
            if (ccw == up)
                tri(a, b, c);
            else
                tri(a, c, b);
        }
    }
    // Side wall between two rings of equal length. outwardRight: wall faces the right-hand side of the travel direction.
    void wall(const std::vector<int>& lo, const std::vector<int>& hi, bool outwardRight) {
        size_t n = lo.size();
        for (size_t k = 0; k < n; k++) {
            size_t k2 = (k + 1) % n;
            int p0l = lo[k], p1l = lo[k2], p1h = hi[k2], p0h = hi[k];
            if (outwardRight) {
                tri(p0l, p1l, p1h);
                tri(p0l, p1h, p0h);
            } else {
                tri(p0l, p1h, p1l);
                tri(p0l, p0h, p1h);
            }
        }
    }
};

struct BuildInfo {
    double reliefUsed;
    double handleDiameterUsed;
};

const int kBevelSteps = 8;

void buildMesh(const CoastrParams& p, const std::vector<Contour>& cs, const Loop& footprint, double bevel, MeshBuilder& mb, BuildInfo& bi) {
    const double T = p.base;
    const bool emboss = p.emboss != 0;
    double relief = p.relief;
    if (!emboss) relief = std::min(relief, std::max(T - 0.4, 0.1));  // keep a floor under the pockets
    bi.reliefUsed = relief;
    const double hArt = emboss ? T + relief : T - relief;

    std::vector<int> fpBot = mb.ring(footprint, 0.0);
    // Outer wall. With a round-over the top edge becomes a quarter-round profile made of stacked rings,
    // each one an inward offset of the footprint, so every ring has the same vertex count.
    std::vector<int> plateTopIds;
    Loop innerPts;
    bool hasInner = false;
    if (bevel > 0.0) {
        std::vector<int> prev = mb.ring(footprint, T - bevel);
        mb.wall(fpBot, prev, true);
        for (int k = 1; k <= kBevelSteps; k++) {
            double phi = (kPi / 2.0) * k / kBevelSteps;
            double dIn = bevel * (1.0 - std::cos(phi));
            double z = (T - bevel) + bevel * std::sin(phi);
            Loop pts = jitterLoop(footprintPolygon(p, dIn), static_cast<uint32_t>(20 + k));
            std::vector<int> cur = mb.ring(pts, z);
            mb.wall(prev, cur, true);
            prev = cur;
            if (k == kBevelSteps) innerPts = pts;
        }
        plateTopIds = prev;
        hasInner = true;
    } else {
        plateTopIds = mb.ring(footprint, T);
        mb.wall(fpBot, plateTopIds, true);
    }

    bi.handleDiameterUsed = 0.0;
    if (p.handle) {
        Dims hd = shapeDims(p, 0.0);
        double maxR = (hd.kind == 0 ? hd.R : (hd.kind == 2 ? hd.a : std::min(hd.hw, hd.hh))) * 0.9;
        double r = std::min(p.handle_diameter / 2.0, maxR);
        bi.handleDiameterUsed = 2.0 * r;
        Loop hpts = jitterLoop(circlePoints(r, 96), 2);
        std::vector<int> hb0 = mb.ring(hpts, 0.0);
        std::vector<int> hbH = mb.ring(hpts, -p.handle_height);
        mb.wall(hbH, hb0, true);
        {
            std::vector<Loop> rp;
            std::vector<std::vector<int> > ri;
            rp.push_back(hpts);
            ri.push_back(hbH);
            mb.fill(rp, ri, false);
        }
        {
            std::vector<Loop> rp;
            std::vector<std::vector<int> > ri;
            rp.push_back(footprint);
            ri.push_back(fpBot);
            rp.push_back(hpts);
            ri.push_back(hb0);
            mb.fill(rp, ri, false);
        }
    } else {
        std::vector<Loop> rp;
        std::vector<std::vector<int> > ri;
        rp.push_back(footprint);
        ri.push_back(fpBot);
        mb.fill(rp, ri, false);
    }

    std::vector<std::vector<int> > topIds(cs.size());
    std::vector<std::vector<int> > artIds(cs.size());
    for (size_t i = 0; i < cs.size(); i++) {
        topIds[i] = mb.ring(cs[i].pts, T);
        artIds[i] = mb.ring(cs[i].pts, hArt);
        if (emboss)
            mb.wall(topIds[i], artIds[i], true);
        else
            mb.wall(artIds[i], topIds[i], false);
    }

    // plate top face (z = T): holes are the outermost artwork outlines
    {
        std::vector<Loop> rp;
        std::vector<std::vector<int> > ri;
        rp.push_back(hasInner ? innerPts : footprint);
        ri.push_back(plateTopIds);
        for (size_t i = 0; i < cs.size(); i++) {
            if (cs[i].parent == -1) {
                rp.push_back(cs[i].pts);
                ri.push_back(topIds[i]);
            }
        }
        mb.fill(rp, ri, true);
    }
    // faces of every contour region at its own level
    for (size_t i = 0; i < cs.size(); i++) {
        bool isArt = cs[i].area > 0.0;
        std::vector<Loop> rp;
        std::vector<std::vector<int> > ri;
        rp.push_back(cs[i].pts);
        ri.push_back(isArt ? artIds[i] : topIds[i]);
        for (size_t k = 0; k < cs[i].children.size(); k++) {
            int ch = cs[i].children[k];
            rp.push_back(cs[ch].pts);
            ri.push_back(isArt ? artIds[ch] : topIds[ch]);
        }
        mb.fill(rp, ri, true);
    }
}

// ------------------------------------------------------------------------------------------------
// Fine-detail check: squared distance transform (Felzenszwalb & Huttenlocher) and morphological opening
// ------------------------------------------------------------------------------------------------
void edt1d(const double* f, int n, double* d, std::vector<int>& v, std::vector<double>& z) {
    const double INF = 1e20;
    int k = 0;
    v[0] = 0;
    z[0] = -INF;
    z[1] = INF;
    for (int q = 1; q < n; q++) {
        double s = ((f[q] + static_cast<double>(q) * q) - (f[v[k]] + static_cast<double>(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
        while (s <= z[k]) {
            k--;
            s = ((f[q] + static_cast<double>(q) * q) - (f[v[k]] + static_cast<double>(v[k]) * v[k])) / (2.0 * q - 2.0 * v[k]);
        }
        k++;
        v[k] = q;
        z[k] = s;
        z[k + 1] = INF;
    }
    k = 0;
    for (int q = 0; q < n; q++) {
        while (z[k + 1] < q) k++;
        d[q] = static_cast<double>(q - v[k]) * (q - v[k]) + f[v[k]];
    }
}

// For every pixel: squared distance (in px^2) to the nearest pixel where `feature` is false.
void edtSquared(const std::vector<uint8_t>& feature, int W, int H, std::vector<double>& out) {
    const double BIG = 1e10;
    std::vector<double> g(static_cast<size_t>(W) * H);
    out.assign(static_cast<size_t>(W) * H, 0.0);
    int m = std::max(W, H);
    std::vector<int> v(m + 1);
    std::vector<double> z(m + 2);
    std::vector<double> colF(H), colD(H), rowF(W), rowD(W);
    for (int x = 0; x < W; x++) {
        for (int y = 0; y < H; y++) colF[y] = feature[static_cast<size_t>(y) * W + x] ? BIG : 0.0;
        edt1d(colF.data(), H, colD.data(), v, z);
        for (int y = 0; y < H; y++) g[static_cast<size_t>(y) * W + x] = colD[y];
    }
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) rowF[x] = g[static_cast<size_t>(y) * W + x];
        edt1d(rowF.data(), W, rowD.data(), v, z);
        for (int x = 0; x < W; x++) out[static_cast<size_t>(y) * W + x] = rowD[x];
    }
}

// Fraction (0...1) of set pixels in `mask` that disappear in an opening with a disc of radius rpx.
double thinFraction(const std::vector<uint8_t>& mask, int W, int H, double rpx) {
    size_t total = 0;
    for (size_t i = 0; i < mask.size(); i++) total += mask[i] ? 1 : 0;
    if (total == 0) return 0.0;
    std::vector<double> d2;
    edtSquared(mask, W, H, d2);
    const double r2 = rpx * rpx;
    std::vector<uint8_t> notCore(mask.size());
    bool anyCore = false;
    for (size_t i = 0; i < mask.size(); i++) {
        bool core = d2[i] >= r2;
        anyCore = anyCore || core;
        notCore[i] = core ? 0 : 1;
    }
    size_t thin = 0;
    if (!anyCore) {
        thin = total;
    } else {
        std::vector<double> d2b;
        edtSquared(notCore, W, H, d2b);
        for (size_t i = 0; i < mask.size(); i++) {
            bool opened = d2b[i] <= r2;
            if (mask[i] && !opened) thin++;
        }
    }
    return static_cast<double>(thin) / static_cast<double>(total);
}

// ------------------------------------------------------------------------------------------------
// Result object
// ------------------------------------------------------------------------------------------------
}  // namespace

struct CoastrResult {
    std::vector<float> vertices;
    std::vector<int32_t> triangles;
    CoastrInfo info;
};

namespace {

// ------------------------------------------------------------------------------------------------
// Generation
// ------------------------------------------------------------------------------------------------
const double kEpsLevels[4] = {0.25, 0.1, 0.03, 0.0};  // simplification tolerance in grid pixels

std::vector<Contour> processLoops(const std::vector<Loop>& raw, const std::vector<int>& levels,
                                  const std::unordered_set<int>& dead, double h, double minArea) {
    std::vector<Loop> loops(raw.size());
    for (size_t i = 0; i < raw.size(); i++) {
        if (dead.count(static_cast<int>(i))) continue;
        double e = kEpsLevels[levels[i]] * h;
        Loop q = e > 0.0 ? simplifyLoop(raw[i], e) : raw[i];
        q = cleanLoop(q, 1e-4);
        if (q.size() >= 3) loops[i] = q;
    }
    std::vector<Contour> cs = buildContours(loops, minArea);
    for (size_t ci = 0; ci < cs.size(); ci++) cs[ci].pts = jitterLoop(cs[ci].pts, static_cast<uint32_t>(cs[ci].src) + 10u);
    return cs;
}

bool paramsValid(const CoastrParams& p) {
    if (p.shape < 0 || p.shape > 4) return false;
    if (!(p.width > 0.0) || !(p.base > 0.0) || !(p.relief > 0.0)) return false;
    if (p.shape == 3 && !(p.height > 0.0)) return false;
    if (!(p.threshold > 0.0 && p.threshold < 1.0)) return false;
    if (!(p.margin >= 0.0) || !(p.px_per_mm > 0.0) || !(p.nozzle >= 0.0)) return false;
    if (p.handle && (!(p.handle_diameter > 0.0) || !(p.handle_height > 0.0))) return false;
    if (p.shape == 2 && !(p.corner_radius >= 0.0)) return false;
    if (!(p.bevel >= 0.0) || !std::isfinite(p.offset_x) || !std::isfinite(p.offset_y)) return false;
    return true;
}

int32_t generateImpl(const float* inkIn, int w, int h, const CoastrParams& p, CoastrResult** out) {
    if (!inkIn || w <= 0 || h <= 0 || !out) return COASTR_ERR_BAD_PARAMS;
    if (!paramsValid(p)) return COASTR_ERR_BAD_PARAMS;

    std::vector<float> inverted;
    const float* ink = inkIn;
    if (p.invert) {
        inverted.resize(static_cast<size_t>(w) * h);
        for (size_t i = 0; i < inverted.size(); i++) inverted[i] = 1.0f - inkIn[i];
        ink = inverted.data();
    }

    Fit fit = computeFit(ink, w, h, p);
    if (!fit.ok) {
        Dims d = shapeDims(p, fit.marginEff);
        return dimsValid(d) ? COASTR_ERR_NO_ARTWORK : COASTR_ERR_BAD_PARAMS;
    }
    // Offsets are given as seen in the preview. A handle model is turned over, which reverses the vertical direction.
    const double ox = p.offset_x;
    const double oy = p.handle ? -p.offset_y : p.offset_y;
    const bool clipped = artworkClipped(ink, w, h, p, fit, ox, oy);

    // Round-over radius: never reaches into the artwork (which stays where it is), and leaves a wall and a flat rim.
    double bevel = 0.0;
    if (p.bevel > 0.0) {
        Dims pd = shapeDims(p, 0.0);
        double half = pd.kind == 0 ? pd.R : (pd.kind == 2 ? pd.a : std::min(pd.hw, pd.hh));
        double cap = std::min(p.base - 0.2, fit.marginEff - 0.3);
        cap = std::min(cap, half * 0.4);
        if (p.shape == 2 && pd.r > 1e-6) cap = std::min(cap, pd.r * 0.9);
        if (cap >= 0.05) bevel = std::min(p.bevel, cap);
    }

    Grid g = buildField(ink, w, h, p, fit, ox, oy);
    std::vector<Loop> raw = marchingSquares(g);
    const double minArea = 4.0 * g.h * g.h;

    std::vector<int> levels(raw.size(), 0);
    std::unordered_set<int> dead;
    std::vector<Contour> cs;
    for (int rounds = 0; rounds <= 40; rounds++) {
        cs = processLoops(raw, levels, dead, g.h, minArea);
        std::vector<const Loop*> ptrs;
        for (size_t i = 0; i < cs.size(); i++) ptrs.push_back(&cs[i].pts);
        std::vector<int> bad = crossingLoops(ptrs);
        if (bad.empty()) break;
        bool advanced = false;
        for (size_t k = 0; k < bad.size(); k++) {
            int si = cs[bad[k]].src;
            if (levels[si] < 3) {
                levels[si]++;
                advanced = true;
            }
        }
        if (!advanced) {
            // last resort: drop the smallest crossing contour (sub-pixel detail)
            int victim = bad[0];
            for (size_t k = 1; k < bad.size(); k++)
                if (std::fabs(cs[bad[k]].area) < std::fabs(cs[victim].area)) victim = bad[k];
            dead.insert(cs[victim].src);
        }
    }

    CoastrResult* res = new CoastrResult();
    std::memset(&res->info, 0, sizeof(CoastrInfo));
    res->info.thin_art_pct = -1.0;
    res->info.thin_gap_pct = -1.0;

    if (p.analyze && p.nozzle > 0.0) {
        const int W = g.nx, H = g.ny;
        std::vector<uint8_t> art(static_cast<size_t>(W) * H), gap(static_cast<size_t>(W) * H);
        Dims plate = shapeDims(p, 0.0);
        for (int r = 0; r < H; r++) {
            double Y = g.y0 + r * g.h;
            for (int c = 0; c < W; c++) {
                double X = g.x0 + c * g.h;
                size_t i = static_cast<size_t>(r) * W + c;
                bool isArt = g.F[i] > 0.0f;
                art[i] = isArt ? 1 : 0;
                gap[i] = (!isArt && insideDims(plate, X, Y)) ? 1 : 0;
            }
        }
        double rpx = (p.nozzle / 2.0) / g.h;
        res->info.thin_art_pct = 100.0 * thinFraction(art, W, H, rpx);
        res->info.thin_gap_pct = 100.0 * thinFraction(gap, W, H, rpx);
    }

    Loop footprint = jitterLoop(footprintPolygon(p), 1);
    MeshBuilder mb;
    BuildInfo bi;
    buildMesh(p, cs, footprint, bevel, mb, bi);

    // finalize: handle models are turned over (rotated 180 degrees about X): artwork on the bed, handle up
    size_t nv = mb.V.size() / 3;
    std::vector<double> V = mb.V;
    if (p.handle) {
        for (size_t i = 0; i < nv; i++) {
            V[3 * i + 1] = -V[3 * i + 1];
            V[3 * i + 2] = -V[3 * i + 2];
        }
    }
    double minX = 1e300, minY = 1e300, minZ = 1e300, maxX = -1e300, maxY = -1e300, maxZ = -1e300;
    for (size_t i = 0; i < nv; i++) {
        minX = std::min(minX, V[3 * i]);
        maxX = std::max(maxX, V[3 * i]);
        minY = std::min(minY, V[3 * i + 1]);
        maxY = std::max(maxY, V[3 * i + 1]);
        minZ = std::min(minZ, V[3 * i + 2]);
        maxZ = std::max(maxZ, V[3 * i + 2]);
    }
    res->vertices.resize(V.size());
    for (size_t i = 0; i < nv; i++) {
        res->vertices[3 * i] = static_cast<float>(V[3 * i]);
        res->vertices[3 * i + 1] = static_cast<float>(V[3 * i + 1]);
        res->vertices[3 * i + 2] = static_cast<float>(V[3 * i + 2] - minZ);
    }
    res->triangles.assign(mb.T.begin(), mb.T.end());

    res->info.size_x = maxX - minX;
    res->info.size_y = maxY - minY;
    res->info.size_z = maxZ - minZ;
    res->info.margin_used = fit.marginEff;
    res->info.relief_used = bi.reliefUsed;
    res->info.handle_diameter_used = bi.handleDiameterUsed;
    res->info.contour_count = static_cast<int32_t>(cs.size());
    res->info.triangle_count = static_cast<int32_t>(mb.T.size() / 3);
    res->info.vertex_count = static_cast<int32_t>(nv);
    res->info.bevel_used = bevel;
    res->info.artwork_clipped = clipped ? 1 : 0;
    *out = res;
    return COASTR_OK;
}

// ------------------------------------------------------------------------------------------------
// Writers
// ------------------------------------------------------------------------------------------------
void triNormal(const CoastrResult* r, int a, int b, int c, double* n) {
    const float* V = r->vertices.data();
    double ux = static_cast<double>(V[3 * b]) - V[3 * a];
    double uy = static_cast<double>(V[3 * b + 1]) - V[3 * a + 1];
    double uz = static_cast<double>(V[3 * b + 2]) - V[3 * a + 2];
    double vx = static_cast<double>(V[3 * c]) - V[3 * a];
    double vy = static_cast<double>(V[3 * c + 1]) - V[3 * a + 1];
    double vz = static_cast<double>(V[3 * c + 2]) - V[3 * a + 2];
    double nx = uy * vz - uz * vy;
    double ny = uz * vx - ux * vz;
    double nz = ux * vy - uy * vx;
    double L = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (L > 0.0) {
        nx /= L;
        ny /= L;
        nz /= L;
    }
    n[0] = nx;
    n[1] = ny;
    n[2] = nz;
}

void putLE32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}
void putLE16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}
void putFloatLE(uint8_t* dst, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    dst[0] = static_cast<uint8_t>(u & 0xFF);
    dst[1] = static_cast<uint8_t>((u >> 8) & 0xFF);
    dst[2] = static_cast<uint8_t>((u >> 16) & 0xFF);
    dst[3] = static_cast<uint8_t>((u >> 24) & 0xFF);
}

int32_t writeFile(const char* path, const uint8_t* data, size_t n) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return 1;
    size_t w = n ? std::fwrite(data, 1, n, f) : 0;
    int rc = std::fclose(f);
    return (w == n && rc == 0) ? 0 : 2;
}

uint32_t crc32Of(const uint8_t* d, size_t n) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ d[i]) & 0xFFu] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

struct ZipFileEntry {
    std::string name;
    std::string data;
    uint32_t crc;
    uint32_t offset;
};

// Stored (uncompressed) zip archive.
std::vector<uint8_t> makeZip(std::vector<ZipFileEntry>& files) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i < files.size(); i++) {
        ZipFileEntry& e = files[i];
        e.crc = crc32Of(reinterpret_cast<const uint8_t*>(e.data.data()), e.data.size());
        e.offset = static_cast<uint32_t>(out.size());
        putLE32(out, 0x04034b50u);
        putLE16(out, 20);
        putLE16(out, 0);
        putLE16(out, 0);       // stored
        putLE16(out, 0);       // time
        putLE16(out, 0x21);    // date 1980-01-01
        putLE32(out, e.crc);
        putLE32(out, static_cast<uint32_t>(e.data.size()));
        putLE32(out, static_cast<uint32_t>(e.data.size()));
        putLE16(out, static_cast<uint16_t>(e.name.size()));
        putLE16(out, 0);
        out.insert(out.end(), e.name.begin(), e.name.end());
        out.insert(out.end(), e.data.begin(), e.data.end());
    }
    uint32_t cdStart = static_cast<uint32_t>(out.size());
    for (size_t i = 0; i < files.size(); i++) {
        const ZipFileEntry& e = files[i];
        putLE32(out, 0x02014b50u);
        putLE16(out, 20);
        putLE16(out, 20);
        putLE16(out, 0);
        putLE16(out, 0);
        putLE16(out, 0);
        putLE16(out, 0x21);
        putLE32(out, e.crc);
        putLE32(out, static_cast<uint32_t>(e.data.size()));
        putLE32(out, static_cast<uint32_t>(e.data.size()));
        putLE16(out, static_cast<uint16_t>(e.name.size()));
        putLE16(out, 0);
        putLE16(out, 0);
        putLE16(out, 0);
        putLE16(out, 0);
        putLE32(out, 0);
        putLE32(out, e.offset);
        out.insert(out.end(), e.name.begin(), e.name.end());
    }
    uint32_t cdSize = static_cast<uint32_t>(out.size()) - cdStart;
    putLE32(out, 0x06054b50u);
    putLE16(out, 0);
    putLE16(out, 0);
    putLE16(out, static_cast<uint16_t>(files.size()));
    putLE16(out, static_cast<uint16_t>(files.size()));
    putLE32(out, cdSize);
    putLE32(out, cdStart);
    putLE16(out, 0);
    return out;
}

}  // namespace

// ================================================================================================
// C API
// ================================================================================================
extern "C" {

void coastr_default_params(CoastrParams* p) {
    if (!p) return;
    std::memset(p, 0, sizeof(CoastrParams));
    p->shape = 0;
    p->width = 101.6;
    p->height = 101.6;
    p->corner_radius = 10.16;
    p->base = 2.54;
    p->relief = 2.54;
    p->emboss = 1;
    p->mirror = 0;
    p->invert = 0;
    p->threshold = 0.5;
    p->margin = 2.54;
    p->handle = 0;
    p->handle_diameter = 30.0;
    p->handle_height = 12.7;
    p->nozzle = 0.4;
    p->px_per_mm = 20.0;
    p->analyze = 0;
}

int32_t coastr_ink_from_rgba(const uint8_t* rgba, int32_t width, int32_t height, float* out_ink) {
    if (!rgba || !out_ink || width <= 0 || height <= 0) return COASTR_ERR_BAD_PARAMS;
    size_t n = static_cast<size_t>(width) * static_cast<size_t>(height);
    size_t translucent = 0;
    for (size_t i = 0; i < n; i++)
        if (static_cast<double>(rgba[4 * i + 3]) / 255.0 < 0.99) translucent++;
    bool useAlpha = static_cast<double>(translucent) / static_cast<double>(n) > 0.01;
    for (size_t i = 0; i < n; i++) {
        if (useAlpha) {
            out_ink[i] = static_cast<float>(rgba[4 * i + 3]) / 255.0f;
        } else {
            float r = static_cast<float>(rgba[4 * i]);
            float g = static_cast<float>(rgba[4 * i + 1]);
            float b = static_cast<float>(rgba[4 * i + 2]);
            float lum = (0.2126f * r + 0.7152f * g + 0.0722f * b) / 255.0f;
            out_ink[i] = 1.0f - lum;
        }
    }
    return COASTR_OK;
}

int32_t coastr_generate(const float* ink, int32_t width, int32_t height, const CoastrParams* params,
                        CoastrResult** out_result) {
    if (!params || !out_result) return COASTR_ERR_BAD_PARAMS;
    *out_result = nullptr;
    try {
        return generateImpl(ink, width, height, *params, out_result);
    } catch (const std::exception&) {
        return COASTR_ERR_INTERNAL;
    } catch (...) {
        return COASTR_ERR_INTERNAL;
    }
}

void coastr_result_free(CoastrResult* r) { delete r; }

void coastr_result_info(const CoastrResult* r, CoastrInfo* info) {
    if (r && info) *info = r->info;
}

const float* coastr_result_vertices(const CoastrResult* r) { return r ? r->vertices.data() : nullptr; }

const int32_t* coastr_result_triangles(const CoastrResult* r) { return r ? r->triangles.data() : nullptr; }

void coastr_result_flat_buffers(const CoastrResult* r, float* positions, float* normals) {
    if (!r || !positions || !normals) return;
    const float* V = r->vertices.data();
    size_t nt = r->triangles.size() / 3;
    for (size_t t = 0; t < nt; t++) {
        int a = r->triangles[3 * t], b = r->triangles[3 * t + 1], c = r->triangles[3 * t + 2];
        double n[3];
        triNormal(r, a, b, c, n);
        int ids[3] = {a, b, c};
        for (int k = 0; k < 3; k++) {
            for (int m = 0; m < 3; m++) {
                positions[9 * t + 3 * k + m] = V[3 * ids[k] + m];
                normals[9 * t + 3 * k + m] = static_cast<float>(n[m]);
            }
        }
    }
}

int32_t coastr_write_stl(const CoastrResult* r, const char* path) {
    if (!r || !path) return 3;
    size_t nt = r->triangles.size() / 3;
    std::vector<uint8_t> buf(84 + 50 * nt, 0);
    const char* header = "Coastr binary STL";
    std::memcpy(buf.data(), header, std::strlen(header));
    uint32_t count = static_cast<uint32_t>(nt);
    buf[80] = static_cast<uint8_t>(count & 0xFF);
    buf[81] = static_cast<uint8_t>((count >> 8) & 0xFF);
    buf[82] = static_cast<uint8_t>((count >> 16) & 0xFF);
    buf[83] = static_cast<uint8_t>((count >> 24) & 0xFF);
    const float* V = r->vertices.data();
    for (size_t t = 0; t < nt; t++) {
        int ids[3] = {r->triangles[3 * t], r->triangles[3 * t + 1], r->triangles[3 * t + 2]};
        double n[3];
        triNormal(r, ids[0], ids[1], ids[2], n);
        uint8_t* rec = buf.data() + 84 + 50 * t;
        for (int m = 0; m < 3; m++) putFloatLE(rec + 4 * m, static_cast<float>(n[m]));
        for (int k = 0; k < 3; k++)
            for (int m = 0; m < 3; m++) putFloatLE(rec + 12 + 12 * k + 4 * m, V[3 * ids[k] + m]);
        rec[48] = 0;
        rec[49] = 0;
    }
    return writeFile(path, buf.data(), buf.size());
}

int32_t coastr_write_obj(const CoastrResult* r, const char* path) {
    if (!r || !path) return 3;
    std::string s = "# Coastr\n";
    char line[160];
    const float* V = r->vertices.data();
    size_t nv = r->vertices.size() / 3;
    for (size_t i = 0; i < nv; i++) {
        std::snprintf(line, sizeof(line), "v %.5f %.5f %.5f\n", V[3 * i], V[3 * i + 1], V[3 * i + 2]);
        s += line;
    }
    size_t nt = r->triangles.size() / 3;
    for (size_t t = 0; t < nt; t++) {
        std::snprintf(line, sizeof(line), "f %d %d %d\n", r->triangles[3 * t] + 1, r->triangles[3 * t + 1] + 1,
                      r->triangles[3 * t + 2] + 1);
        s += line;
    }
    return writeFile(path, reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

int32_t coastr_write_3mf(const CoastrResult* r, const char* path) {
    if (!r || !path) return 3;
    std::string model =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<model unit=\"millimeter\" xml:lang=\"en-US\" xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\">"
        "<metadata name=\"Title\">Coastr</metadata>"
        "<resources><object id=\"1\" type=\"model\"><mesh><vertices>";
    char line[160];
    const float* V = r->vertices.data();
    size_t nv = r->vertices.size() / 3;
    for (size_t i = 0; i < nv; i++) {
        std::snprintf(line, sizeof(line), "<vertex x=\"%.5f\" y=\"%.5f\" z=\"%.5f\"/>", V[3 * i], V[3 * i + 1], V[3 * i + 2]);
        model += line;
    }
    model += "</vertices><triangles>";
    size_t nt = r->triangles.size() / 3;
    for (size_t t = 0; t < nt; t++) {
        std::snprintf(line, sizeof(line), "<triangle v1=\"%d\" v2=\"%d\" v3=\"%d\"/>", r->triangles[3 * t],
                      r->triangles[3 * t + 1], r->triangles[3 * t + 2]);
        model += line;
    }
    model += "</triangles></mesh></object></resources><build><item objectid=\"1\"/></build></model>";

    std::vector<ZipFileEntry> files(3);
    files[0].name = "[Content_Types].xml";
    files[0].data =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/></Types>";
    files[1].name = "_rels/.rels";
    files[1].data =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
        "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>";
    files[2].name = "3D/3dmodel.model";
    files[2].data = model;
    std::vector<uint8_t> zip = makeZip(files);
    return writeFile(path, zip.data(), zip.size());
}

}  // extern "C"
