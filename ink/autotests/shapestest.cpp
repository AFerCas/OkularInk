/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "shapes.h"

#include <QImage>
#include <QPainter>
#include <QTest>

#include <cmath>
#include <random>

using Ink::Shape;

namespace
{
constexpr double kPi = 3.14159265358979323846;

/** Draws like a hand: wobble, uneven spacing, shaking, and a rest at the end. */
QList<Ink::Sample> draw(const QList<QPointF> &path, unsigned seed, double size, double wobble = 0.012)
{
    std::mt19937 random(seed);
    const auto unit = [&random]() { return random() / 4294967296.0; }; // the same on every platform
    const double phase = unit() * 6;
    const double period = 0.25 * size + unit() * 0.5 * size;
    QList<Ink::Sample> out;
    double run = 0;
    for (qsizetype i = 1; i < path.size(); ++i) {
        const QPointF d = path[i] - path[i - 1];
        const double length = std::hypot(d.x(), d.y());
        for (double at = 0; at < length; at += 0.8 + 1.4 * unit()) {
            const double s = (run + at) / period * 2 * kPi + phase;
            const QPointF off(size * wobble * std::sin(s) + 0.3 * (unit() - 0.5), size * wobble * std::cos(1.3 * s) + 0.3 * (unit() - 0.5));
            out.append({path[i - 1] + d * (at / length) + off, 0.4 + 0.2 * unit()});
        }
        run += length;
    }
    for (int i = 0; i < 40; ++i) {
        out.append({path.last() + QPointF(0.6 * (unit() - 0.5), 0.6 * (unit() - 0.5)), 0.5});
    }
    return out;
}

QList<QPointF> turned(QList<QPointF> path, double degrees)
{
    const double a = degrees * kPi / 180;
    for (QPointF &p : path) {
        p = QPointF(200 + p.x() * std::cos(a) - p.y() * std::sin(a), 200 + p.x() * std::sin(a) + p.y() * std::cos(a));
    }
    return path;
}

QList<QPointF> reversed(QList<QPointF> path)
{
    std::reverse(path.begin(), path.end());
    return path;
}

QList<QPointF> arc(double cx, double cy, double rx, double ry, double from, double to)
{
    QList<QPointF> out;
    const int steps = std::max(6, int(std::abs(to - from) / 6));
    for (int i = 0; i <= steps; ++i) {
        const double t = (from + (to - from) * i / steps) * kPi / 180;
        out.append(QPointF(cx + rx * std::cos(t), cy + ry * std::sin(t)));
    }
    return out;
}

/** The path without its beginning or with some of it twice; @p end in parts of the whole. */
QList<QPointF> closedPart(const QList<QPointF> &corners, double end)
{
    double whole = 0;
    for (qsizetype i = 1; i < corners.size(); ++i) {
        whole += QLineF(corners[i - 1], corners[i]).length();
    }
    QList<QPointF> out {corners[0]};
    double left = whole * end;
    for (qsizetype i = 1; left > 0; ++i) {
        const QPointF a = corners[(i - 1) % (corners.size() - 1)];
        const QPointF b = corners[(i - 1) % (corners.size() - 1) + 1];
        const double length = QLineF(a, b).length();
        out.append(a + (b - a) * std::min(1.0, left / length));
        left -= length;
    }
    return out;
}

QList<QPointF> box(double w, double h)
{
    return {{-w / 2, -h / 2}, {w / 2, -h / 2}, {w / 2, h / 2}, {-w / 2, h / 2}, {-w / 2, -h / 2}};
}

QList<QPointF> scaled(QList<QPointF> path, double k)
{
    for (QPointF &p : path) {
        p *= k;
    }
    return path;
}

QList<QPointF> operator|(QList<QPointF> a, const QList<QPointF> &b)
{
    return a + b;
}

struct Glyph {
    const char *name;
    QList<QPointF> path; ///< about 1 high
};

QList<Glyph> glyphs()
{
    QList<QPointF> spiral;
    for (int i = 0; i < 120; ++i) {
        spiral.append(QPointF(0.004 * i * std::cos(i * 0.2), 0.004 * i * std::sin(i * 0.2)));
    }
    QList<QPointF> word;
    for (int i = 0; i < 160; ++i) {
        const double t = i * 0.15;
        word.append(QPointF(0.12 * t + 0.25 * std::sin(2 * t), 0.4 * std::cos(2 * t) * (1 + 0.4 * std::sin(0.7 * t))));
    }
    QList<QPointF> eight;
    for (int i = 0; i <= 60; ++i) {
        const double t = i / 60.0 * 2 * kPi;
        eight.append(QPointF(0.28 * std::sin(2 * t), -0.5 * std::cos(t)));
    }
    return {
        {"a", arc(0, 0, 0.35, 0.4, -40, -360) | QList<QPointF> {{0.36, -0.4}, {0.36, 0.3}, {0.5, 0.4}}},
        {"b", QList<QPointF> {{-0.3, -0.7}, {-0.3, 0.3}} | arc(0, 0.1, 0.3, 0.3, 180, 500)},
        {"c", arc(0, 0, 0.4, 0.5, -50, -310)},
        {"e", QList<QPointF> {{-0.35, 0}, {0.35, -0.02}} | arc(0, 0, 0.36, 0.42, -5, -320)},
        {"h", QList<QPointF> {{-0.3, -0.7}, {-0.3, 0.5}, {-0.28, 0}} | arc(0, 0.05, 0.28, 0.25, 180, 360) | QList<QPointF> {{0.3, 0.5}}},
        {"k", {{-0.3, -0.7}, {-0.3, 0.5}, {-0.3, 0.1}, {0.25, -0.25}, {-0.25, 0.1}, {0.3, 0.5}}},
        {"M", {{-0.4, 0.5}, {-0.35, -0.5}, {0, 0.2}, {0.35, -0.5}, {0.4, 0.5}}},
        {"N", {{-0.35, 0.5}, {-0.35, -0.5}, {0.35, 0.5}, {0.35, -0.5}}},
        {"W", {{-0.5, -0.5}, {-0.25, 0.5}, {0, -0.3}, {0.25, 0.5}, {0.5, -0.5}}},
        {"Z", {{-0.35, -0.5}, {0.35, -0.5}, {-0.35, 0.5}, {0.35, 0.5}}},
        {"L", {{-0.3, -0.5}, {-0.3, 0.5}, {0.35, 0.5}}},
        {"V", {{-0.35, -0.5}, {0, 0.5}, {0.35, -0.5}}},
        {"U", QList<QPointF> {{-0.35, -0.5}} | arc(0, 0.15, 0.35, 0.35, 180, 0) | QList<QPointF> {{0.35, -0.5}}},
        {"S", arc(0, -0.25, 0.3, 0.25, -30, -270) | arc(0, 0.25, 0.3, 0.25, -90, 150)},
        {"1", {{-0.25, -0.2}, {0.05, -0.5}, {0.05, 0.5}}},
        {"2", arc(0, -0.22, 0.32, 0.28, 180, 380) | QList<QPointF> {{-0.35, 0.5}, {0.35, 0.5}}},
        {"3", arc(0, -0.25, 0.3, 0.25, -150, 90) | arc(0, 0.25, 0.32, 0.25, -90, 150)},
        {"4", {{0.05, -0.5}, {-0.35, 0.15}, {0.4, 0.15}}},
        {"5", QList<QPointF> {{0.3, -0.5}, {-0.25, -0.5}, {-0.28, -0.05}} | arc(0, 0.2, 0.32, 0.28, -120, 140)},
        {"6", QList<QPointF> {{0.2, -0.5}, {-0.2, -0.1}} | arc(0, 0.22, 0.28, 0.27, 200, -160)},
        {"7", {{-0.3, -0.5}, {0.35, -0.5}, {-0.1, 0.5}}},
        {"8", eight},
        {"9", arc(0, -0.22, 0.28, 0.27, -10, -360) | QList<QPointF> {{0.25, 0.5}}},
        {"spiral", spiral},
        {"word", word},
        {"zigzag", {{-0.8, 0}, {-0.6, -0.4}, {-0.4, 0.4}, {-0.2, -0.4}, {0, 0.4}, {0.2, -0.4}, {0.4, 0.4}, {0.6, -0.4}}},
        {"star", {{0, -0.5}, {0.3, 0.45}, {-0.48, -0.15}, {0.48, -0.15}, {-0.3, 0.45}, {0, -0.5}}},
        {"heart", QList<QPointF> {{0, 0.5}, {-0.45, -0.1}} | arc(-0.23, -0.2, 0.23, 0.23, 170, 350) | arc(0.23, -0.2, 0.23, 0.23, 190, 370) | QList<QPointF> {{0, 0.5}}},
    };
}

QRectF bounds(const Ink::ShapeResult &result)
{
    double l = 1e9;
    double t = 1e9;
    double r = -1e9;
    double b = -1e9;
    for (const QList<Ink::Sample> &stroke : result.strokes) {
        for (const Ink::Sample &s : stroke) {
            l = std::min(l, s.pos.x());
            r = std::max(r, s.pos.x());
            t = std::min(t, s.pos.y());
            b = std::max(b, s.pos.y());
        }
    }
    return QRectF(l, t, r - l, b - t);
}
}

