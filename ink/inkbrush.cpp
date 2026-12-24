/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "inkbrush.h"

#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

/*
 * Feel (smoothing, pressure curves, defaults, grain) follows web/brushes.js of the earlier companion app.
 *
 * Geometry: the smoothed centre line is cut into "runs" at sharp corners. Each run is offset
 * sideways into lanes; the lane ends are lengthened so that a run ends round (which also
 * rounds the corner between two runs). No lane keeps a join sharper than 60 degrees, so
 * miter joins never spike.
 *
 * Opacity below 1: Poppler strokes and blends every ink path on its own (AnnotInk::generateInkAppearance
 * creates no transparency group), so overlapping lanes would darken each other. A translucent
 * stroke is therefore always ONE lane of constant width, for every tool, not only the highlighter.
 */
namespace Ink
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kMinPen = 0.3; // points
constexpr double kMinSpacing = 0.25; // input samples closer than this are one point
constexpr double kStep = 1.0; // longest centre line segment after smoothing
constexpr double kMaxShift = 0.5; // smoothing never moves a sample further
constexpr double kCornerArm = 2.5; // arc length used to measure a corner, so jitter is not a corner
constexpr double kThin = 0.04; // allowed error when thinning lane points
constexpr double kShortest = 0.04; // no lane segment is shorter than this

struct Node {
    QPointF p;
    double pr = 0.5;
};

double length(QPointF v)
{
    return std::hypot(v.x(), v.y());
}

double distance(QPointF a, QPointF b)
{
    return length(b - a);
}

QPointF unit(QPointF v)
{
    const double l = length(v);
    return l > 1e-12 ? v / l : QPointF(1, 0);
}

double cosBetween(QPointF u, QPointF v)
{
    const double l = length(u) * length(v);
    return l > 1e-12 ? QPointF::dotProduct(u, v) / l : 1.0;
}

std::vector<Node> clean(const QList<Sample> &samples)
{
    std::vector<Node> out;
    out.reserve(samples.size());
    Node last;
    bool any = false;
    for (const Sample &s : samples) {
        const double x = s.pos.x();
        const double y = s.pos.y();
        if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e6 || std::abs(y) > 1e6) {
            continue;
        }
        last = {s.pos, std::isfinite(s.pressure) ? std::clamp(s.pressure, 0.0, 1.0) : 0.5};
        any = true;
        if (!out.empty() && distance(out.back().p, last.p) < kMinSpacing) {
            out.back().pr = std::max(out.back().pr, last.pr);
        } else {
            out.push_back(last);
        }
    }
    // the stroke ends exactly under the pen
    if (any && out.size() > 1 && out.back().p != last.p) {
        out.back().p = last.p;
    }
    return out;
}

std::vector<char> findCorners(const std::vector<Node> &pts)
{
    const int n = int(pts.size());
    std::vector<double> cosine(n, 1.0);
    for (int i = 1; i < n - 1; ++i) {
        int j = i - 1;
        for (double len = distance(pts[j].p, pts[i].p); j > 0 && len < kCornerArm; --j) {
            len += distance(pts[j - 1].p, pts[j].p);
        }
        int k = i + 1;
        for (double len = distance(pts[i].p, pts[k].p); k < n - 1 && len < kCornerArm; ++k) {
            len += distance(pts[k].p, pts[k + 1].p);
        }
        cosine[i] = cosBetween(pts[i].p - pts[j].p, pts[k].p - pts[i].p);
    }
    const double limit = std::cos(55.0 * kPi / 180.0);
    std::vector<char> corner(n, 0);
    for (int i = 0; i < n; ++i) {
        // only the sharpest sample of a bend is pinned
        corner[i] = i == 0 || i == n - 1 || (cosine[i] < limit && cosine[i] <= cosine[i - 1] && cosine[i] <= cosine[i + 1]);
    }
    return corner;
}

