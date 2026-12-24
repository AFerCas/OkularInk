/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "shapes.h"

#include <QLineF>
#include <QRectF>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

/**
 * How it works: the stroke is resampled evenly. If its ends meet, an ellipse, a rectangle and a triangle are
 * fitted, and the best one is taken if the stroke stays close to it, goes round exactly once and is about as
 * long as its outline. An open stroke can be a line or an arrow (a straight shaft, then two barbs).
 * All limits are relative to the size of the stroke, sizes are in points.
 */
namespace Ink
{
namespace
{
using Points = std::vector<QPointF>;

constexpr double kPi = 3.14159265358979323846;
constexpr int kCount = 96; // points after resampling
constexpr double kStep = 2.0; // distance of the samples in the result
constexpr double kShortestLine = 14.0;
constexpr double kSmallest = 20.0; // closed shapes and arrows: smaller ones are more likely letters
constexpr double kWorstFit = 0.05; // mean distance from the outline, relative to the size

double length(QPointF v)
{
    return std::hypot(v.x(), v.y());
}

double cross(QPointF a, QPointF b)
{
    return a.x() * b.y() - a.y() * b.x();
}

QPointF direction(double angle)
{
    return {std::cos(angle), std::sin(angle)};
}

QPointF normal(QPointF u)
{
    return {-u.y(), u.x()};
}

double pathLength(const Points &p)
{
    double sum = 0;
    for (size_t i = 1; i < p.size(); ++i) {
        sum += length(p[i] - p[i - 1]);
    }
    return sum;
}

QSizeF extent(const Points &p)
{
    double left = p[0].x();
    double right = left;
    double top = p[0].y();
    double bottom = top;
    for (const QPointF &q : p) {
        left = std::min(left, q.x());
        right = std::max(right, q.x());
        top = std::min(top, q.y());
        bottom = std::max(bottom, q.y());
    }
    return {right - left, bottom - top};
}

double distanceToSegment(QPointF p, QPointF a, QPointF b)
{
    const QPointF d = b - a;
    const double l2 = QPointF::dotProduct(d, d);
    const double t = l2 > 0 ? std::clamp(QPointF::dotProduct(p - a, d) / l2, 0.0, 1.0) : 0.0;
    return length(p - a - d * t);
}

double median(std::vector<double> values)
{
    const auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/** Without broken samples and without the clusters where the pen rested. */
Points clean(const QList<Sample> &samples)
{
    Points p;
    for (const Sample &s : samples) {
        const QPointF q = s.pos;
        if (std::isfinite(q.x()) && std::isfinite(q.y()) && std::abs(q.x()) < 1e6 && std::abs(q.y()) < 1e6 && (p.empty() || length(q - p.back()) > 0.05)) {
            p.push_back(q);
        }
    }
    if (p.size() < 2) {
        return p;
    }
    const QSizeF size = extent(p);
    const double rest = std::clamp(0.02 * std::hypot(size.width(), size.height()), 1.0, 2.0);
    const auto dropCluster = [&]() { // at the end
        const QPointF last = p.back();
        size_t from = p.size() - 1;
        while (from > 0 && length(p[from - 1] - last) < rest) {
            --from;
        }
        QPointF centre;
        for (size_t i = from; i < p.size(); ++i) {
            centre += p[i];
        }
        centre /= double(p.size() - from);
        p.resize(from);
        p.push_back(centre);
    };
    dropCluster();
    std::reverse(p.begin(), p.end());
    dropCluster();
    std::reverse(p.begin(), p.end());
    return p;
}

Points resample(const Points &p, int count)
{
    const double step = pathLength(p) / (count - 1);
    Points out {p.front()};
    double need = step;
    for (size_t i = 1; i < p.size(); ++i) {
        QPointF a = p[i - 1];
        double left = length(p[i] - a);
        while (left >= need && int(out.size()) < count - 1) {
            a += (p[i] - a) * (need / left);
            out.push_back(a);
            left -= need;
            need = step;
        }
        need -= left;
    }
    out.push_back(p.back());
    return out;
}

/** Straight line through points: a point on it and its direction. */
struct Fit {
    QPointF at;
    QPointF u;
};

Fit fitLine(const Points &p)
{
    QPointF c;
    for (const QPointF &q : p) {
        c += q;
    }
    c /= double(p.size());
    double xx = 0;
    double xy = 0;
    double yy = 0;
    for (const QPointF &q : p) {
        const QPointF d = q - c;
        xx += d.x() * d.x();
        xy += d.x() * d.y();
        yy += d.y() * d.y();
    }
    return {c, direction(0.5 * std::atan2(2 * xy, xx - yy))};
}

/** The angle, or the nearest multiple of @p unit if it is not further than @p limit. */
double snapped(double angle, double unit, double limit)
{
    const double nearest = std::round(angle / unit) * unit;
    return std::abs(angle - nearest) <= limit ? nearest : angle;
}

double degrees(double value)
{
    return value * kPi / 180.0;
}

QList<Sample> polyline(const Points &corners, double pressure)
{
    QList<Sample> out {{corners.front(), pressure}};
    for (size_t i = 1; i < corners.size(); ++i) {
        const QPointF a = corners[i - 1];
        const QPointF b = corners[i];
        const int steps = std::clamp(int(std::ceil(length(b - a) / kStep)), 1, 2000);
        for (int s = 1; s <= steps; ++s) {
            out.append({a + (b - a) * (double(s) / steps), pressure});
        }
    }
    return out;
}

// ---- open strokes

void snapSegment(QPointF *a, QPointF *b, QPointF pivot)
{
    const QPointF d = *b - *a;
    const double angle = std::atan2(d.y(), d.x());
    const double turn = snapped(angle, degrees(45), degrees(4)) - angle;
    const auto turned = [&](QPointF p) {
        const QPointF v = p - pivot;
        return pivot + v * std::cos(turn) + normal(v) * std::sin(turn);
    };
    *a = turned(*a);
    *b = turned(*b);
}

bool isStraight(const Points &p, double tolerance)
{
    const double chord = length(p.back() - p.front());
    if (chord <= 0 || pathLength(p) > 1.08 * chord) {
        return false;
    }
    return std::all_of(p.begin(), p.end(), [&](QPointF q) { return distanceToSegment(q, p.front(), p.back()) <= tolerance * chord; });
}

ShapeResult line(const Points &p, double pressure)
{
    if (length(p.back() - p.front()) < kShortestLine || !isStraight(p, 0.05)) {
        return {};
    }
    const Fit fit = fitLine(p);
    QPointF a = fit.at + fit.u * QPointF::dotProduct(p.front() - fit.at, fit.u);
    QPointF b = fit.at + fit.u * QPointF::dotProduct(p.back() - fit.at, fit.u);
    snapSegment(&a, &b, (a + b) / 2);
    return {Shape::Line, {polyline({a, b}, pressure)}};
}

/** Ramer-Douglas-Peucker: indices of the corners. */
void corners(const Points &p, size_t from, size_t to, double tolerance, std::vector<size_t> *out)
{
    size_t worst = from;
    double most = tolerance;
    for (size_t i = from + 1; i < to; ++i) {
        const double d = distanceToSegment(p[i], p[from], p[to]);
        if (d > most) {
            most = d;
            worst = i;
        }
    }
    if (worst != from) {
        corners(p, from, worst, tolerance, out);
        corners(p, worst, to, tolerance, out);
    } else {
        out->push_back(to);
    }
}

ShapeResult arrow(const Points &p, double pressure)
{
    const QSizeF size = extent(p);
    const double diagonal = std::hypot(size.width(), size.height());
    if (diagonal < kSmallest) {
        return {};
    }
    std::vector<size_t> at {0};
    corners(p, 0, p.size() - 1, std::max(0.8, 0.03 * diagonal), &at);
    const int n = int(at.size());
    // after the tip: barb, back to the tip, other barb; or barb and straight across to the other barb
    for (const int tail : {3, 2}) {
        const int t = n - 1 - tail;
        if (t < 1 || t > 6) { // a shaky shaft has corners of its own
            continue;
        }
        const Points shaft(p.begin(), p.begin() + at[t] + 1);
        if (!isStraight(shaft, 0.07)) {
            continue;
        }
        const QPointF start = shaft.front();
        const QPointF tip = shaft.back();
        const double whole = length(tip - start);
        const QPointF back = (start - tip) / whole;
        const QPointF first = p[at[t + 1]] - tip;
        const QPointF second = p[at[n - 1]] - tip;
        if (tail == 3 && length(p[at[t + 2]] - tip) > 0.4 * std::max(length(first), length(second))) {
            continue;
        }
        const double one = std::atan2(cross(back, first), QPointF::dotProduct(back, first));
        const double two = std::atan2(cross(back, second), QPointF::dotProduct(back, second));
        const auto barb = [whole](QPointF v, double angle) {
            return length(v) >= 0.06 * whole && length(v) <= 0.6 * whole && length(v) >= 3 && std::abs(angle) > degrees(10) && std::abs(angle) < degrees(75);
        };
        const double longer = std::max(length(first), length(second));
        const double shorter = std::min(length(first), length(second));
        if (!barb(first, one) || !barb(second, two) || one * two > 0 || longer > 2.5 * shorter) {
            continue;
        }
        QPointF a = start;
        QPointF b = tip;
        snapSegment(&a, &b, start);
        const QPointF u = (a - b) / whole;
        const double open = std::clamp((std::abs(one) + std::abs(two)) / 2, degrees(20), degrees(45));
        const double size = (longer + shorter) / 2;
        const QPointF along = u * (size * std::cos(open));
        const QPointF aside = normal(u) * (size * std::sin(open));
        return {Shape::Arrow, {polyline({a, b}, pressure), polyline({b + along + aside, b, b + along - aside}, pressure)}};
    }
    return {};
}

// ---- closed strokes

struct Candidate {
    Shape shape = Shape::None;
    double error = std::numeric_limits<double>::max(); ///< mean distance relative to the size
    Points outline; ///< closed: the first point is repeated
};

double area(const Points &p)
{
    double sum = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        sum += cross(p[i], p[(i + 1) % p.size()]);
    }
    return sum / 2;
}

Candidate ellipse(const Points &p, double signedArea)
{
    // moments of the area inside: unlike those of the points they do not depend on how it was drawn
    const QPointF origin = p[0];
    QPointF c;
    for (size_t i = 0; i < p.size(); ++i) {
        const QPointF a = p[i] - origin;
        const QPointF b = p[(i + 1) % p.size()] - origin;
        c += (a + b) * cross(a, b);
    }
    c = origin + c / (6 * signedArea);
    double xx = 0;
    double xy = 0;
    double yy = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const QPointF a = p[i] - c;
        const QPointF b = p[(i + 1) % p.size()] - c;
        const double k = cross(a, b);
        xx += k * (a.x() * a.x() + a.x() * b.x() + b.x() * b.x());
        yy += k * (a.y() * a.y() + a.y() * b.y() + b.y() * b.y());
        xy += k * (2 * a.x() * a.y() + a.x() * b.y() + b.x() * a.y() + 2 * b.x() * b.y());
    }
    xx /= 12 * signedArea;
    yy /= 12 * signedArea;
    xy /= 24 * signedArea;
    const double mean = (xx + yy) / 2;
    const double spread = std::hypot((xx - yy) / 2, xy);
    if (mean - spread <= 0) {
        return {};
    }
    double major = 2 * std::sqrt(mean + spread);
    double minor = 2 * std::sqrt(mean - spread);
    double angle = 0.5 * std::atan2(2 * xy, xx - yy);
    if (major > 6 * minor) {
        return {};
    }