class ShapesTest : public QObject
{
    Q_OBJECT

    static QString where(double size, double angle, unsigned seed)
    {
        return QStringLiteral("size %1, angle %2, seed %3").arg(size).arg(angle).arg(seed);
    }

    /** Every size, angle, direction and way to close the shape. */
    void check(Shape shape, const QList<QPointF> &unit)
    {
        int found = 0;
        int all = 0;
        QStringList missed;
        for (const double size : {28.0, 60.0, 150.0, 400.0}) {
            for (const double angle : {0.0, 3.0, 20.0, 45.0, 75.0, 170.0}) {
                for (const double end : {0.94, 1.0, 1.06}) {
                    for (unsigned seed = 1; seed <= 4; ++seed) {
                        QList<QPointF> path = turned(closedPart(scaled(unit, size), end), angle);
                        if (seed % 2) {
                            path = reversed(path);
                        }
                        const Ink::ShapeResult result = Ink::recognizeShape(draw(path, seed, size));
                        ++all;
                        if (result.shape == shape) {
                            ++found;
                            // it stays where it was drawn
                            const QPointF off = bounds(result).center() - QPolygonF(path).boundingRect().center();
                            QVERIFY2(std::hypot(off.x(), off.y()) < 0.12 * size, qPrintable(where(size, angle, seed)));
                        } else {
                            missed.append(where(size, angle, seed) + QStringLiteral(", end %1: %2").arg(end).arg(int(result.shape)));
                        }
                    }
                }
            }
        }
        QVERIFY2(found >= 0.97 * all, qPrintable(QStringLiteral("%1 of %2\n").arg(found).arg(all) + missed.join(QLatin1Char('\n'))));
    }

private Q_SLOTS:
    void nothing()
    {
        QCOMPARE(Ink::recognizeShape({}).shape, Shape::None);
        QCOMPARE(Ink::recognizeShape({{QPointF(1, 1), 0.5}}).shape, Shape::None);
        QCOMPARE(Ink::recognizeShape(QList<Ink::Sample>(50, {QPointF(1, 1), 0.5})).shape, Shape::None);
        const Ink::Sample broken {QPointF(qQNaN(), qInf()), qQNaN()};
        QCOMPARE(Ink::recognizeShape(QList<Ink::Sample>(50, broken)).shape, Shape::None);
        QList<Ink::Sample> some = draw({{0, 0}, {80, 0}}, 1, 80);
        some.insert(10, broken);
        some.append(broken);
        const Ink::ShapeResult result = Ink::recognizeShape(some);
        QCOMPARE(result.shape, Shape::Line);
        for (const Ink::Sample &s : result.strokes.first()) {
            QVERIFY(std::isfinite(s.pos.x()) && std::isfinite(s.pos.y()) && s.pressure > 0.4 && s.pressure < 0.6);
        }
    }