/** Zero-phase jitter filter (ends stay under the pen) plus curve subdivision of long segments. */
std::vector<Node> smooth(const std::vector<Node> &raw)
{
    const int n = int(raw.size());
    if (n < 2) {
        return raw;
    }
    const std::vector<char> corner = findCorners(raw);
    std::vector<Node> cur = raw;
    for (int pass = 0; pass < 2 && n > 2; ++pass) {
        std::vector<Node> next = cur;
        for (int i = 1; i < n - 1; ++i) {
            const Node &a = cur[i - 1];
            const Node &p = cur[i];
            const Node &b = cur[i + 1];
            next[i].pr = (a.pr + 2 * p.pr + b.pr) / 4;
            if (corner[i]) {
                continue;
            }
            QPointF q = (a.p + 2 * p.p + b.p) / 4;
            const double d = distance(raw[i].p, q);
            if (d > kMaxShift) {
                q = raw[i].p + (q - raw[i].p) * (kMaxShift / d);
            }
            next[i].p = q;
        }
        cur = std::move(next);
    }

    std::vector<Node> out;
    out.reserve(2 * n);
    out.push_back(cur[0]);
    for (int i = 0; i < n - 1; ++i) {
        const Node a = cur[i];
        const Node b = cur[i + 1];
        const double len = distance(a.p, b.p);
        const int steps = int(std::min(400.0, std::ceil(len / kStep)));
        if (steps > 1) {
            // Hermite curve with tangents as long as the segment: no overshoot, sharp at corners
            const auto tangent = [&](int k) {
                const QPointF u = corner[k] ? a.p : cur[k - 1].p;
                const QPointF v = corner[k] ? b.p : cur[k + 1].p;
                return unit(v - u) * len;
            };
            const QPointF m0 = tangent(i);
            const QPointF m1 = tangent(i + 1);
            for (int s = 1; s < steps; ++s) {
                const double t = double(s) / steps;
                const double t2 = t * t;
                const double t3 = t2 * t;
                const QPointF q = (2 * t3 - 3 * t2 + 1) * a.p + (t3 - 2 * t2 + t) * m0 + (-2 * t3 + 3 * t2) * b.p + (t3 - t2) * m1;
                out.push_back({q, a.pr + (b.pr - a.pr) * t});
            }
        }
        out.push_back(b);
    }
    return out;
}

/** Full line width of a tool at a pressure, without nib direction and taper. */
double widthAt(Tool tool, double size, double p)
{
    switch (tool) {
    case Tool::Fountain:
        return size * (0.3 + 1.4 * p);
    case Tool::Pencil:
        return size * (0.7 + 0.45 * p);
    case Tool::Marker:
    case Tool::Highlighter:
        return size;
    case Tool::Ballpoint:
        break;
    }
    return size * (0.86 + 0.28 * p);
}

std::vector<double> widths(Tool tool, double size, const std::vector<Node> &line)
{
    const int n = int(line.size());
    std::vector<double> w(n);
    for (int i = 0; i < n; ++i) {
        w[i] = widthAt(tool, size, line[i].pr);
    }
    if (tool != Tool::Fountain || n < 2) {
        return w;
    }
    std::vector<double> at(n, 0.0);
    for (int i = 1; i < n; ++i) {
        at[i] = at[i - 1] + distance(line[i - 1].p, line[i].p);
    }
    const double total = at[n - 1];
    const double taper = std::min(size * 3, total * 0.4);
    const double nibAngle = -kPi / 4; // nib edge, up-right on a y-down page
    for (int i = 0; i < n; ++i) {
        const QPointF d = line[std::min(n - 1, i + 1)].p - line[std::max(0, i - 1)].p;
        const double nib = 0.5 + 0.5 * std::abs(std::sin(std::atan2(d.y(), d.x()) - nibAngle));
        const double end = std::min(at[i], total - at[i]);
        const double t = taper > 0 && end < taper ? 0.35 + 0.65 * std::sin(end / taper * kPi / 2) : 1.0;
        w[i] *= nib * t;
    }
    return w;
}

double distanceToSegment(QPointF p, QPointF a, QPointF b)
{
    const QPointF d = b - a;
    const double l2 = QPointF::dotProduct(d, d);
    const double t = l2 > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / l2, 0.0, 1.0) : 0.0;
    return distance(p, a + d * t);
}

