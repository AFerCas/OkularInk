/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_SHAPES_H
#define OKULARINK_SHAPES_H

#include "inkbrush.h"

#include <QList>

namespace Ink
{
enum class Shape { None, Line, Arrow, Rectangle, Triangle, Ellipse };

struct ShapeResult {
    Shape shape = Shape::None;
    QList<QList<Sample>> strokes;
};

/** The clean version of a stroke, or None if it is not clearly a shape. Handwriting must stay handwriting. */
ShapeResult recognizeShape(const QList<Sample> &samples);
}

#endif