    void lines()
    {
        for (const double size : {20.0, 60.0, 400.0}) {
            for (int angle = 0; angle < 360; angle += 9) {
                for (unsigned seed = 1; seed <= 3; ++seed) {
                    const Ink::ShapeResult result = Ink::recognizeShape(draw(turned({{0, 0}, {size, 0}}, angle), seed, size));
                    QVERIFY2(result.shape == Shape::Line, qPrintable(where(size, angle, seed)));
                    QCOMPARE(result.strokes.size(), 1);
                    QVERIFY(std::abs(QLineF(result.strokes[0].first().pos, result.strokes[0].last().pos).length() - size) < 0.08 * size + 1);
                }
            }
        }
        for (int angle = 0; angle < 360; angle += 45) {
            const Ink::ShapeResult result = Ink::recognizeShape(draw(turned({{0, 0}, {200, 0}}, angle + 2), 1, 200, 0.004));
            const QPointF d = result.strokes[0].last().pos - result.strokes[0].first().pos;
            const double off = std::remainder(std::atan2(d.y(), d.x()) * 180 / kPi - angle, 360);
            QVERIFY2(std::abs(off) < 1e-6, qPrintable(QString::number(off)));
        }
        QCOMPARE(Ink::recognizeShape(draw({{0, 0}, {6, 0}}, 1, 6)).shape, Shape::None);
    }