/** Ramer-Douglas-Peucker: every dropped point stays within @p tolerance of the result. */
QPolygonF thin(const QPolygonF &in, double tolerance)
{
    const int n = int(in.size());
    if (n < 3) {
        return in;
    }
    std::vector<char> keep(n, 0);
    keep[0] = keep[n - 1] = 1;
    std::vector<std::pair<int, int>> todo{{0, n - 1}};
    while (!todo.empty()) {
        const auto [from, to] = todo.back();
        todo.pop_back();
        double worst = tolerance;
        int at = -1;
        for (int i = from + 1; i < to; ++i) {
            const double d = distanceToSegment(in[i], in[from], in[to]);
            if (d > worst) {
                worst = d;
                at = i;
            }
        }
        if (at >= 0) {
            keep[at] = 1;
            todo.push_back({from, at});
            todo.push_back({at, to});
        }
    }
    QPolygonF out;
    for (int i = 0; i < n; ++i) {
        if (keep[i]) {
            out.append(in[i]);
        }
    }
    return out;
}

/** Thins a lane piece and cuts it wherever a miter join could spike. */
void addPiece(QList<QPolygonF> &paths, const QPolygonF &piece)
{
    if (piece.size() < 2) {
        return;
    }
    const QPolygonF line = thin(piece, kThin);
    QPolygonF part;
    part.append(line[0]);
    for (int i = 1; i < line.size(); ++i) {
        if (distance(part.last(), line[i]) < kShortest) {
            continue;
        }
        if (part.size() > 1 && cosBetween(part.last() - part[part.size() - 2], line[i] - part.last()) < 0.5) {
            const QPointF joint = part.last();
            paths.append(part);
            part = QPolygonF();
            part.append(joint);
        }
        part.append(line[i]);
    }
    if (part.size() > 1) {
        paths.append(part);
    }
}

int laneCount(double widest, double pen)
{
    if (widest - pen <= 0.02) {
        return 1;
    }
    // neighbours at most 0.8 pen widths apart, so they overlap
    return int(std::ceil((widest - pen) / (0.8 * pen))) + 1;
}

double laneFraction(int lane, int lanes)
{
    return lanes > 1 ? 2.0 * lane / (lanes - 1) - 1.0 : 0.0;
}

/** How far a lane at @p offset sticks out beyond the end of a line of width @p width, so that the end looks round. */
double capLength(double width, double offset, double pen)
{
    const double r = width / 2;
    const double o = std::abs(offset) + pen / 4;
    return std::max(std::sqrt(std::max(0.0, r * r - o * o)), kShortest);
}

void addDot(Lanes &lanes, QPointF p, double width)
{
    const double w = std::max(width, 0.6);
    const int count = laneCount(w, lanes.penWidth);
    for (int lane = 0; lane < count; ++lane) {
        const double o = laneFraction(lane, count) * std::max(0.0, (w - lanes.penWidth) / 2);
        const double e = capLength(w, o, lanes.penWidth);
        lanes.paths.append(QPolygonF() << p + QPointF(-e, o) << p + QPointF(e, o));
    }
}

/** Unit tangent at every point of a run. */
std::vector<QPointF> tangents(const std::vector<Node> &run)
{
    const int n = int(run.size());
    std::vector<QPointF> t(n);
    for (int i = 0; i < n; ++i) {
        const QPointF before = i > 0 ? unit(run[i].p - run[i - 1].p) : QPointF();
        const QPointF after = i < n - 1 ? unit(run[i + 1].p - run[i].p) : QPointF();
        t[i] = unit(before + after);
    }
    return t;
}

