// Polygon triangulation by ear clipping with hole bridging and z-order hashing.
// This is a port of the "earcut" algorithm (Mapbox, ISC license) written with integer node indices.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace coastr {

struct Vec2 {
    double x;
    double y;
};

class Earcut {
public:
    // rings[0] is the outer ring, rings[1...] are holes. Returns triangles as indices into the
    // concatenation of all rings (outer first). Winding of the output triangles is not normalised.
    static std::vector<int> triangulate(const std::vector<std::vector<Vec2> >& rings) {
        Earcut ec;
        if (rings.empty() || rings[0].size() < 3) return std::vector<int>();
        int outer = ec.linkedList(rings[0], 0, true);
        if (outer == NIL || ec.NEXT[outer] == ec.PREV[outer]) return std::vector<int>();
        size_t total = 0;
        for (size_t i = 0; i < rings.size(); i++) total += rings[i].size();
        if (rings.size() > 1) {
            std::vector<int> starts;
            int s = static_cast<int>(rings[0].size());
            for (size_t i = 1; i < rings.size(); i++) {
                starts.push_back(s);
                s += static_cast<int>(rings[i].size());
            }
            outer = ec.eliminateHoles(rings, starts, outer);
        }
        double minX = 0.0, minY = 0.0, invSize = 0.0;
        bool useZ = false;
        if (total > 80) {
            const std::vector<Vec2>& o = rings[0];
            minX = o[0].x;
            minY = o[0].y;
            double maxX = minX, maxY = minY;
            for (size_t i = 1; i < o.size(); i++) {
                if (o[i].x < minX) minX = o[i].x;
                if (o[i].y < minY) minY = o[i].y;
                if (o[i].x > maxX) maxX = o[i].x;
                if (o[i].y > maxY) maxY = o[i].y;
            }
            double inv = std::max(maxX - minX, maxY - minY);
            invSize = inv != 0.0 ? 32767.0 / inv : 0.0;
            useZ = invSize != 0.0;
        }
        ec.earcutLinked(outer, minX, minY, invSize, useZ, 0);
        return ec.tris;
    }

private:
    static constexpr int NIL = -1;

    std::vector<double> X, Y;
    std::vector<int> I, PREV, NEXT, PREVZ, NEXTZ;
    std::vector<uint32_t> Z;
    std::vector<char> STEINER;
    std::vector<int> tris;

    int newNode(int i, double x, double y) {
        int n = static_cast<int>(X.size());
        X.push_back(x);
        Y.push_back(y);
        I.push_back(i);
        PREV.push_back(NIL);
        NEXT.push_back(NIL);
        Z.push_back(0);
        PREVZ.push_back(NIL);
        NEXTZ.push_back(NIL);
        STEINER.push_back(0);
        return n;
    }

    int insertNode(int i, double x, double y, int last) {
        int p = newNode(i, x, y);
        if (last == NIL) {
            PREV[p] = p;
            NEXT[p] = p;
        } else {
            NEXT[p] = NEXT[last];
            PREV[p] = last;
            PREV[NEXT[last]] = p;
            NEXT[last] = p;
        }
        return p;
    }

    void removeNode(int p) {
        int nx = NEXT[p];
        int pv = PREV[p];
        PREV[nx] = pv;
        NEXT[pv] = nx;
        if (PREVZ[p] != NIL) NEXTZ[PREVZ[p]] = NEXTZ[p];
        if (NEXTZ[p] != NIL) PREVZ[NEXTZ[p]] = PREVZ[p];
    }

    bool equalsNodes(int a, int b) const { return X[a] == X[b] && Y[a] == Y[b]; }

    double area(int p, int q, int r) const {
        return (Y[q] - Y[p]) * (X[r] - X[q]) - (X[q] - X[p]) * (Y[r] - Y[q]);
    }