    void rectangles()
    {
        check(Shape::Rectangle, box(1, 0.6));
        check(Shape::Rectangle, box(1, 1));
        check(Shape::Rectangle, box(1, 0.35));
    }

    void ellipses()
    {
        check(Shape::Ellipse, arc(0, 0, 0.5, 0.5, 30, 390));
        check(Shape::Ellipse, arc(0, 0, 0.5, 0.3, 200, 560));
    }

    void triangles()
    {
        check(Shape::Triangle, {{0, -0.5}, {0.55, 0.4}, {-0.55, 0.4}, {0, -0.5}});
        check(Shape::Triangle, {{-0.5, -0.4}, {-0.5, 0.4}, {0.5, 0.4}, {-0.5, -0.4}});
    }

    void arrows()
    {
        int found = 0;
        int all = 0;
        for (const double size : {40.0, 100.0, 300.0}) {
            for (int angle = 0; angle < 360; angle += 30) {
                for (const double barb : {0.15, 0.3}) {
                    const QPointF one(1 - barb * 0.85, -barb * 0.55);
                    const QPointF two(1 - barb * 0.85, barb * 0.55);
                    for (const QList<QPointF> &path : {QList<QPointF> {{0, 0}, {1, 0}, one, {1, 0.01}, two}, QList<QPointF> {{0, 0}, {1, 0}, two, one}}) {
                        for (unsigned seed = 1; seed <= 3; ++seed) {
                            const Ink::ShapeResult result = Ink::recognizeShape(draw(turned(scaled(path, size), angle), seed, size, 0.006));
                            ++all;
                            if (result.shape != Shape::Arrow) {
                                continue;
                            }
                            ++found;
                            QCOMPARE(result.strokes.size(), 2);
                            const QPointF tip = turned({{size, 0}}, angle).first();
                            QVERIFY(QLineF(tip, result.strokes[0].last().pos).length() < 0.09 * size + 1);
                        }
                    }
                }
            }
        }
        QVERIFY2(found >= 0.95 * all, qPrintable(QStringLiteral("%1 of %2").arg(found).arg(all)));
    }