void addRun(Lanes &lanes, const std::vector<Node> &run, const std::vector<double> &w, int count, bool roundStart, bool roundEnd)
{
    const int n = int(run.size());
    const double pen = lanes.penWidth;
    const std::vector<QPointF> t = tangents(run);
    for (int lane = 0; lane < count; ++lane) {
        const double f = laneFraction(lane, count);
        const auto offset = [&](int i) {
            return f * std::max(0.0, (w[i] - pen) / 2);
        };
        const auto point = [&](int i) {
            return run[i].p + QPointF(-t[i].y(), t[i].x()) * offset(i);
        };
        QPolygonF piece;
        if (roundStart) {
            piece.append(point(0) - t[0] * capLength(w[0], offset(0), pen));
        }
        piece.append(point(0));
        for (int i = 1; i < n; ++i) {
            const QPointF q = point(i);
            // inside a bend tighter than the offset the lane would run backwards: cut it there
            if (QPointF::dotProduct(q - piece.last(), run[i].p - run[i - 1].p) <= 0) {
                addPiece(lanes.paths, piece);
                piece = QPolygonF();
            }
            piece.append(q);
        }
        if (roundEnd) {
            piece.append(piece.last() + t[n - 1] * capLength(w[n - 1], offset(n - 1), pen));
        }
        addPiece(lanes.paths, piece);
    }
}

quint32 hashBits(quint32 a, quint32 b, quint32 c)
{
    quint32 h = (a * 0x27d4eb2dU) ^ ((b + 0x165667b1U) * 0x85ebca6bU) ^ ((c + 7U) * 0xc2b2ae35U);
    h = (h ^ (h >> 15)) * 0x2c1b3c6dU;
    h = (h ^ (h >> 12)) * 0x297a2d39U;
    return h ^ (h >> 15);
}

/** Deterministic noise in [0, 1). */
double noise(quint32 a, quint32 b, quint32 c)
{
    return hashBits(a, b, c) / 4294967296.0;
}

std::vector<Node> resample(const std::vector<Node> &pts, double step)
{
    std::vector<Node> out{pts.front()};
    double need = step;
    for (size_t i = 1; i < pts.size(); ++i) {
        Node a = pts[i - 1];
        const Node b = pts[i];
        double len = distance(a.p, b.p);
        while (len >= need) {
            const double t = need / len;
            a = {a.p + (b.p - a.p) * t, a.pr + (b.pr - a.pr) * t};
            out.push_back(a);
            len -= need;
            need = step;
        }
        need -= len;
    }
    if (distance(out.back().p, pts.back().p) > 0.05) {
        out.push_back(pts.back());
    }
    return out;
}

/** Graphite grain: lanes with gaps, more of them the lighter the pressure, slightly uneven. */
void addPencilRun(Lanes &lanes, const std::vector<Node> &run, double size, quint32 seed, quint32 &index)
{
    const std::vector<Node> s = resample(run, 1.2);
    const int n = int(s.size());
    if (n < 2) {
        return;
    }
    const double pen = lanes.penWidth;
    const int count = laneCount(widthAt(Tool::Pencil, size, 1.0), pen);
    const std::vector<QPointF> t = tangents(s);
    for (int lane = 0; lane < count; ++lane) {
        const double f = laneFraction(lane, count);
        const bool inner = std::abs(f) < 0.6;
        const auto at = [&](int i) {
            const double w = widthAt(Tool::Pencil, size, s[i].pr);
            const double jitter = (noise(seed, index + i, lane + 11) - 0.5) * 0.35 * pen;
            const double o = f * std::max(0.0, (w - pen) / 2) + jitter;
            return s[i].p + QPointF(-t[i].y(), t[i].x()) * o;
        };
        QPolygonF piece;
        for (int i = 0; i < n - 1; ++i) {
            const double p = (s[i].pr + s[i + 1].pr) / 2;
            const double cover = inner ? 0.68 + 0.3 * p : 0.4 + 0.5 * p;
            const bool always = lane == count / 2 && (i == 0 || i == n - 2);
            if (!always && noise(seed, index + i, lane + 1) > cover) {
                addPiece(lanes.paths, piece);
                piece = QPolygonF();
                continue;
            }
            if (piece.isEmpty()) {
                piece.append(at(i));
            }
            const QPointF q = at(i + 1);
            if (QPointF::dotProduct(q - piece.last(), s[i + 1].p - s[i].p) <= 0) {
                addPiece(lanes.paths, piece);
                piece = QPolygonF();
            }
            piece.append(q);
        }
        addPiece(lanes.paths, piece);
    }
    index += quint32(n);
}

