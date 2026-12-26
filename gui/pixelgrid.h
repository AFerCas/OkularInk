/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef OKULARINK_PIXELGRID_H
#define OKULARINK_PIXELGRID_H

#include <QPainter>
#include <QRect>
#include <QTransform>

#include <cmath>

/**
 * With a display scale such as 150 % a logical coordinate may lie between two pixels of the screen. What is painted
 * must not depend on which part of the page is painted, or text jumps by a pixel whenever a part of it is repainted.
 */
namespace PixelGrid
{
inline bool isWhole(double value)
{
    return std::abs(value - std::round(value)) < 1e-6;
}

/** The smallest rectangle around @p rect whose edges lie on whole pixels (or @p rect, at a scale where there is none). */
inline QRect aligned(const QRect &rect, double dpr)
{
    int step = 1;
    while (step <= 100 && !isWhole(step * dpr)) {
        ++step;
    }
    if (step > 100 || rect.isEmpty()) {
        return rect;
    }
    const auto down = [step](int v) { return int(std::floor(double(v) / step)) * step; };
    const auto up = [step](int v) { return int(std::ceil(double(v) / step)) * step; };
    const QPoint topLeft(down(rect.x()), down(rect.y()));
    return QRect(topLeft, QSize(up(rect.x() + rect.width()) - topLeft.x(), up(rect.y() + rect.height()) - topLeft.y()));
}

/** @p rect in pixels, rounded outwards if it is not aligned(). */
inline QRect toPixels(const QRect &rect, double dpr)
{
    const auto down = [dpr](int v) { return int(isWhole(v * dpr) ? std::round(v * dpr) : std::floor(v * dpr)); };
    const auto up = [dpr](int v) { return int(isWhole(v * dpr) ? std::round(v * dpr) : std::ceil(v * dpr)); };
    const QPoint topLeft(down(rect.x()), down(rect.y()));
    return QRect(topLeft, QSize(up(rect.x() + rect.width()) - topLeft.x(), up(rect.y() + rect.height()) - topLeft.y()));
}

inline QRectF fromPixels(const QRect &rect, double dpr)
{
    return QRectF(rect.x() / dpr, rect.y() / dpr, rect.width() / dpr, rect.height() / dpr);
}

/** Moves the origin of @p painter to the nearest whole pixel. */
inline void snapOrigin(QPainter *painter)
{
    const QTransform t = painter->deviceTransform();
    if (t.type() <= QTransform::TxScale && t.m11() > 0 && t.m22() > 0) {
        painter->translate((std::round(t.dx()) - t.dx()) / t.m11(), (std::round(t.dy()) - t.dy()) / t.m22());
    }
}
}

#endif