    void tidy()
    {
        // nearly level and nearly square becomes exactly that
        const Ink::ShapeResult square = Ink::recognizeShape(draw(turned(scaled(box(1, 0.95), 120), 4), 2, 120, 0.006));
        QCOMPARE(square.shape, Shape::Rectangle);
        const QRectF area = bounds(square);
        QVERIFY(std::abs(area.width() - area.height()) < 1e-6);
        for (const Ink::Sample &s : square.strokes.first()) {
            const QPointF p = s.pos;
            const double edge = std::min({p.x() - area.left(), area.right() - p.x(), p.y() - area.top(), area.bottom() - p.y()});
            QVERIFY(std::abs(edge) < 1e-6);
        }
        const Ink::ShapeResult circle = Ink::recognizeShape(draw(turned(arc(0, 0, 60, 55, 0, 360), 30), 2, 120, 0.006));
        QCOMPARE(circle.shape, Shape::Ellipse);
        QVERIFY(std::abs(bounds(circle).width() - bounds(circle).height()) < 0.5);
        // closed, and every sample has the same pressure
        QCOMPARE(circle.strokes.first().first().pos, circle.strokes.first().last().pos);
        QCOMPARE(circle.strokes.first().first().pressure, circle.strokes.first().at(7).pressure);
        // corners survive the pen
        const QRectF inked = Ink::boundingRect(Ink::makeLanes(Ink::Brush(), square.strokes.first()));
        QVERIFY(std::abs(inked.width() - area.width()) < 3);
    }

    void handwritingStays()
    {
        QStringList wrong;
        for (const Glyph &glyph : glyphs()) {
            for (const double size : {12.0, 24.0, 60.0, 200.0}) {
                for (unsigned seed = 1; seed <= 6; ++seed) {
                    const Shape shape = Ink::recognizeShape(draw(turned(scaled(glyph.path, size), int(seed) * 3 - 9), seed, size)).shape;
                    if (shape != Shape::None) {
                        wrong.append(QStringLiteral("%1 %2: %3").arg(QString::fromLatin1(glyph.name)).arg(size).arg(int(shape)));
                    }
                }
            }
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(QLatin1Char('\n'))));
    }

    /** For looking at: only with OKULARINK_SHAPES_SHEET=file.png */
    void sheet()
    {
        const QString file = qEnvironmentVariable("OKULARINK_SHAPES_SHEET");
        if (file.isEmpty()) {
            QSKIP("no sheet wanted");
        }
        QImage image(1500, 1000, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        const QList<QList<QPointF>> paths = {{{-0.5, 0}, {0.5, 0}}, {{-0.5, 0}, {0.5, 0}, {0.3, -0.15}, {0.5, 0}, {0.3, 0.15}}, box(1, 0.6), box(0.8, 0.8), {{0, -0.5}, {0.55, 0.4}, {-0.55, 0.4}, {0, -0.5}}, arc(0, 0, 0.5, 0.5, 0, 350), arc(0, 0, 0.5, 0.28, 90, 460)};
        const double angles[] = {3, 25, 130};
        const Ink::Tool tools[] = {Ink::Tool::Ballpoint, Ink::Tool::Fountain, Ink::Tool::Pencil};
        for (int row = 0; row < 3; ++row) {
            for (int i = 0; i < paths.size(); ++i) {
                const QList<Ink::Sample> raw = draw(turned(scaled(paths[i], 90), angles[row]), unsigned(row * 10 + i), 90, 0.015);
                const Ink::ShapeResult result = Ink::recognizeShape(raw);
                Ink::Brush brush = Ink::defaultBrush(tools[row]);
                painter.save();
                painter.translate(i * 210 - 95, row * 330 - 100);
                brush.color = Qt::gray;
                Ink::paint(painter, brush, Ink::makeLanes(brush, raw));
                painter.translate(0, 140);
                brush.color = Qt::darkBlue;
                for (const QList<Ink::Sample> &stroke : result.strokes) {
                    Ink::paint(painter, brush, Ink::makeLanes(brush, stroke));
                }
                painter.restore();
            }
        }
        painter.end();
        QVERIFY(image.save(file));
    }
};

QTEST_MAIN(ShapesTest)
#include "shapestest.moc"
