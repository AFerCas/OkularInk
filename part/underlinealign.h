/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef OKULARINK_UNDERLINEALIGN_H
#define OKULARINK_UNDERLINEALIGN_H

#include "core/annotations.h"
#include "core/page.h"

/**
 * Puts a new underline at the height of an underline that is already on the same line of text.
 *
 * Okular rounds the boxes of words to a grid that depends on the DPI of the screen, so the same
 * words can get an underline up to a grid step (0.7 points) higher or lower on another screen.
 */
inline void alignUnderline(Okular::HighlightAnnotation *underline, const Okular::Page *page)
{
    using Okular::HighlightAnnotation;
    if (underline->highlightType() != HighlightAnnotation::Underline) {
        return;
    }
    // the new quads are in the page as shown, like the transformed points of the existing ones
    const QList<Okular::Annotation *> annotations = page->annotations();
    Okular::NormalizedRect boundary = underline->boundingRectangle();
    for (HighlightAnnotation::Quad &quad : underline->highlightQuads()) {
        const double left = quad.point(0).x;
        const double right = quad.point(1).x;
        const double bottom = quad.point(0).y;
        const double tolerance = 0.15 * (bottom - quad.point(3).y); // of the height of the text
        double nearestGap = 2.0;
        double newBottom = bottom;
        for (Okular::Annotation *annotation : annotations) {
            if (annotation->subType() != Okular::Annotation::AHighlight || annotation == underline) {
                continue;
            }
            auto *other = static_cast<HighlightAnnotation *>(annotation);
            if (other->highlightType() != HighlightAnnotation::Underline) {
                continue;
            }
            for (const HighlightAnnotation::Quad &otherQuad : std::as_const(other->highlightQuads())) {
                const Okular::NormalizedPoint start = otherQuad.transformedPoint(0);
                const Okular::NormalizedPoint end = otherQuad.transformedPoint(1);
                if (qAbs(start.y - end.y) > 0.0001 || qAbs(start.y - bottom) > tolerance) {
                    continue; // not horizontal, or another line
                }
                const double gap = qMax(0.0, qMax(qMin(start.x, end.x) - right, left - qMax(start.x, end.x)));
                if (gap < nearestGap) {
                    nearestGap = gap;
                    newBottom = start.y;
                }
            }
        }
        quad.setPoint(Okular::NormalizedPoint(left, newBottom), 0);
        quad.setPoint(Okular::NormalizedPoint(right, newBottom), 1);
        boundary.bottom = qMax(boundary.bottom, newBottom);
    }
    underline->setBoundingRectangle(boundary);
}

#endif
