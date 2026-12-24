/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "inkengine.h"

#include <KLocalizedString>

#include <QPainter>
#include <QPen>
#include <QUuid>

#include <cmath>

#include "core/annotations.h"
#include "core/area.h"
#include "core/document.h"
#include "core/page.h"

namespace
{
/** Ink annotations of the page that may be touched by a tool. */
QList<Okular::InkAnnotation *> inkAnnotations(const Okular::Page *page)
{
    QList<Okular::InkAnnotation *> result;
    const QList<Okular::Annotation *> annotations = page->annotations();
    for (Okular::Annotation *annotation : annotations) {
        if (annotation->subType() == Okular::Annotation::AInk && !(annotation->flags() & Okular::Annotation::Hidden)) {
            result.append(static_cast<Okular::InkAnnotation *>(annotation));
        }
    }
    return result;
}

/** The ink paths of an annotation (of any program) as lanes, in points of the displayed page. */
Ink::Lanes lanesOf(const Okular::InkAnnotation *annotation, QSizeF pageSize)
{
    Ink::Lanes lanes;
    lanes.penWidth = annotation->style().width();
    const QList<QList<Okular::NormalizedPoint>> paths = annotation->transformedInkPaths();
    for (const QList<Okular::NormalizedPoint> &path : paths) {
        QPolygonF polygon;
        for (const Okular::NormalizedPoint &point : path) {
            polygon.append(QPointF(point.x * pageSize.width(), point.y * pageSize.height()));
        }
        if (polygon.size() == 1) {
            polygon.append(polygon.constFirst());
        }
        if (!polygon.isEmpty()) {
            lanes.paths.append(polygon);
        }
    }
    return lanes;
}

Okular::NormalizedRect normalizedRect(const QRectF &rect, QSizeF pageSize)
{
    return Okular::NormalizedRect(qBound(0.0, rect.left() / pageSize.width(), 1.0),
                                  qBound(0.0, rect.top() / pageSize.height(), 1.0),
                                  qBound(0.0, rect.right() / pageSize.width(), 1.0),
                                  qBound(0.0, rect.bottom() / pageSize.height(), 1.0));
}
}

/** InkEngine */

InkEngine::InkEngine(const QDomElement &engineElement, Okular::Document *document)
    : AnnotatorEngine(engineElement)
    , m_document(document)
{
}

InkEngine::~InkEngine() = default;

void InkEngine::setPenState(double pressure, bool eraserEnd)
{
    m_pressure = pressure;
    m_eraserEnd = eraserEnd;
}

QRect InkEngine::event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page)
{
    if (type == Press && button == Left) {
        m_flipped = m_eraserEnd && !isEraser();
        if (m_flipped) {
            clear();
            m_busy = false;
            if (!m_flipEraser) {
                m_flipEraser = std::make_unique<InkEraserEngine>(m_emptyElement, m_document);
            }
        }
    }
    if (m_flipped) {
        m_flipEraser->setPenState(m_pressure, false);
        const QRect rect = m_flipEraser->event(type, button, modifiers, nX, nY, xScale, yScale, page);
        m_creationCompleted = m_flipEraser->creationCompleted();
        return rect;
    }

    if (button != Left || !page) {
        return QRect();
    }
    m_page = page;
    m_pageSize = page->sizeInPoints();
    m_xPixelsPerPoint = xScale / m_pageSize.width();
    m_yPixelsPerPoint = yScale / m_pageSize.height();
    const QPointF pos(nX * m_pageSize.width(), nY * m_pageSize.height());

    if (type == Press) {
        const QRect before = dirtyRect();
        m_busy = true;
        start(pos);
        return before.united(dirtyRect());
    }
    if (!m_busy) {
        return QRect();
    }
    if (type == Move) {
        move(pos);
    } else {
        m_busy = false;
        m_creationCompleted = finish(pos);
    }
    return dirtyRect();
}

void InkEngine::paint(QPainter *painter, double xScale, double yScale, const QRect &clipRect)
{
    if (m_flipped) {
        m_flipEraser->paint(painter, xScale, yScale, clipRect);
        return;
    }
    if (!m_page) {
        return;
    }
    painter->save();
    // the clip keeps translucent ink from being blended twice when the paint event has several rects
    painter->setClipRect(clipRect, Qt::IntersectClip);
    painter->setRenderHint(QPainter::Antialiasing);
    painter->scale(xScale / m_pageSize.width(), yScale / m_pageSize.height());
    paintPoints(*painter);
    painter->restore();
}

QList<Okular::Annotation *> InkEngine::end()
{
    m_creationCompleted = false;
    return m_flipped ? m_flipEraser->end() : commit();
}

QList<Okular::Annotation *> InkEngine::commit()
{
    return {};
}

bool InkEngine::busy() const
{
    return m_flipped ? m_flipEraser->busy() : m_busy;
}