/** The single highlighter lane: sharp turns become a few gentle ones, so no join folds or spikes. */
QPolygonF highlighterPath(const std::vector<Node> &line)
{
    QPolygonF raw;
    for (const Node &node : line) {
        raw.append(node.p);
    }
    const QPolygonF thinned = thin(raw, kThin);
    QPolygonF spaced;
    spaced.append(thinned.first());
    for (int i = 1; i < thinned.size(); ++i) {
        if (distance(spaced.last(), thinned[i]) >= 1.0) {
            spaced.append(thinned[i]);
        } else if (i == thinned.size() - 1) {
            if (spaced.size() > 1) {
                spaced.last() = thinned[i];
            } else {
                spaced.append(thinned[i]);
            }
        }
    }

    QPolygonF out;
    out.append(spaced.first());
    for (int i = 1; i < spaced.size(); ++i) {
        const QPointF v = spaced[i];
        if (i < spaced.size() - 1) {
            const QPointF in = unit(v - out.last());
            const QPointF next = unit(spaced[i + 1] - v);
            out.append(v);
            const double turn = std::atan2(in.x() * next.y() - in.y() * next.x(), QPointF::dotProduct(in, next));
            if (std::abs(turn) > 40.0 * kPi / 180.0) {
                const int steps = int(std::ceil(std::abs(turn) / (30.0 * kPi / 180.0)));
                QPointF q = v;
                for (int s = 1; s < steps; ++s) {
                    const double a = turn * s / steps;
                    q += QPointF(in.x() * std::cos(a) - in.y() * std::sin(a), in.x() * std::sin(a) + in.y() * std::cos(a)) * 0.08;
                    out.append(q);
                }
            }
        } else {
            out.append(v);
        }
    }
    return out;
}

double cross(QPointF u, QPointF v)
{
    return u.x() * v.y() - u.y() * v.x();
}

/**
 * The part of the segment c-d within @p r of the segment a-b, as positions from 0 (c) to 1 (d).
 * That region is convex, so it is always one part.
 */
bool coveredPart(QPointF c, QPointF d, QPointF a, QPointF b, double r, double *begin, double *end)
{
    const QPointF v = d - c;
    double low = 2;
    double high = -1;
    const auto disc = [&](QPointF centre) {
        const QPointF w = c - centre;
        const double vv = QPointF::dotProduct(v, v);
        const double wv = QPointF::dotProduct(w, v);
        const double rest = QPointF::dotProduct(w, w) - r * r;
        if (vv <= 0) {
            if (rest <= 0) {
                low = 0;
                high = 1;
            }
            return;
        }
        const double discriminant = wv * wv - vv * rest;
        if (discriminant > 0) {
            const double root = std::sqrt(discriminant);
            low = std::min(low, (-wv - root) / vv);
            high = std::max(high, (-wv + root) / vv);
        }
    };
    disc(a);
    disc(b);

    // the rectangle between the two discs
    const double length = distance(a, b);
    if (length > 0) {
        const QPointF u = (b - a) / length;
        double from = 0;
        double to = 1;
        const auto clip = [&](double start, double step, double min, double max) {
            if (step == 0) {
                if (start < min || start > max) {
                    from = 2;
                }
                return;
            }
            const auto [first, last] = std::minmax({(min - start) / step, (max - start) / step});
            from = std::max(from, first);
            to = std::min(to, last);
        };
        clip(QPointF::dotProduct(c - a, u), QPointF::dotProduct(v, u), 0, length);
        clip(cross(u, c - a), cross(u, v), -r, r);
        if (from <= to) {
            low = std::min(low, from);
            high = std::max(high, to);
        }
    }

    *begin = std::max(low, 0.0);
    *end = std::min(high, 1.0);
    return *begin < *end;
}