    static int sign(double v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); }

    static double signedAreaOf(const std::vector<Vec2>& pts) {
        double s = 0.0;
        size_t n = pts.size();
        size_t j = n - 1;
        for (size_t i = 0; i < n; i++) {
            s += (pts[j].x - pts[i].x) * (pts[i].y + pts[j].y);
            j = i;
        }
        return s;
    }

    int linkedList(const std::vector<Vec2>& pts, int startIndex, bool clockwise) {
        int last = NIL;
        int n = static_cast<int>(pts.size());
        if (clockwise == (signedAreaOf(pts) > 0)) {
            for (int k = 0; k < n; k++) last = insertNode(startIndex + k, pts[k].x, pts[k].y, last);
        } else {
            for (int k = n - 1; k >= 0; k--) last = insertNode(startIndex + k, pts[k].x, pts[k].y, last);
        }
        if (last != NIL && equalsNodes(last, NEXT[last])) {
            removeNode(last);
            last = NEXT[last];
        }
        return last;
    }

    int filterPoints(int start, int end = NIL) {
        if (start == NIL) return start;
        if (end == NIL) end = start;
        int p = start;
        bool again;
        do {
            again = false;
            if (!STEINER[p] && (equalsNodes(p, NEXT[p]) || area(PREV[p], p, NEXT[p]) == 0)) {
                removeNode(p);
                p = PREV[p];
                end = p;
                if (p == NEXT[p]) break;
                again = true;
            } else {
                p = NEXT[p];
            }
        } while (again || p != end);
        return end;
    }

    void earcutLinked(int ear, double minX, double minY, double invSize, bool useZ, int pass) {
        if (ear == NIL) return;
        if (pass == 0 && useZ) indexCurve(ear, minX, minY, invSize);
        int stop = ear;
        while (PREV[ear] != NEXT[ear]) {
            int prev = PREV[ear];
            int next = NEXT[ear];
            bool ok = useZ ? isEarHashed(ear, minX, minY, invSize) : isEar(ear);
            if (ok) {
                tris.push_back(I[prev]);
                tris.push_back(I[ear]);
                tris.push_back(I[next]);
                removeNode(ear);
                ear = NEXT[next];
                stop = NEXT[next];
                continue;
            }
            ear = next;
            if (ear == stop) {
                if (pass == 0) {
                    earcutLinked(filterPoints(ear), minX, minY, invSize, useZ, 1);
                } else if (pass == 1) {
                    ear = cureLocalIntersections(filterPoints(ear));
                    earcutLinked(ear, minX, minY, invSize, useZ, 2);
                } else if (pass == 2) {
                    splitEarcut(ear, minX, minY, invSize, useZ);
                }
                break;
            }
        }
    }

    bool isEar(int ear) const {
        int a = PREV[ear];
        int b = ear;
        int c = NEXT[ear];
        if (area(a, b, c) >= 0) return false;
        double ax = X[a], bx = X[b], cx = X[c];
        double ay = Y[a], by = Y[b], cy = Y[c];
        double x0 = std::min(ax, std::min(bx, cx));
        double y0 = std::min(ay, std::min(by, cy));
        double x1 = std::max(ax, std::max(bx, cx));
        double y1 = std::max(ay, std::max(by, cy));
        int p = NEXT[c];
        while (p != a) {
            double px = X[p], py = Y[p];
            if (px >= x0 && px <= x1 && py >= y0 && py <= y1 &&
                pointInTriangle(ax, ay, bx, by, cx, cy, px, py) &&
                area(PREV[p], p, NEXT[p]) >= 0)
                return false;
            p = NEXT[p];
        }
        return true;
    }

    bool isEarHashed(int ear, double minX, double minY, double invSize) const {
        int a = PREV[ear];
        int b = ear;
        int c = NEXT[ear];
        if (area(a, b, c) >= 0) return false;
        double ax = X[a], bx = X[b], cx = X[c];
        double ay = Y[a], by = Y[b], cy = Y[c];
        double x0 = std::min(ax, std::min(bx, cx));
        double y0 = std::min(ay, std::min(by, cy));
        double x1 = std::max(ax, std::max(bx, cx));
        double y1 = std::max(ay, std::max(by, cy));
        uint32_t minZ = zOrder(x0, y0, minX, minY, invSize);
        uint32_t maxZ = zOrder(x1, y1, minX, minY, invSize);
        int p = PREVZ[ear];
        int n = NEXTZ[ear];
        while (p != NIL && Z[p] >= minZ && n != NIL && Z[n] <= maxZ) {
            if (X[p] >= x0 && X[p] <= x1 && Y[p] >= y0 && Y[p] <= y1 && p != a && p != c &&
                pointInTriangle(ax, ay, bx, by, cx, cy, X[p], Y[p]) && area(PREV[p], p, NEXT[p]) >= 0)
                return false;
            p = PREVZ[p];
            if (X[n] >= x0 && X[n] <= x1 && Y[n] >= y0 && Y[n] <= y1 && n != a && n != c &&
                pointInTriangle(ax, ay, bx, by, cx, cy, X[n], Y[n]) && area(PREV[n], n, NEXT[n]) >= 0)
                return false;
            n = NEXTZ[n];
        }
        while (p != NIL && Z[p] >= minZ) {
            if (X[p] >= x0 && X[p] <= x1 && Y[p] >= y0 && Y[p] <= y1 && p != a && p != c &&
                pointInTriangle(ax, ay, bx, by, cx, cy, X[p], Y[p]) && area(PREV[p], p, NEXT[p]) >= 0)
                return false;
            p = PREVZ[p];
        }
        while (n != NIL && Z[n] <= maxZ) {
            if (X[n] >= x0 && X[n] <= x1 && Y[n] >= y0 && Y[n] <= y1 && n != a && n != c &&
                pointInTriangle(ax, ay, bx, by, cx, cy, X[n], Y[n]) && area(PREV[n], n, NEXT[n]) >= 0)
                return false;
            n = NEXTZ[n];
        }
        return true;
    }

    int cureLocalIntersections(int start) {
        int p = start;
        do {
            int a = PREV[p];
            int b = NEXT[NEXT[p]];
            if (!equalsNodes(a, b) && intersects(a, p, NEXT[p], b) && locallyInside(a, b) && locallyInside(b, a)) {
                tris.push_back(I[a]);
                tris.push_back(I[p]);
                tris.push_back(I[b]);
                removeNode(p);
                removeNode(NEXT[p]);
                start = b;
                p = b;
            }
            p = NEXT[p];
        } while (p != start);
        return filterPoints(p);
    }

    void splitEarcut(int start, double minX, double minY, double invSize, bool useZ) {
        int a = start;
        do {
            int b = NEXT[NEXT[a]];
            while (b != PREV[a]) {
                if (I[a] != I[b] && isValidDiagonal(a, b)) {
                    int c = splitPolygon(a, b);
                    a = filterPoints(a, NEXT[a]);
                    c = filterPoints(c, NEXT[c]);
                    earcutLinked(a, minX, minY, invSize, useZ, 0);
                    earcutLinked(c, minX, minY, invSize, useZ, 0);
                    return;
                }
                b = NEXT[b];
            }
            a = NEXT[a];
        } while (a != start);
    }

    int eliminateHoles(const std::vector<std::vector<Vec2> >& rings, const std::vector<int>& starts, int outer) {
        std::vector<int> queue;
        for (size_t k = 1; k < rings.size(); k++) {
            int lst = linkedList(rings[k], starts[k - 1], false);
            if (lst == NIL) continue;
            if (lst == NEXT[lst]) STEINER[lst] = 1;
            queue.push_back(getLeftmost(lst));
        }
        std::stable_sort(queue.begin(), queue.end(), [this](int a, int b) { return X[a] < X[b]; });
        for (size_t i = 0; i < queue.size(); i++) outer = eliminateHole(queue[i], outer);
        return outer;
    }

    int eliminateHole(int hole, int outer) {
        int bridge = findHoleBridge(hole, outer);
        if (bridge == NIL) return outer;
        int bridgeReverse = splitPolygon(bridge, hole);
        filterPoints(bridgeReverse, NEXT[bridgeReverse]);
        return filterPoints(bridge, NEXT[bridge]);
    }

    int findHoleBridge(int hole, int outer) {
        int p = outer;
        double hx = X[hole];
        double hy = Y[hole];
        double qx = -std::numeric_limits<double>::infinity();
        int m = NIL;
        do {
            int pn = NEXT[p];
            if (hy <= Y[p] && hy >= Y[pn] && Y[pn] != Y[p]) {
                double x = X[p] + (hy - Y[p]) * (X[pn] - X[p]) / (Y[pn] - Y[p]);
                if (x <= hx && x > qx) {
                    qx = x;
                    m = X[p] < X[pn] ? p : pn;
                    if (x == hx) return m;
                }
            }
            p = pn;
        } while (p != outer);
        if (m == NIL) return NIL;
        int stop = m;
        double mx = X[m];
        double my = Y[m];
        double tanMin = std::numeric_limits<double>::infinity();
        p = m;
        do {
            if (hx >= X[p] && X[p] >= mx && hx != X[p] &&
                pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, X[p], Y[p])) {
                double tn = std::fabs(hy - Y[p]) / (hx - X[p]);
                if (locallyInside(p, hole) &&
                    (tn < tanMin || (tn == tanMin && (X[p] > X[m] || (X[p] == X[m] && sectorContainsSector(m, p)))))) {
                    m = p;
                    tanMin = tn;
                }
            }
            p = NEXT[p];
        } while (p != stop);
        return m;
    }

    bool sectorContainsSector(int m, int p) const {
        return area(PREV[m], m, PREV[p]) < 0 && area(NEXT[p], m, NEXT[m]) < 0;
    }

    void indexCurve(int start, double minX, double minY, double invSize) {
        int p = start;
        do {
            if (Z[p] == 0) Z[p] = zOrder(X[p], Y[p], minX, minY, invSize);
            PREVZ[p] = PREV[p];
            NEXTZ[p] = NEXT[p];
            p = NEXT[p];
        } while (p != start);
        NEXTZ[PREVZ[p]] = NIL;
        PREVZ[p] = NIL;
        sortLinked(p);
    }

    int sortLinked(int lst) {
        int inSize = 1;
        int numMerges;
        do {
            int p = lst;
            lst = NIL;
            int tail = NIL;
            numMerges = 0;
            while (p != NIL) {
                numMerges++;
                int q = p;
                int pSize = 0;
                for (int i = 0; i < inSize; i++) {
                    pSize++;
                    q = NEXTZ[q];
                    if (q == NIL) break;
                }
                int qSize = inSize;
                while (pSize > 0 || (qSize > 0 && q != NIL)) {
                    int e;
                    if (pSize != 0 && (qSize == 0 || q == NIL || Z[p] <= Z[q])) {
                        e = p;
                        p = NEXTZ[p];
                        pSize--;
                    } else {
                        e = q;
                        q = NEXTZ[q];
                        qSize--;
                    }
                    if (tail != NIL)
                        NEXTZ[tail] = e;
                    else
                        lst = e;
                    PREVZ[e] = tail;
                    tail = e;
                }
                p = q;
            }
            NEXTZ[tail] = NIL;
            inSize *= 2;
        } while (numMerges > 1);
        return lst;
    }

    static uint32_t zOrder(double x, double y, double minX, double minY, double invSize) {
        uint32_t xi = static_cast<uint32_t>((x - minX) * invSize);
        uint32_t yi = static_cast<uint32_t>((y - minY) * invSize);
        xi = (xi | (xi << 8)) & 0x00FF00FFu;
        xi = (xi | (xi << 4)) & 0x0F0F0F0Fu;
        xi = (xi | (xi << 2)) & 0x33333333u;
        xi = (xi | (xi << 1)) & 0x55555555u;
        yi = (yi | (yi << 8)) & 0x00FF00FFu;
        yi = (yi | (yi << 4)) & 0x0F0F0F0Fu;
        yi = (yi | (yi << 2)) & 0x33333333u;
        yi = (yi | (yi << 1)) & 0x55555555u;
        return xi | (yi << 1);
    }

    int getLeftmost(int start) const {
        int p = start;
        int leftmost = start;
        do {
            if (X[p] < X[leftmost] || (X[p] == X[leftmost] && Y[p] < Y[leftmost])) leftmost = p;
            p = NEXT[p];
        } while (p != start);
        return leftmost;
    }

    static bool pointInTriangle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
        return (cx - px) * (ay - py) >= (ax - px) * (cy - py) &&
               (ax - px) * (by - py) >= (bx - px) * (ay - py) &&
               (bx - px) * (cy - py) >= (cx - px) * (by - py);
    }

    bool isValidDiagonal(int a, int b) const {
        int an = NEXT[a], ap = PREV[a];
        return I[an] != I[b] && I[ap] != I[b] && !intersectsPolygon(a, b) &&
               ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) &&
                 (area(ap, a, PREV[b]) != 0 || area(a, PREV[b], b) != 0)) ||
                (equalsNodes(a, b) && area(ap, a, an) > 0 && area(PREV[b], b, NEXT[b]) > 0));
    }

    bool intersects(int p1, int q1, int p2, int q2) const {
        int o1 = sign(area(p1, q1, p2));
        int o2 = sign(area(p1, q1, q2));
        int o3 = sign(area(p2, q2, p1));
        int o4 = sign(area(p2, q2, q1));
        if (o1 != o2 && o3 != o4) return true;
        if (o1 == 0 && onSegment(p1, p2, q1)) return true;
        if (o2 == 0 && onSegment(p1, q2, q1)) return true;
        if (o3 == 0 && onSegment(p2, p1, q2)) return true;
        if (o4 == 0 && onSegment(p2, q1, q2)) return true;
        return false;
    }

    bool onSegment(int p, int q, int r) const {
        return X[q] <= std::max(X[p], X[r]) && X[q] >= std::min(X[p], X[r]) &&
               Y[q] <= std::max(Y[p], Y[r]) && Y[q] >= std::min(Y[p], Y[r]);
    }

    bool intersectsPolygon(int a, int b) const {
        int p = a;
        do {
            int pn = NEXT[p];
            if (I[p] != I[a] && I[pn] != I[a] && I[p] != I[b] && I[pn] != I[b] && intersects(p, pn, a, b)) return true;
            p = pn;
        } while (p != a);
        return false;
    }

    bool locallyInside(int a, int b) const {
        int ap = PREV[a], an = NEXT[a];
        if (area(ap, a, an) < 0) return area(a, b, an) >= 0 && area(a, ap, b) >= 0;
        return area(a, b, ap) < 0 || area(a, an, b) < 0;
    }

    bool middleInside(int a, int b) const {
        int p = a;
        bool inside = false;
        double px = (X[a] + X[b]) / 2;
        double py = (Y[a] + Y[b]) / 2;
        do {
            int pn = NEXT[p];
            if (((Y[p] > py) != (Y[pn] > py)) && Y[pn] != Y[p] &&
                (px < (X[pn] - X[p]) * (py - Y[p]) / (Y[pn] - Y[p]) + X[p]))
                inside = !inside;
            p = pn;
        } while (p != a);
        return inside;
    }

    int splitPolygon(int a, int b) {
        int a2 = newNode(I[a], X[a], Y[a]);
        int b2 = newNode(I[b], X[b], Y[b]);
        int an = NEXT[a];
        int bp = PREV[b];
        NEXT[a] = b;
        PREV[b] = a;
        NEXT[a2] = an;
        PREV[an] = a2;
        NEXT[b2] = a2;
        PREV[a2] = b2;
        NEXT[bp] = b2;
        PREV[b2] = bp;
        return b2;
    }
};

}  // namespace coastr