void InkEngine::reset()
{
    clear();
    m_busy = false;
    m_flipped = false;
    m_creationCompleted = false;
    m_page = nullptr;
    if (m_flipEraser) {
        m_flipEraser->reset();
    }
}

bool InkEngine::hasSelection() const
{
    return false;
}

bool InkEngine::keyPressed(int)
{
    return false;
}

bool InkEngine::isEraser() const
{
    return false;
}

QCursor InkEngine::cursorFor(double pixelsPerPoint, qreal devicePixelRatio) const
{
    if (m_eraserEnd && !isEraser()) {
        return Ink::eraserCursor(EraserRadiusPixels, devicePixelRatio);
    }
    return toolCursor(pixelsPerPoint, devicePixelRatio);
}

QRect InkEngine::toPixels(const QRectF &points) const
{
    if (points.isNull()) {
        return QRect();
    }
    return QRectF(points.x() * m_xPixelsPerPoint, points.y() * m_yPixelsPerPoint, points.width() * m_xPixelsPerPoint, points.height() * m_yPixelsPerPoint).toAlignedRect().adjusted(-2, -2, 2, 2);
}

/** InkPenEngine */

InkPenEngine::InkPenEngine(const QDomElement &engineElement, Okular::Document *document)
    : InkEngine(engineElement, document)
    , m_brush(Ink::defaultBrush(Ink::toolFromId(engineElement.attribute(QStringLiteral("pen")))))
{
    if (m_annotElement.hasAttribute(QStringLiteral("color"))) {
        m_brush.color = QColor(m_annotElement.attribute(QStringLiteral("color")));
    }
    // the opacity is a separate value
    m_brush.color.setAlpha(255);
    if (m_annotElement.hasAttribute(QStringLiteral("width"))) {
        m_brush.size = m_annotElement.attribute(QStringLiteral("width")).toDouble();
    }
    if (m_annotElement.hasAttribute(QStringLiteral("opacity"))) {
        m_brush.opacity = m_annotElement.attribute(QStringLiteral("opacity")).toDouble();
    }
}

const Ink::Brush &InkPenEngine::brush() const
{
    return m_brush;
}

const Ink::Lanes &InkPenEngine::finishedLanes() const
{
    return m_finishedLanes;
}

void InkPenEngine::add(QPointF pos)
{
    if (!m_samples.isEmpty() && m_samples.constLast().pos == pos) {
        return;
    }
    Ink::Sample sample;
    sample.pos = pos;
    sample.pressure = m_pressure;
    m_samples.append(sample);
    m_lanes = Ink::makeLanes(m_brush, m_samples);
}

void InkPenEngine::start(QPointF pos)
{
    clear();
    add(pos);
}

void InkPenEngine::move(QPointF pos)
{
    add(pos);
}

bool InkPenEngine::finish(QPointF pos)
{
    // a pen reports no useful pressure when it is lifted
    if (!m_samples.isEmpty()) {
        m_pressure = m_samples.constLast().pressure;
    }
    add(pos);
    return !m_lanes.paths.isEmpty();
}

QRect InkPenEngine::dirtyRect() const
{
    return toPixels(Ink::boundingRect(m_lanes));
}

void InkPenEngine::paintPoints(QPainter &painter)
{
    Ink::paint(painter, m_brush, m_lanes);
}