    Candidate result {Shape::Ellipse, 0, {}};
    const QPointF u = direction(angle);
    for (const QPointF &q : p) {
        const double x = QPointF::dotProduct(q - c, u) / major;
        const double y = QPointF::dotProduct(q - c, normal(u)) / minor;
        const double r = std::hypot(x, y);
        // distance along the ray from the centre, corrected for a flat ellipse
        const double slope = r > 0 ? std::hypot(x / major, y / minor) / r : 1 / minor;
        result.error += std::abs(r - 1) / slope;
    }
    result.error /= double(p.size()) * 2 * std::sqrt(major * minor);

    if (major < 1.18 * minor) {
        major = minor = std::sqrt(major * minor);
        angle = 0;
    } else {
        angle = snapped(angle, kPi / 2, degrees(8));
    }
    const int steps = std::max(48, int(std::ceil(kPi * (major + minor) / kStep)));
    for (int i = 0; i <= steps; ++i) {
        const double t = 2 * kPi * (i % steps) / steps;
        result.outline.push_back(c + direction(angle) * (major * std::cos(t)) + normal(direction(angle)) * (minor * std::sin(t)));
    }
    return result;
}

/** Fits a line to every side of a rough polygon and lets them meet again. Null if a side has too few points. */
Points refined(const Points &p, const Points &rough, std::vector<Fit> *sides)
{
    const size_t n = rough.size();
    std::vector<Points> near(n);
    for (const QPointF &q : p) {
        size_t best = 0;
        double least = std::numeric_limits<double>::max();
        for (size_t s = 0; s < n; ++s) {
            const double d = distanceToSegment(q, rough[s], rough[(s + 1) % n]);
            if (d < least) {
                least = d;
                best = s;
            }
        }
        // corners are drawn round, so only the middle of a side counts
        const QPointF a = rough[best];
        const QPointF d = rough[(best + 1) % n] - a;
        const double t = QPointF::dotProduct(q - a, d) / QPointF::dotProduct(d, d);
        if (t > 0.12 && t < 0.88) {
            near[best].push_back(q);
        }
    }
    sides->clear();
    for (const Points &side : near) {
        if (side.size() < 3) {
            return {};
        }
        sides->push_back(fitLine(side));
    }
    Points out;
    for (size_t s = 0; s < n; ++s) {
        const Fit &a = (*sides)[(s + n - 1) % n];
        const Fit &b = (*sides)[s];
        const double k = cross(a.u, b.u);
        if (std::abs(k) < 0.15) {
            return {};
        }
        out.push_back(a.at + a.u * (cross(b.at - a.at, b.u) / k));
    }
    return out;
}

/** Mean distance of the points from the polygon; also every corner must have been visited; one, where the ends meet, only within @p miss. */
double polygonError(const Points &p, const Points &polygon, double miss)
{
    const double size = std::sqrt(std::abs(area(polygon)));
    double sum = 0;
    for (const QPointF &q : p) {
        double least = std::numeric_limits<double>::max();
        for (size_t s = 0; s < polygon.size(); ++s) {
            least = std::min(least, distanceToSegment(q, polygon[s], polygon[(s + 1) % polygon.size()]));
        }
        sum += least;
    }
    int missed = 0;
    for (const QPointF &corner : polygon) {
        double least = std::numeric_limits<double>::max();
        for (const QPointF &q : p) {
            least = std::min(least, length(q - corner));
        }
        if (least > miss * size || (least > 0.17 * size && ++missed > 1)) {
            return std::numeric_limits<double>::max();
        }
    }
    return sum / double(p.size()) / size;
}

Candidate rectangle(const Points &p)
{
    // smallest box around the points
    double best = std::numeric_limits<double>::max();
    Points rough;
    for (int degree = 0; degree < 90; degree += 2) {
        const QPointF u = direction(degrees(degree));
        const QPointF v = normal(u);
        double u0 = 1e9;
        double u1 = -1e9;
        double v0 = 1e9;
        double v1 = -1e9;
        for (const QPointF &q : p) {
            u0 = std::min(u0, QPointF::dotProduct(q, u));
            u1 = std::max(u1, QPointF::dotProduct(q, u));
            v0 = std::min(v0, QPointF::dotProduct(q, v));
            v1 = std::max(v1, QPointF::dotProduct(q, v));
        }
        if ((u1 - u0) * (v1 - v0) < best) {
            best = (u1 - u0) * (v1 - v0);
            rough = {u * u0 + v * v0, u * u1 + v * v0, u * u1 + v * v1, u * u0 + v * v1};
        }
    }
    std::vector<Fit> sides;
    const Points polygon = refined(p, rough, &sides);
    if (polygon.empty()) {
        return {};
    }
    // four right angles, weighted by the length of the sides
    const QPointF base = rough[1] - rough[0];
    const double baseAngle = std::atan2(base.y(), base.x());
    double turn = 0;
    double weight = 0;
    for (size_t s = 0; s < 4; ++s) {
        const double raw = std::atan2(sides[s].u.y(), sides[s].u.x()) - baseAngle;
        const double off = raw - std::round(raw / (kPi / 2)) * (kPi / 2);
        if (std::abs(off) > degrees(14)) {
            return {};
        }
        const double w = length(polygon[(s + 1) % 4] - polygon[s]);
        turn += off * w;
        weight += w;
    }
    const double angle = snapped(baseAngle + turn / weight, kPi / 2, degrees(7));
    const QPointF u = direction(angle);
    const QPointF v = normal(u);
    const QPointF c = (polygon[0] + polygon[1] + polygon[2] + polygon[3]) / 4;
    double width = std::abs(QPointF::dotProduct(polygon[1] - polygon[0] + polygon[2] - polygon[3], u)) / 2;
    double height = std::abs(QPointF::dotProduct(polygon[3] - polygon[0] + polygon[2] - polygon[1], v)) / 2;
    if (std::min(width, height) < 5 || std::max(width, height) > 12 * std::min(width, height)) {
        return {};
    }
    const auto box = [&]() { return Points {c - u * (width / 2) - v * (height / 2), c + u * (width / 2) - v * (height / 2), c + u * (width / 2) + v * (height / 2), c - u * (width / 2) + v * (height / 2)}; };
    Candidate result {Shape::Rectangle, polygonError(p, box(), 0.17), {}};
    if (std::max(width, height) < 1.12 * std::min(width, height)) {
        width = height = (width + height) / 2;
    }
    result.outline = box();
    result.outline.push_back(result.outline.front());
    return result;
}

Candidate triangle(const Points &p)
{
    // the largest triangle between the points
    double best = 0;
    Points rough;
    for (size_t i = 0; i < p.size(); i += 2) {
        for (size_t j = i + 2; j < p.size(); j += 2) {
            for (size_t k = j + 2; k < p.size(); k += 2) {
                const double a = std::abs(cross(p[j] - p[i], p[k] - p[i]));
                if (a > best) {
                    best = a;
                    rough = {p[i], p[j], p[k]};
                }
            }
        }
    }
    if (rough.empty()) {
        return {};
    }
    std::vector<Fit> sides;
    Points polygon = refined(p, rough, &sides);
    if (polygon.empty()) {
        return {};
    }
    Candidate result {Shape::Triangle, polygonError(p, polygon, 0.32), polygon};
    // a nearly level or upright side becomes exactly so
    for (size_t s = 0; s < 3; ++s) {
        QPointF &a = result.outline[s];
        QPointF &b = result.outline[(s + 1) % 3];
        const QPointF d = b - a;
        if (std::abs(d.y()) < std::abs(d.x()) * std::tan(degrees(5))) {
            a.setY((a.y() + b.y()) / 2);
            b.setY(a.y());
            break;
        }
    }
    result.outline.push_back(result.outline.front());
    return result;
}

ShapeResult closedShape(const Points &all, double pressure)
{
    const QSizeF size = extent(all);
    if (std::max(size.width(), size.height()) < kSmallest || std::min(size.width(), size.height()) < 5) {
        return {};
    }
    // the ends may miss each other or overlap: cut the stroke where they come closest
    const size_t n = all.size();
    const double whole = pathLength(all);
    size_t from = 0;
    size_t to = n - 1;
    double least = std::numeric_limits<double>::max();
    for (size_t i = 0; i < n / 7; ++i) {
        for (size_t j = n - n / 7; j < n; ++j) {
            const double cost = length(all[i] - all[j]) + 0.15 * whole * double(i + n - 1 - j) / double(n);
            if (cost < least) {
                least = cost;
                from = i;
                to = j;
            }
        }
    }
    if (length(all[from] - all[to]) > 0.1 * whole) {
        return {};
    }
    const Points p = resample(Points(all.begin() + from, all.begin() + to + 1), kCount);
    const double signedArea = area(p);
    if (std::abs(signedArea) < 25) {
        return {};
    }

    Candidate best;
    for (const Candidate &candidate : {ellipse(p, signedArea), rectangle(p), triangle(p)}) {
        if (candidate.error < best.error) {
            best = candidate;
        }
    }
    if (best.shape == Shape::None || best.error > kWorstFit) {
        return {};
    }
    // once round, no loops, no zigzag along the edge
    const double drawn = pathLength(p) + length(p.back() - p.front());
    const double ratio = drawn / pathLength(best.outline);
    const Points inside(best.outline.begin(), best.outline.end() - 1);
    const double filled = std::abs(signedArea / area(inside));
    if (ratio < 0.85 || ratio > 1.15 || filled < 0.82 || filled > 1.18) {
        return {};
    }
    // what was cut off must lie along the edge too: a tail makes it a letter
    for (size_t i = 0; i < n; ++i) {
        if (i >= from && i <= to) {
            continue;
        }
        double off = std::numeric_limits<double>::max();
        for (size_t s = 1; s < best.outline.size(); ++s) {
            off = std::min(off, distanceToSegment(all[i], best.outline[s - 1], best.outline[s]));
        }
        if (off > 0.15 * std::sqrt(std::abs(signedArea))) {
            return {};
        }
    }
    return {best.shape, {polyline(best.outline, pressure)}};
}
}

ShapeResult recognizeShape(const QList<Sample> &samples)
{
    const Points raw = clean(samples);
    if (raw.size() < 2 || pathLength(raw) < kShortestLine) {
        return {};
    }
    std::vector<double> pressures;
    for (const Sample &s : samples) {
        if (std::isfinite(s.pressure)) {
            pressures.push_back(std::clamp(s.pressure, 0.0, 1.0));
        }
    }
    const double pressure = pressures.empty() ? 0.5 : median(pressures);

    // not finer than a point, or the shaking of a hand makes short strokes long
    const Points p = resample(raw, std::clamp(int(pathLength(raw)), 12, kCount));
    ShapeResult result = line(p, pressure);
    if (result.shape == Shape::None) {
        result = closedShape(p, pressure);
    }
    if (result.shape == Shape::None) {
        result = arrow(resample(raw, 2 * kCount), pressure);
    }
    return result;
}
}
