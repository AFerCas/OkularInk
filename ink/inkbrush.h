/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_INKBRUSH_H
#define OKULARINK_INKBRUSH_H

#include <QColor>
#include <QCursor>
#include <QList>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>

class QPainter;

/**
 * Pressure-sensitive pens, shared by the PDF view and the notes canvas.
 *
 * All coordinates and widths are in points (1/72 inch), y down.
 *
 * A stroke is rendered as "lanes": thin polylines that all have the same pen width and
 * together cover a line of varying width. A PDF ink annotation can hold exactly that
 * (many paths, one width), so what is written into the PDF looks like what is on screen
 * in every viewer.
 */
namespace Ink
{
enum class Tool { Ballpoint, Fountain, Pencil, Marker, Highlighter };

struct Brush {
    Tool tool = Tool::Ballpoint;
    QColor color = QColor(0x1a, 0x2a, 0x6c);
    double size = 1.4; ///< nominal width in points
    double opacity = 1.0;
    double nibTurn = 0; ///< degrees clockwise the stroke was turned after writing, so that thick and thin turn with it
};

struct Sample {
    QPointF pos;
    double pressure = 0.5; ///< 0..1; devices without pressure report 0.5
};

struct Lanes {
    double penWidth = 1.0; ///< same for all paths
    QList<QPolygonF> paths; ///< never empty for a stroke with at least one sample; every path has >= 2 points
};

QString toolId(Tool tool); ///< "ballpoint", "fountain", "pencil", "marker", "highlighter"
Tool toolFromId(const QString &id); ///< unknown ids give Ballpoint
Brush defaultBrush(Tool tool);
QList<double> standardSizes(Tool tool);

/** Deterministic: the same input always gives the same lanes. */
Lanes makeLanes(const Brush &brush, const QList<Sample> &samples);

/** Bounding box including the pen width. */
QRectF boundingRect(const Lanes &lanes);

/** Paints exactly what the PDF will show. The painter must already be scaled to points. */
void paint(QPainter &painter, const Brush &brush, const Lanes &lanes);

/**
 * Rubs out what a round eraser covers on its way from a to b. Returns false, and changes nothing, if it covers nothing.
 * Lanes keep their exact shape. Nothing is left of them if @p paths ends up empty.
 */
bool erase(Lanes *lanes, QPointF a, QPointF b, double radius);
/** The same for the samples of a stroke, which may fall into several @p pieces (or none). */
bool erase(const Brush &brush, const QList<Sample> &samples, QPointF a, QPointF b, double radius, QList<QList<Sample>> *pieces);

/** Small round nib in the brush colour and true size at @p pixelsPerPoint, readable on light and dark pages. */
QCursor nibCursor(const Brush &brush, double pixelsPerPoint, qreal devicePixelRatio);
QCursor eraserCursor(double radiusPixels, qreal devicePixelRatio);
}

#endif