/** Cuts a polyline. Pieces shorter than @p shortest are crumbs and dropped. */
template<typename Line, typename Position, typename Mix>
bool cut(const Line &line, QPointF a, QPointF b, double r, double shortest, QList<Line> *pieces, Position position, Mix mix)
{
    if (line.size() == 1) {
        return distanceToSegment(position(line.first()), a, b) <= r;
    }
    bool any = false;
    Line current;
    const auto close = [&]() {
        double length = 0;
        for (qsizetype i = 1; i < current.size(); ++i) {
            length += distance(position(current[i - 1]), position(current[i]));
        }
        if (length >= shortest) {
            pieces->append(current);
        }
        current.clear();
    };
    for (qsizetype i = 1; i < line.size(); ++i) {
        const auto &c = line[i - 1];
        const auto &d = line[i];
        double begin = 0;
        double end = 0;
        if (!coveredPart(position(c), position(d), a, b, r, &begin, &end)) {
            if (current.isEmpty()) {
                current.append(c);
            }
            current.append(d);
            continue;
        }
        any = true;
        if (begin > 0) {
            if (current.isEmpty()) {
                current.append(c);
            }
            current.append(mix(c, d, begin));
        }
        close();
        if (end < 1) {
            current.append(mix(c, d, end));
            current.append(d);
        }
    }
    if (any) {
        close();
    }
    return any;
}

/** A transparent square of @p side logical pixels for a cursor. */
QImage cursorImage(int side, qreal dpr)
{
    const int pixels = int(std::ceil(side * dpr));
    QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(Qt::transparent);
    return image;
}
}

QString toolId(Tool tool)
{
    switch (tool) {
    case Tool::Fountain:
        return QStringLiteral("fountain");
    case Tool::Pencil:
        return QStringLiteral("pencil");
    case Tool::Marker:
        return QStringLiteral("marker");
    case Tool::Highlighter:
        return QStringLiteral("highlighter");
    case Tool::Ballpoint:
        break;
    }
    return QStringLiteral("ballpoint");
}

Tool toolFromId(const QString &id)
{
    for (const Tool tool : {Tool::Fountain, Tool::Pencil, Tool::Marker, Tool::Highlighter}) {
        if (id == toolId(tool)) {
            return tool;
        }
    }
    return Tool::Ballpoint;
}

Brush defaultBrush(Tool tool)
{
    Brush brush;
    brush.tool = tool;
    switch (tool) {
    case Tool::Ballpoint:
        brush.size = 1.2;
        break;
    case Tool::Fountain:
        brush.color = QColor(0x11, 0x11, 0x11);
        brush.size = 1.8;
        break;
    case Tool::Pencil:
        brush.color = QColor(0x59, 0x59, 0x59); // graphite grey, opaque: see the note on opacity above
        brush.size = 1.8;
        break;
    case Tool::Marker:
        brush.color = QColor(0xc6, 0x28, 0x28);
        brush.size = 4;
        break;
    case Tool::Highlighter:
        brush.color = QColor(0xff, 0xe6, 0x00);
        brush.size = 12;
        brush.opacity = 0.4;
        break;
    }
    return brush;
}

QList<double> standardSizes(Tool tool)
{
    switch (tool) {
    case Tool::Fountain:
        return {1.2, 1.8, 2.6, 3.6};
    case Tool::Pencil:
        return {1.2, 1.8, 2.6, 3.8};
    case Tool::Marker:
        return {2.5, 4, 6, 9};
    case Tool::Highlighter:
        return {8, 12, 18, 26};
    case Tool::Ballpoint:
        break;
    }
    return {0.8, 1.2, 1.8, 2.6};
}

