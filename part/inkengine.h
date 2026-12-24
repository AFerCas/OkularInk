/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef OKULARINK_INKENGINE_H
#define OKULARINK_INKENGINE_H

#include <QPolygonF>
#include <QSizeF>
#include <QStringList>

#include <memory>

#include "annotationtools.h"
#include "inkbrush.h"

namespace Okular
{
class Annotation;
class Document;
class InkAnnotation;
}

/**
 * @short Common part of the ink tools: pen state, the eraser end of the pen, cursor.
 *
 * Unlike the other engines these stay alive (and active) after an operation.
 * Event coordinates are normalized to the page as displayed (with the user's rotation).
 * Inside the engines everything else is in points of that displayed page.
 */
class InkEngine : public AnnotatorEngine
{
public:
    /** Eraser size on screen. */
    static constexpr double EraserRadiusPixels = 8.0;

    InkEngine(const QDomElement &engineElement, Okular::Document *document);
    ~InkEngine() override;

    void setPenState(double pressure, bool eraserEnd) override;
    QRect event(EventType type, Button button, Modifiers modifiers, double nX, double nY, double xScale, double yScale, const Okular::Page *page) override;
    void paint(QPainter *painter, double xScale, double yScale, const QRect &clipRect) override;
    QList<Okular::Annotation *> end() override;

    /** True between press and release. */
    bool busy() const;
    /** Forgets an unfinished operation and any selection. */
    void reset();
    /** True if something stays on screen after release, so the engine must stay on its page. */
    virtual bool hasSelection() const;
    /** Returns true if the key was used. */
    virtual bool keyPressed(int key);
    /** Cursor for a page shown at @p pixelsPerPoint. */
    QCursor cursorFor(double pixelsPerPoint, qreal devicePixelRatio) const;

protected:
    virtual void start(QPointF pos) = 0;
    virtual void move(QPointF pos) = 0;
    /** Returns true if end() has to be called. */
    virtual bool finish(QPointF pos) = 0;
    /** Item-relative rectangle that needs repainting. */
    virtual QRect dirtyRect() const = 0;
    /** The painter is scaled to points. */
    virtual void paintPoints(QPainter &painter) = 0;
    virtual QList<Okular::Annotation *> commit();
    virtual void clear() = 0;
    virtual QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const = 0;
    virtual bool isEraser() const;

    QRect toPixels(const QRectF &points) const;

    Okular::Document *m_document;
    const Okular::Page *m_page = nullptr;
    QSizeF m_pageSize; ///< of m_page, in points
    double m_xPixelsPerPoint = 1.0;
    double m_yPixelsPerPoint = 1.0;
    double m_pressure = 0.5;

private:
    bool m_eraserEnd = false;
    bool m_flipped = false; ///< the current stroke is made with the eraser end
    bool m_busy = false;
    std::unique_ptr<InkEngine> m_flipEraser;
    QDomElement m_emptyElement;
};

/** @short One stroke of a pen, returned by end() as one ink annotation. */
class InkPenEngine : public InkEngine
{
public:
    InkPenEngine(const QDomElement &engineElement, Okular::Document *document);

    const Ink::Brush &brush() const;
    /** The lanes of the stroke last returned by end(), in points of the displayed page. */
    const Ink::Lanes &finishedLanes() const;

protected:
    void start(QPointF pos) override;
    void move(QPointF pos) override;
    bool finish(QPointF pos) override;
    QRect dirtyRect() const override;
    void paintPoints(QPainter &painter) override;
    QList<Okular::Annotation *> commit() override;
    void clear() override;
    QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const override;

private:
    void add(QPointF pos);

    Ink::Brush m_brush;
    QList<Ink::Sample> m_samples;
    Ink::Lanes m_lanes;
    Ink::Lanes m_finishedLanes;
    mutable QCursor m_cursor;
    mutable double m_cursorScale = -1;
    mutable qreal m_cursorDpr = -1;
};

/** @short Removes every ink annotation the drag touches, as one undo step. */
class InkEraserEngine : public InkEngine
{
public:
    InkEraserEngine(const QDomElement &engineElement, Okular::Document *document);

protected:
    void start(QPointF pos) override;
    void move(QPointF pos) override;
    bool finish(QPointF pos) override;
    QRect dirtyRect() const override;
    void paintPoints(QPainter &painter) override;
    QList<Okular::Annotation *> commit() override;
    void clear() override;
    QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const override;
    bool isEraser() const override;

private:
    void sweep(QPointF from, QPointF to);

    QPointF m_last;
    QStringList m_touched; ///< unique names
    QRectF m_dirty;
};

/** @short Encircles ink annotations, then moves or deletes them. */
class InkLassoEngine : public InkEngine
{
public:
    InkLassoEngine(const QDomElement &engineElement, Okular::Document *document);

    bool hasSelection() const override;
    bool keyPressed(int key) override;

protected:
    void start(QPointF pos) override;
    void move(QPointF pos) override;
    bool finish(QPointF pos) override;
    QRect dirtyRect() const override;
    void paintPoints(QPainter &painter) override;
    QList<Okular::Annotation *> commit() override;
    void clear() override;
    QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const override;

private:
    QList<Okular::Annotation *> selection() const;
    QRectF selectionRect() const;
    QPointF dragOffset() const;
    void select();

    QPolygonF m_lasso;
    QStringList m_selected; ///< unique names
    QPointF m_dragStart;
    QPointF m_dragEnd;
    bool m_dragging = false;
};

#endif