QList<Okular::Annotation *> InkPenEngine::commit()
{
    m_finishedLanes = m_lanes;
    clear();
    if (m_finishedLanes.paths.isEmpty()) {
        return {};
    }

    QList<QList<Okular::NormalizedPoint>> paths;
    for (const QPolygonF &lane : std::as_const(m_finishedLanes.paths)) {
        QList<Okular::NormalizedPoint> path;
        for (const QPointF &point : lane) {
            path.append(Okular::NormalizedPoint(point.x() / m_pageSize.width(), point.y() / m_pageSize.height()));
        }
        paths.append(path);
    }

    auto *annotation = new Okular::InkAnnotation();
    annotation->setInkPaths(paths);
    annotation->style().setWidth(m_finishedLanes.penWidth);
    annotation->style().setColor(m_brush.color);
    annotation->style().setOpacity(m_brush.opacity);
    annotation->setBoundingRectangle(normalizedRect(Ink::boundingRect(m_finishedLanes), m_pageSize));
    annotation->setUniqueName(QStringLiteral("okularink-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    return {annotation};
}

void InkPenEngine::clear()
{
    m_samples.clear();
    m_lanes = Ink::Lanes();
}

QCursor InkPenEngine::toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const
{
    // asked for on every mouse move
    if (pixelsPerPoint != m_cursorScale || devicePixelRatio != m_cursorDpr) {
        m_cursor = Ink::nibCursor(m_brush, pixelsPerPoint, devicePixelRatio);
        m_cursorScale = pixelsPerPoint;
        m_cursorDpr = devicePixelRatio;
    }
    return m_cursor;
}

/** InkEraserEngine */

InkEraserEngine::InkEraserEngine(const QDomElement &engineElement, Okular::Document *document)
    : InkEngine(engineElement, document)
{
}

void InkEraserEngine::sweep(QPointF from, QPointF to)
{
    const double radius = EraserRadiusPixels / m_xPixelsPerPoint;
    const QList<Okular::InkAnnotation *> annotations = inkAnnotations(m_page);
    for (const Okular::InkAnnotation *annotation : annotations) {
        if (m_touched.contains(annotation->uniqueName()) || !m_document->canRemovePageAnnotation(annotation)) {
            continue;
        }
        const Ink::Lanes lanes = lanesOf(annotation, m_pageSize);
        if (Ink::hit(lanes, from, to, radius)) {
            m_touched.append(annotation->uniqueName());
            m_dirty = m_dirty.united(Ink::boundingRect(lanes));
        }
    }
}

void InkEraserEngine::start(QPointF pos)
{
    clear();
    m_last = pos;
    sweep(pos, pos);
}

void InkEraserEngine::move(QPointF pos)
{
    sweep(m_last, pos);
    m_last = pos;
}

bool InkEraserEngine::finish(QPointF pos)
{
    move(pos);
    return true;
}

QRect InkEraserEngine::dirtyRect() const
{
    return toPixels(m_dirty);
}

void InkEraserEngine::paintPoints(QPainter &painter)
{
    // fade out what will be removed on release
    const QList<Okular::InkAnnotation *> annotations = inkAnnotations(m_page);
    for (const Okular::InkAnnotation *annotation : annotations) {
        if (!m_touched.contains(annotation->uniqueName())) {
            continue;
        }
        Ink::Brush veil;
        veil.color = Qt::white;
        veil.opacity = 0.75;
        Ink::Lanes lanes = lanesOf(annotation, m_pageSize);
        lanes.penWidth += 1.0 / m_xPixelsPerPoint;
        Ink::paint(painter, veil, lanes);
    }
}

QList<Okular::Annotation *> InkEraserEngine::commit()
{
    // looked up again: an undo during the drag may have removed some
    QList<Okular::Annotation *> remove;
    const QList<Okular::InkAnnotation *> annotations = inkAnnotations(m_page);
    for (Okular::InkAnnotation *annotation : annotations) {
        if (m_touched.contains(annotation->uniqueName())) {
            remove.append(annotation);
        }
    }
    const int pageNumber = m_page->number();
    clear();
    if (!remove.isEmpty()) {
        m_document->removePageAnnotations(pageNumber, remove);
    }
    return {};
}

void InkEraserEngine::clear()
{
    m_touched.clear();
    m_dirty = QRectF();
}

QCursor InkEraserEngine::toolCursor(double, qreal devicePixelRatio) const
{
    return Ink::eraserCursor(EraserRadiusPixels, devicePixelRatio);
}

bool InkEraserEngine::isEraser() const
{
    return true;
}

/** InkLassoEngine */

InkLassoEngine::InkLassoEngine(const QDomElement &engineElement, Okular::Document *document)
    : InkEngine(engineElement, document)
{
}

QList<Okular::Annotation *> InkLassoEngine::selection() const
{
    QList<Okular::Annotation *> result;
    if (!m_page || m_selected.isEmpty()) {
        return result;
    }
    const QList<Okular::InkAnnotation *> annotations = inkAnnotations(m_page);
    for (Okular::InkAnnotation *annotation : annotations) {
        if (m_selected.contains(annotation->uniqueName())) {
            result.append(annotation);
        }
    }
    return result;
}

QRectF InkLassoEngine::selectionRect() const
{
    QRectF rect;
    const QList<Okular::Annotation *> annotations = selection();
    for (const Okular::Annotation *annotation : annotations) {
        const Okular::NormalizedRect r = annotation->transformedBoundingRectangle();
        rect = rect.united(QRectF(r.left * m_pageSize.width(), r.top * m_pageSize.height(), (r.right - r.left) * m_pageSize.width(), (r.bottom - r.top) * m_pageSize.height()));
    }
    return rect;
}

/** How far the selection is being dragged, without leaving the page. */
QPointF InkLassoEngine::dragOffset() const
{
    if (!m_dragging) {
        return QPointF();
    }
    const QRectF rect = selectionRect();
    const QPointF delta = m_dragEnd - m_dragStart;
    return QPointF(qMax(-rect.left(), qMin(delta.x(), m_pageSize.width() - rect.right())), qMax(-rect.top(), qMin(delta.y(), m_pageSize.height() - rect.bottom())));
}

void InkLassoEngine::select()
{
    m_selected.clear();
    const QList<Okular::InkAnnotation *> annotations = inkAnnotations(m_page);
    for (const Okular::InkAnnotation *annotation : annotations) {
        int inside = 0;
        int total = 0;
        const Ink::Lanes lanes = lanesOf(annotation, m_pageSize);
        for (const QPolygonF &path : lanes.paths) {
            for (const QPointF &point : path) {
                ++total;
                if (m_lasso.containsPoint(point, Qt::OddEvenFill)) {
                    ++inside;
                }
            }
        }
        if (2 * inside > total) {
            m_selected.append(annotation->uniqueName());
        }
    }
}

bool InkLassoEngine::hasSelection() const
{
    return !selection().isEmpty();
}

void InkLassoEngine::start(QPointF pos)
{
    m_lasso.clear();
    m_dragging = selectionRect().contains(pos);
    if (m_dragging) {
        m_dragStart = m_dragEnd = pos;
    } else {
        m_selected.clear();
        m_lasso.append(pos);
    }
}

void InkLassoEngine::move(QPointF pos)
{
    if (m_dragging) {
        m_dragEnd = pos;
    } else {
        m_lasso.append(pos);
    }
}

bool InkLassoEngine::finish(QPointF pos)
{
    move(pos);
    if (m_dragging) {
        return true;
    }
    select();
    m_lasso.clear();
    return false;
}

QRect InkLassoEngine::dirtyRect() const
{
    QRectF rect = m_lasso.boundingRect();
    const QRectF selected = selectionRect();
    if (!selected.isNull()) {
        rect = rect.united(selected).united(selected.translated(dragOffset()));
    }
    return toPixels(rect);
}

void InkLassoEngine::paintPoints(QPainter &painter)
{
    const QPointF offset = dragOffset();
    QPen pen(QColor(0x3d, 0xae, 0xe9), 0, Qt::DashLine);
    painter.setBrush(Qt::NoBrush);
    if (m_dragging) {
        const QList<Okular::Annotation *> annotations = selection();
        for (const Okular::Annotation *annotation : annotations) {
            Ink::Brush brush;
            brush.color = annotation->style().color();
            brush.opacity = annotation->style().opacity();
            painter.save();
            painter.translate(offset);
            Ink::paint(painter, brush, lanesOf(static_cast<const Okular::InkAnnotation *>(annotation), m_pageSize));
            painter.restore();
        }
    }
    painter.setPen(pen);
    if (!m_lasso.isEmpty()) {
        painter.drawPolyline(m_lasso);
    }
    const QRectF selected = selectionRect();
    if (!selected.isNull()) {
        painter.drawRect(selected.translated(offset));
    }
}

QList<Okular::Annotation *> InkLassoEngine::commit()
{
    const QPointF offset = dragOffset();
    m_dragging = false;
    const QList<Okular::Annotation *> annotations = selection();
    if (offset.isNull() || annotations.isEmpty()) {
        return {};
    }

    // Annotation::translate() works on the unrotated page
    const double x = offset.x() / m_pageSize.width();
    const double y = offset.y() / m_pageSize.height();
    Okular::NormalizedPoint delta(x, y);
    switch (m_page->rotation()) {
    case Okular::Rotation90:
        delta = Okular::NormalizedPoint(y, -x);
        break;
    case Okular::Rotation180:
        delta = Okular::NormalizedPoint(-x, -y);
        break;
    case Okular::Rotation270:
        delta = Okular::NormalizedPoint(-y, x);
        break;
    case Okular::Rotation0:
        break;
    }

    const int pageNumber = m_page->number();
    m_document->beginUndoMacro(i18nc("move a collection of annotations", "move annotations"));
    for (Okular::Annotation *annotation : annotations) {
        if (m_document->canModifyPageAnnotation(annotation)) {
            m_document->translatePageAnnotation(pageNumber, annotation, delta);
        }
    }
    m_document->endUndoMacro();
    return {};
}

bool InkLassoEngine::keyPressed(int key)
{
    if (key == Qt::Key_Escape) {
        if (!busy() && !hasSelection()) {
            return false;
        }
        reset();
        return true;
    }
    if (key != Qt::Key_Delete || busy() || !hasSelection()) {
        return false;
    }
    QList<Okular::Annotation *> remove;
    const QList<Okular::Annotation *> annotations = selection();
    for (Okular::Annotation *annotation : annotations) {
        if (m_document->canRemovePageAnnotation(annotation)) {
            remove.append(annotation);
        }
    }
    const int pageNumber = m_page->number();
    reset();
    if (!remove.isEmpty()) {
        m_document->removePageAnnotations(pageNumber, remove);
    }
    return true;
}

void InkLassoEngine::clear()
{
    m_lasso.clear();
    m_selected.clear();
    m_dragging = false;
}

QCursor InkLassoEngine::toolCursor(double, qreal) const
{
    return Qt::ArrowCursor;
}