Lanes makeLanes(const Brush &brush, const QList<Sample> &samples)
{
    Lanes lanes;
    const Tool tool = brush.tool;
    const double size = std::isfinite(brush.size) && brush.size > 0 ? std::min(brush.size, 200.0) : defaultBrush(tool).size;
    if (tool == Tool::Highlighter) {
        lanes.penWidth = std::max(kMinPen, size);
    } else {
        lanes.penWidth = std::max(kMinPen, size * (tool == Tool::Pencil ? 0.28 : 0.25));
    }

    const std::vector<Node> raw = clean(samples);
    if (raw.empty()) {
        return lanes;
    }
    const std::vector<Node> line = smooth(raw);
    const bool singleLane = tool == Tool::Highlighter || brush.opacity < 0.995;

    double total = 0;
    double pressure = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        total += i > 0 ? distance(line[i - 1].p, line[i].p) : 0.0;
        pressure = std::max(pressure, line[i].pr);
    }
    if (total < 0.5) {
        const QPointF p = line.front().p;
        if (singleLane && tool != Tool::Highlighter) {
            const double w = std::max(widthAt(tool, size, pressure), 0.6);
            lanes.penWidth = w;
            lanes.paths.append(QPolygonF() << p - QPointF(w / 2, 0) << p + QPointF(w / 2, 0));
        } else if (tool == Tool::Highlighter) {
            // an upright bar: half as wide as it is high
            lanes.paths.append(QPolygonF() << p - QPointF(size / 4, 0) << p + QPointF(size / 4, 0));
        } else {
            addDot(lanes, p, widthAt(tool, size, pressure) * (tool == Tool::Pencil ? 0.8 : 1.0));
        }
        return lanes;
    }

    if (tool == Tool::Highlighter) {
        lanes.paths.append(highlighterPath(line));
        return lanes;
    }

    const int n = int(line.size());
    const std::vector<double> w = widths(tool, size, line);
    if (singleLane) {
        double sum = 0;
        for (const double value : w) {
            sum += value;
        }
        lanes.penWidth = std::max(kMinPen, sum / n);
        lanes.paths.append(highlighterPath(line));
        return lanes;
    }
    const int count = laneCount(*std::max_element(w.begin(), w.end()), lanes.penWidth);
    // the first valid sample does not change while the stroke grows, so neither does the grain
    const quint32 seed = hashBits(quint32(qint64(std::llround(raw.front().p.x() * 100))), quint32(qint64(std::llround(raw.front().p.y() * 100))), 1U);
    quint32 grainIndex = 0;
    const double cornerCos = std::cos(40.0 * kPi / 180.0);

    int start = 0;
    for (int i = 1; i < n; ++i) {
        const bool last = i == n - 1;
        if (!last && cosBetween(line[i].p - line[i - 1].p, line[i + 1].p - line[i].p) >= cornerCos) {
            continue;
        }
        const std::vector<Node> run(line.begin() + start, line.begin() + i + 1);
        if (tool == Tool::Pencil) {
            addPencilRun(lanes, run, size, seed, grainIndex);
        } else {
            const std::vector<double> runWidths(w.begin() + start, w.begin() + i + 1);
            // the fountain pen tapers at the two ends of the stroke, corners in between are round
            const bool fountain = tool == Tool::Fountain;
            addRun(lanes, run, runWidths, count, !fountain || start > 0, !fountain || !last);
        }
        start = i;
    }

    if (lanes.paths.isEmpty()) {
        addDot(lanes, line.front().p, widthAt(tool, size, pressure));
    }
    return lanes;
}

QRectF boundingRect(const Lanes &lanes)
{
    bool any = false;
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
    for (const QPolygonF &path : lanes.paths) {
        for (const QPointF &p : path) {
            left = any ? std::min(left, p.x()) : p.x();
            right = any ? std::max(right, p.x()) : p.x();
            top = any ? std::min(top, p.y()) : p.y();
            bottom = any ? std::max(bottom, p.y()) : p.y();
            any = true;
        }
    }
    if (!any) {
        return QRectF();
    }
    // a miter join of at most 60 degrees reaches 0.58 pen widths from its point
    const double margin = 0.6 * lanes.penWidth;
    return QRectF(left - margin, top - margin, right - left + 2 * margin, bottom - top + 2 * margin);
}

void paint(QPainter &painter, const Brush &brush, const Lanes &lanes)
{
    QPainterPath path;
    for (const QPolygonF &lane : lanes.paths) {
        path.addPolygon(lane); // adds an open subpath
    }
    QColor color = brush.color;
    color.setAlphaF(float(std::clamp(brush.opacity, 0.0, 1.0)));
    QPen pen(color, lanes.penWidth, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin);
    pen.setMiterLimit(5.0); // Qt counts from the join point: the same as the PDF default of 10

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.strokePath(path, pen); // one call: overlapping lanes are blended once
    painter.restore();
}

