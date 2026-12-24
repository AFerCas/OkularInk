/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "inkbrush.h"

#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QTest>

#include <algorithm>
#include <cmath>

namespace
{
const Ink::Tool allTools[] = {Ink::Tool::Ballpoint, Ink::Tool::Fountain, Ink::Tool::Pencil, Ink::Tool::Marker, Ink::Tool::Highlighter};

QList<Ink::Sample> straight(double length, double pressure = 0.5, double spacing = 1.0)
{
    QList<Ink::Sample> samples;
    const int n = int(std::ceil(length / spacing));
    for (int i = 0; i <= n; ++i) {
        samples.append({QPointF(10 + length * i / n, 20), pressure});
    }
    return samples;
}

/** Cursive-like loops, jitter and changing pressure. */
QList<Ink::Sample> scribble(int count)
{
    QList<Ink::Sample> samples;
    for (int i = 0; i < count; ++i) {
        const double t = i * 0.08;
        samples.append({QPointF(20 + t * 6 + 5 * std::sin(t * 2.3), 40 + 8 * std::cos(t * 2.3) + 0.1 * std::sin(i * 1.7)), 0.5 + 0.5 * std::sin(t * 0.7)});
    }
    return samples;
}

QList<Ink::Sample> polyline(const QList<QPointF> &corners)
{
    QList<Ink::Sample> samples;
    samples.append({corners.first(), 0.6});
    for (int c = 1; c < corners.size(); ++c) {
        const QPointF d = corners[c] - corners[c - 1];
        const int n = std::max(1, int(std::ceil(std::hypot(d.x(), d.y()))));
        for (int i = 1; i <= n; ++i) {
            samples.append({corners[c - 1] + d * (double(i) / n), 0.6});
        }
    }
    return samples;
}

qsizetype pointCount(const Ink::Lanes &lanes)
{
    qsizetype count = 0;
    for (const QPolygonF &path : lanes.paths) {
        count += path.size();
    }
    return count;
}

/** Every path has two or more finite points, no empty segment and no join that could spike. */
bool wellFormed(const Ink::Lanes &lanes)
{
    if (lanes.paths.isEmpty() || !(lanes.penWidth > 0)) {
        return false;
    }
    for (const QPolygonF &path : lanes.paths) {
        if (path.size() < 2) {
            return false;
        }
        QPointF before;
        for (qsizetype i = 0; i < path.size(); ++i) {
            if (!std::isfinite(path[i].x()) || !std::isfinite(path[i].y())) {
                return false;
            }
            if (i == 0) {
                continue;
            }
            const QPointF d = path[i] - path[i - 1];
            const double l = std::hypot(d.x(), d.y());
            if (l < 0.03) {
                return false;
            }
            // cos 66 degrees
            if (i > 1 && QPointF::dotProduct(before, d / l) < 0.4) {
                return false;
            }
            before = d / l;
        }
    }
    return true;
}

constexpr double scale = 20.0;

/** The lanes painted in black on white; pixel (x, y) is the point origin + (x, y) / scale. */
QImage render(const Ink::Lanes &lanes, const QRectF &area)
{
    QImage image(int(std::ceil(area.width() * scale)), int(std::ceil(area.height() * scale)), QImage::Format_RGB32);
    image.fill(Qt::white);
    Ink::Brush black;
    black.color = Qt::black;
    QPainter painter(&image);
    painter.scale(scale, scale);
    painter.translate(-area.topLeft());
    Ink::paint(painter, black, lanes);
    painter.end();
    return image;
}

struct Column {
    double width = 0; ///< from the first to the last dark pixel, in points
    double filled = 0; ///< dark pixels, in points
};

Column column(const QImage &image, const QRectF &area, double x)
{
    const int px = int((x - area.left()) * scale);
    int first = -1;
    int last = -1;
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        if (qGray(image.pixel(px, y)) < 160) {
            first = first < 0 ? y : first;
            last = y;
            ++count;
        }
    }
    return {first < 0 ? 0.0 : (last - first + 1) / scale, count / scale};
}
}

class InkBrushTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void tools()
    {
        for (const Ink::Tool tool : allTools) {
            QCOMPARE(Ink::toolFromId(Ink::toolId(tool)), tool);
            const Ink::Brush brush = Ink::defaultBrush(tool);
            QCOMPARE(brush.tool, tool);
            QVERIFY(Ink::standardSizes(tool).contains(brush.size));
        }
        QCOMPARE(Ink::toolFromId(QStringLiteral("crayon")), Ink::Tool::Ballpoint);
    }

    void deterministicAndWellFormed()
    {
        const QList<Ink::Sample> samples = scribble(400);
        for (const Ink::Tool tool : allTools) {
            for (const double size : Ink::standardSizes(tool)) {
                Ink::Brush brush = Ink::defaultBrush(tool);
                brush.size = size;
                const Ink::Lanes a = Ink::makeLanes(brush, samples);
                const Ink::Lanes b = Ink::makeLanes(brush, samples);
                QCOMPARE(a.penWidth, b.penWidth);
                QVERIFY(a.paths == b.paths);
                QVERIFY(wellFormed(a));
            }
        }
    }

    void badInput()
    {
        const Ink::Brush brush;
        QVERIFY(Ink::makeLanes(brush, {}).paths.isEmpty());
        QList<Ink::Sample> samples = straight(20);
        samples.insert(3, {QPointF(qQNaN(), 1), 0.5});
        samples.insert(7, {QPointF(15, qInf()), 0.5});
        samples.insert(9, {samples.at(9).pos, qQNaN()});
        QVERIFY(wellFormed(Ink::makeLanes(brush, samples)));
    }

    void coverage_data()
    {
        QTest::addColumn<int>("tool");
        QTest::addColumn<double>("size");
        QTest::addColumn<double>("expected");
        QTest::newRow("ballpoint") << int(Ink::Tool::Ballpoint) << 2.6 << 2.6;
        QTest::newRow("marker") << int(Ink::Tool::Marker) << 9.0 << 9.0;
        QTest::newRow("highlighter") << int(Ink::Tool::Highlighter) << 12.0 << 12.0;
    }

    void coverage()
    {
        QFETCH(int, tool);
        QFETCH(double, size);
        QFETCH(double, expected);
        Ink::Brush brush = Ink::defaultBrush(Ink::Tool(tool));
        brush.size = size;
        const Ink::Lanes lanes = Ink::makeLanes(brush, straight(60));
        const QRectF area(0, 0, 80, 40);
        const QImage image = render(lanes, area);
        for (double x = 15; x <= 65; x += 2.5) {
            const Column c = column(image, area, x);
            QVERIFY2(std::abs(c.width - expected) < 0.2, qPrintable(QString::number(c.width)));
            QVERIFY2(c.width - c.filled < 0.1, "gap between lanes");
        }
    }

    void pencilHasNoHoles()
    {
        const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Pencil);
        const QRectF area(0, 0, 80, 40);
        for (const double pressure : {0.1, 0.5, 0.9}) {
            const QImage image = render(Ink::makeLanes(brush, straight(60, pressure)), area);
            for (double x = 11; x <= 69; x += 0.5) {
                const Column c = column(image, area, x);
                QVERIFY2(c.width - c.filled < 0.1, qPrintable(QString::number(x)));
                QVERIFY2(c.width > 0.5 * brush.size, qPrintable(QString::number(c.width)));
            }
        }
    }

    void roundEnds()
    {
        Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Marker);
        brush.size = 9;
        const Ink::Lanes lanes = Ink::makeLanes(brush, straight(40));
        const QRectF area(0, 0, 60, 40);
        const QImage image = render(lanes, area);
        // the stroke starts at x = 10: round means narrower there, but reaching beyond it
        QVERIFY(column(image, area, 7).width > 3);
        QVERIFY(column(image, area, 7).width < 8);
        QCOMPARE(column(image, area, 4.5).width, 0.0);
    }

    void fountainTapers()
    {
        Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Fountain);
        brush.size = 3.6;
        const Ink::Lanes lanes = Ink::makeLanes(brush, straight(60));
        const QRectF area(0, 0, 80, 40);
        const QImage image = render(lanes, area);
        const double middle = column(image, area, 40).width;
        QVERIFY(middle > 2.5);
        QVERIFY(column(image, area, 10.2).width < 0.6 * middle);
        QVERIFY(column(image, area, 69.8).width < 0.6 * middle);
        // no cap beyond the ends
        QVERIFY(Ink::boundingRect(lanes).left() > 10 - lanes.penWidth);
    }

    void pressureWidens()
    {
        const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Fountain);
        const double light = Ink::boundingRect(Ink::makeLanes(brush, straight(60, 0.1))).height();
        const double heavy = Ink::boundingRect(Ink::makeLanes(brush, straight(60, 0.9))).height();
        QVERIFY(heavy > 2 * light);
    }

    void highlighterIsOneLane()
    {
        const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Highlighter);
        const QList<QList<Ink::Sample>> strokes = {straight(60), scribble(300), polyline({{10, 20}, {60, 20}, {10, 20}}), polyline({{10, 20}, {40, 20}, {12, 30}})};
        for (const QList<Ink::Sample> &stroke : strokes) {
            const Ink::Lanes lanes = Ink::makeLanes(brush, stroke);
            QCOMPARE(lanes.paths.size(), qsizetype(1));
            QCOMPARE(lanes.penWidth, brush.size);
            QVERIFY(wellFormed(lanes));
        }
    }

    void translucentIsOneLane()
    {
        // Poppler blends every ink path on its own, so a second lane would show as a dark band
        for (const Ink::Tool tool : allTools) {
            Ink::Brush brush = Ink::defaultBrush(tool);
            brush.opacity = 0.5;
            const QList<Ink::Sample> samples{{{10, 10}, 0.3}, {{40, 25}, 0.6}, {{80, 10}, 0.9}};
            QCOMPARE(Ink::makeLanes(brush, samples).paths.size(), 1);
            QCOMPARE(Ink::makeLanes(brush, {{{10, 10}, 0.5}}).paths.size(), 1);
            if (tool != Ink::Tool::Highlighter) {
                QCOMPARE(Ink::defaultBrush(tool).opacity, 1.0);
            }
        }
    }

    void tapGivesDot()
    {
        for (const Ink::Tool tool : allTools) {
            const Ink::Brush brush = Ink::defaultBrush(tool);
            for (int count : {1, 5}) {
                QList<Ink::Sample> samples;
                for (int i = 0; i < count; ++i) {
                    samples.append({QPointF(30, 30), 0.5});
                }
                const Ink::Lanes lanes = Ink::makeLanes(brush, samples);
                QVERIFY(wellFormed(lanes));
                const QRectF box = Ink::boundingRect(lanes);
                QVERIFY(box.contains(QPointF(30, 30)));
                QVERIFY(box.width() >= 0.5 && box.height() >= 0.5);
                QVERIFY(box.width() < brush.size * 2 + 1 && box.height() < brush.size * 2 + 1);
                Ink::Lanes rubbed = lanes;
                QVERIFY(Ink::erase(&rubbed, QPointF(30, 30), QPointF(30, 30), 0.5));
            }
        }
    }

    void sharpTurnsStayInside()
    {
        const QList<QList<Ink::Sample>> strokes = {
            polyline({{10, 10}, {40, 10}, {10, 12}}), // needle
            polyline({{10, 10}, {40, 10}, {10, 10}}), // full reversal
            polyline({{10, 10}, {20, 30}, {30, 10}, {40, 30}}), // zigzag
            polyline({{20, 20}, {21, 20}, {21, 21}, {20, 21}, {20, 20}, {21, 20}}), // tiny loop
        };
        for (const Ink::Tool tool : allTools) {
            Ink::Brush brush = Ink::defaultBrush(tool);
            brush.size = Ink::standardSizes(tool).last();
            for (const QList<Ink::Sample> &stroke : strokes) {
                const Ink::Lanes lanes = Ink::makeLanes(brush, stroke);
                QVERIFY(wellFormed(lanes));
                QRectF raw(stroke.first().pos, QSizeF(0, 0));
                for (const Ink::Sample &s : stroke) {
                    raw.setLeft(std::min(raw.left(), s.pos.x()));
                    raw.setRight(std::max(raw.right(), s.pos.x()));
                    raw.setTop(std::min(raw.top(), s.pos.y()));
                    raw.setBottom(std::max(raw.bottom(), s.pos.y()));
                }
                // the widest tool (fountain) is 1.6 times its size
                const double grow = brush.size * 1.1 + 0.5;
                const QRectF allowed = raw.adjusted(-grow, -grow, grow, grow);
                QVERIFY(allowed.contains(Ink::boundingRect(lanes)));
            }
        }
    }

    void eraseLanes()
    {
        Ink::Lanes line;
        line.penWidth = 1;
        line.paths = {QPolygonF() << QPointF(0, 0) << QPointF(100, 0), QPolygonF() << QPointF(0, 50) << QPointF(100, 50)};

        // across the middle: exactly the eraser's width is gone, the other lane is untouched
        Ink::Lanes lanes = line;
        QVERIFY(Ink::erase(&lanes, {50, -10}, {50, 10}, 5));
        QCOMPARE(lanes.paths.size(), 3);
        QCOMPARE(lanes.paths.at(0), QPolygonF() << QPointF(0, 0) << QPointF(45, 0));
        QCOMPARE(lanes.paths.at(1), QPolygonF() << QPointF(55, 0) << QPointF(100, 0));
        QCOMPARE(lanes.paths.at(2), line.paths.at(1));

        // a second pass over the same place finds nothing
        QVERIFY(!Ink::erase(&lanes, {50, -10}, {50, 10}, 4.9));
        QCOMPARE(lanes.paths.size(), 3);

        // a tap beside the line only takes the chord
        lanes = line;
        QVERIFY(Ink::erase(&lanes, {50, 3}, {50, 3}, 5));
        QCOMPARE(lanes.paths.at(0).last(), QPointF(46, 0));
        QCOMPARE(lanes.paths.at(1).first(), QPointF(54, 0));

        // along the line, over an end
        lanes = line;
        QVERIFY(Ink::erase(&lanes, {60, 1}, {120, 1}, 5));
        QCOMPARE(lanes.paths.size(), 2);
        QVERIFY(std::abs(lanes.paths.at(0).last().x() - (60 - std::sqrt(24.0))) < 1e-9);

        // misses
        lanes = line;
        QVERIFY(!Ink::erase(&lanes, {50, 6}, {80, 6}, 5));
        QVERIFY(!Ink::erase(&lanes, {110, 0}, {120, 0}, 5));
        QVERIFY(lanes.paths == line.paths);
        Ink::Lanes nothing;
        QVERIFY(!Ink::erase(&nothing, {0, 0}, {1, 1}, 5));

        // all of it
        lanes = line;
        QVERIFY(Ink::erase(&lanes, {0, 0}, {100, 0}, 5));
        QVERIFY(Ink::erase(&lanes, {0, 50}, {100, 50}, 5));
        QVERIFY(lanes.paths.isEmpty());
    }

    void eraseEveryTool()
    {
        const QRectF area(0, 0, 90, 40);
        for (const Ink::Tool tool : allTools) {
            const Ink::Brush brush = Ink::defaultBrush(tool);
            const QList<Ink::Sample> samples = straight(60); // x from 10 to 70
            Ink::Lanes lanes = Ink::makeLanes(brush, samples);
            QVERIFY(Ink::erase(&lanes, {40, 0}, {40, 40}, 8));
            QVERIFY(wellFormed(lanes));

            QList<QList<Ink::Sample>> pieces;
            QVERIFY(Ink::erase(brush, samples, {40, 0}, {40, 40}, 8, &pieces));
            QCOMPARE(pieces.size(), 2);
            Ink::Lanes both = Ink::makeLanes(brush, pieces.at(0));
            both.paths += Ink::makeLanes(brush, pieces.at(1)).paths;

            for (const Ink::Lanes &left : {lanes, both}) {
                const QImage image = render(left, area);
                for (double x = 32.6; x < 47.4; x += 0.8) {
                    QVERIFY2(column(image, area, x).width < 0.05, qPrintable(Ink::toolId(tool)));
                }
                QVERIFY2(column(image, area, 20).width > 0.2, qPrintable(Ink::toolId(tool)));
                QVERIFY2(column(image, area, 60).width > 0.2, qPrintable(Ink::toolId(tool)));
            }
        }
    }

    void erasePieces()
    {
        const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
        QList<QList<Ink::Sample>> pieces;
        const QList<Ink::Sample> two = {{QPointF(0, 0), 0.0}, {QPointF(100, 0), 1.0}};
        QVERIFY(Ink::erase(brush, two, {50, 0}, {50, 0}, 10 - brush.size / 2, &pieces));
        QCOMPARE(pieces.size(), 2);
        QCOMPARE(pieces.at(0).last().pos, QPointF(40, 0));
        QCOMPARE(pieces.at(0).last().pressure, 0.4);
        QCOMPARE(pieces.at(1).first().pressure, 0.6);
        // a dot
        QVERIFY(!Ink::erase(brush, {{QPointF(5, 5), 0.5}}, {50, 5}, {60, 5}, 5, &pieces));
        QVERIFY(Ink::erase(brush, {{QPointF(5, 5), 0.5}}, {5, 0}, {5, 9}, 5, &pieces));
        QVERIFY(pieces.isEmpty());
        // a pen that rests repeats its point
        const QList<Ink::Sample> resting = {{QPointF(0, 0), 0.5}, {QPointF(0, 0), 0.5}, {QPointF(30, 0), 0.5}, {QPointF(30, 0), 0.5}};
        QVERIFY(Ink::erase(brush, resting, {0, 0}, {0, 0}, 5, &pieces));
        QCOMPARE(pieces.size(), 1);
    }

    void pointLimits()
    {
        // a handwritten word: about 60 x 16 points, 250 samples
        const QList<Ink::Sample> word = scribble(250);
        for (const Ink::Tool tool : allTools) {
            Ink::Brush brush = Ink::defaultBrush(tool);
            QVERIFY2(pointCount(Ink::makeLanes(brush, word)) < 6000, qPrintable(Ink::toolId(tool)));
        }
        // a dense straight line thins to almost nothing
        QVERIFY(pointCount(Ink::makeLanes(Ink::Brush(), straight(200, 0.5, 0.3))) < 100);
    }

    void speed()
    {
        const QList<Ink::Sample> samples = scribble(3000);
        for (const Ink::Tool tool : allTools) {
            const Ink::Brush brush = Ink::defaultBrush(tool);
            QElapsedTimer timer;
            timer.start();
            const Ink::Lanes lanes = Ink::makeLanes(brush, samples);
            QVERIFY2(timer.elapsed() < 200, qPrintable(Ink::toolId(tool)));
            QVERIFY(!lanes.paths.isEmpty());
        }
    }

    void cursors()
    {
        for (const qreal dpr : {1.0, 1.5, 2.0}) {
            for (const Ink::Tool tool : allTools) {
                const QCursor cursor = Ink::nibCursor(Ink::defaultBrush(tool), 1.33, dpr);
                const QPixmap pixmap = cursor.pixmap();
                QCOMPARE(pixmap.devicePixelRatio(), dpr);
                const double side = pixmap.width() / dpr;
                QVERIFY(side >= 11 && side <= 110);
                QVERIFY(std::abs(cursor.hotSpot().x() - side / 2) <= 1);
                QVERIFY(std::abs(cursor.hotSpot().y() - side / 2) <= 1);
                QVERIFY(qAlpha(pixmap.toImage().pixel(pixmap.width() / 2, pixmap.height() / 2)) > 0);
            }
            const QCursor eraser = Ink::eraserCursor(10, dpr);
            const QImage ring = eraser.pixmap().toImage();
            QCOMPARE(qAlpha(ring.pixel(ring.width() / 2, ring.height() / 2)), 0);
            QVERIFY(std::abs(eraser.hotSpot().x() - ring.width() / dpr / 2) <= 1);
        }
    }
};

QTEST_MAIN(InkBrushTest)

#include "inkbrushtest.moc"