bool erase(Lanes *lanes, QPointF a, QPointF b, double radius)
{
    // a wide highlighter lane is gone as soon as the eraser is on it, not only on its centre line
    const double r = std::max(radius, lanes->penWidth / 2);
    const QRectF reach = QRectF(a, b).normalized().adjusted(-r, -r, r, r);
    QList<QPolygonF> left;
    bool any = false;
    for (const QPolygonF &path : std::as_const(lanes->paths)) {
        const QRectF box = path.boundingRect();
        const bool near = box.left() <= reach.right() && box.right() >= reach.left() && box.top() <= reach.bottom() && box.bottom() >= reach.top();
        const auto position = [](QPointF p) { return p; };
        const auto mix = [](QPointF p, QPointF q, double t) { return p + (q - p) * t; };
        if (near && cut(path, a, b, r, 0.2, &left, position, mix)) {
            any = true;
        } else {
            left.append(path);
        }
    }
    if (any) {
        lanes->paths = left;
    }
    return any;
}

bool erase(const Brush &brush, const QList<Sample> &samples, QPointF a, QPointF b, double radius, QList<QList<Sample>> *pieces)
{
    // the lanes made from a piece end round, half a width beyond its last sample; a highlighter ends flat
    const double r = brush.tool == Tool::Highlighter ? std::max(radius, brush.size / 2) : radius + brush.size / 2;
    const auto position = [](const Sample &s) { return s.pos; };
    const auto mix = [](const Sample &s, const Sample &e, double t) { return Sample {s.pos + (e.pos - s.pos) * t, s.pressure + (e.pressure - s.pressure) * t}; };
    pieces->clear();
    return cut(samples, a, b, r, 0.5, pieces, position, mix);
}

QCursor nibCursor(const Brush &brush, double pixelsPerPoint, qreal devicePixelRatio)
{
    const qreal dpr = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
    const bool bar = brush.tool == Tool::Highlighter;
    double size = brush.size * pixelsPerPoint; // logical pixels
    size = std::isfinite(size) ? std::clamp(size, 5.0, bar ? 96.0 : 64.0) : 5.0;
    const double width = bar ? std::max(4.0, size / 3) : size;

    const int side = 2 * (int(std::ceil(size / 2)) + 3);
    QImage image = cursorImage(side, dpr);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QRectF nib((side - width) / 2, (side - size) / 2, width, size);
        const auto draw = [&](double grow) {
            const QRectF r = nib.adjusted(-grow, -grow, grow, grow);
            if (bar) {
                painter.drawRect(r);
            } else {
                painter.drawEllipse(r);
            }
        };
        QColor color = brush.color;
        color.setAlphaF(float(std::clamp(brush.opacity, 0.5, 1.0))); // stays visible
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        draw(0);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(255, 255, 255, 230), 1.0));
        draw(0.5);
        painter.setPen(QPen(QColor(0, 0, 0, 170), 1.0));
        draw(1.5);
    }
    return QCursor(QPixmap::fromImage(image), side / 2, side / 2);
}

QCursor eraserCursor(double radiusPixels, qreal devicePixelRatio)
{
    const qreal dpr = devicePixelRatio > 0 ? devicePixelRatio : 1.0;
    const double r = std::isfinite(radiusPixels) ? std::clamp(radiusPixels, 2.5, 126.0) : 8.0;
    const int side = 2 * (int(std::ceil(r)) + 3);
    QImage image = cursorImage(side, dpr);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        const QPointF centre(side / 2.0, side / 2.0);
        painter.setPen(QPen(QColor(255, 255, 255, 230), 1.5));
        painter.drawEllipse(centre, r, r);
        painter.setPen(QPen(QColor(0, 0, 0, 180), 1.0));
        painter.drawEllipse(centre, r + 1.2, r + 1.2);
    }
    return QCursor(QPixmap::fromImage(image), side / 2, side / 2);
}
}
