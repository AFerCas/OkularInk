/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef OKULARINK_INKENGINE_H
#define OKULARINK_INKENGINE_H

#include <QPolygonF>
#include <QSizeF>
#include <QStringList>

#include <functional>
#include <memory>

#include "annotationtools.h"
#include "core/area.h"
#include "inkbrush.h"

namespace Okular
{
class Annotation;
class Document;
class InkAnnotation;
class Page;
}

class QPainter;

/** Ink that has to be painted over the page until a render shows its final state. */
struct InkRepaint {
    QString name; ///< of the annotation
    Ink::Brush brush;
    Ink::Lanes lanes; ///< empty if the annotation is gone
    quint64 renderSerial = 0; ///< renders started after this one show the final state
    Okular::NormalizedRect boundary; ///< to notice that it was moved
    Ink::Lanes cover; ///< old ink that is still in the page pixmap, painted white
    quint64 hiddenSerial = 0; ///< the page pixmap contains the old ink until a render after this one; 0: it does not
    bool erased = false; ///< the eraser was at work on this page
};

/**
 * Paints the page without its ink. The painter is at the top left of the uncropped page, in pixels.
 * Returns false, and paints nothing, if there is no such picture yet.
 */
using InkBackground = std::function<bool(QPainter *painter, const QRect &clipRect)>;

/** Paints the ink that is in the page pixmap, except what an eraser is working on. The painter is scaled to points. */
void paintPageInk(QPainter &painter, const Okular::Page *page);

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

    void setBackground(const InkBackground &background);
    /** True if the next stroke erases. */
    bool erases() const;

    /** True between press and release. */
    bool busy() const;
    /** Forgets an unfinished operation and any selection. */
    void reset();
    /** True if something stays on screen after release, so the engine must stay on its page. */
    virtual bool hasSelection() const;
    /** Returns true if the key was used. */
    virtual bool keyPressed(int key);
    /** A new pixmap of the page is on screen. Returns true if the page has to be repainted. */
    virtual bool renderArrived(int pageNumber, quint64 serial);
    /** After end(): what is not yet in the page pixmap. */
    virtual QList<InkRepaint> takeRepaints();
    /** Cursor for a page shown at @p pixelsPerPoint. */
    QCursor cursorFor(double pixelsPerPoint, qreal devicePixelRatio) const;

protected:
    virtual void start(QPointF pos) = 0;
    virtual void move(QPointF pos) = 0;
    /** Returns true if end() has to be called. */
    virtual bool finish(QPointF pos) = 0;
    /** Item-relative rectangle that needs repainting. */
    virtual QRect dirtyRect() const = 0;
    /** Called before paintPoints(). The painter is not yet scaled. */
    virtual void paintBelow(QPainter *painter, const QRect &clipRect);
    /** The painter is scaled to points. */
    virtual void paintPoints(QPainter &painter) = 0;
    virtual QList<Okular::Annotation *> commit();
    virtual void clear() = 0;
    virtual QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const = 0;
    virtual bool isEraser() const;

    QRect toPixels(const QRectF &points) const;

    Okular::Document *m_document;
    InkBackground m_background;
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

/**
 * @short Rubs out the ink under its tip, one undo step per drag.
 *
 * During a drag the ink of the page is hidden in the page pixmap and painted here, so that
 * the result is visible at once and whatever is below the ink stays as it is.
 * Until that pixmap arrives the page is painted from a picture without ink (InkBackground).
 */
class InkEraserEngine : public InkEngine
{
public:
    InkEraserEngine(const QDomElement &engineElement, Okular::Document *document);
    ~InkEraserEngine() override;

    bool renderArrived(int pageNumber, quint64 serial) override;
    QList<InkRepaint> takeRepaints() override;

protected:
    void start(QPointF pos) override;
    void move(QPointF pos) override;
    bool finish(QPointF pos) override;
    QRect dirtyRect() const override;
    void paintBelow(QPainter *painter, const QRect &clipRect) override;
    void paintPoints(QPainter &painter) override;
    QList<Okular::Annotation *> commit() override;
    void clear() override;
    QCursor toolCursor(double pixelsPerPoint, qreal devicePixelRatio) const override;
    bool isEraser() const override;

private:
    struct Target {
        QString name;
        Ink::Brush brush;
        Ink::Lanes lanes; ///< what is left
        Ink::Lanes original;
        QRectF bounds;
        bool external; ///< is part of the page pixmap
        bool touched = false;
    };
    /** False as long as the page pixmap still shows the ink. */
    bool hidden() const;
    void showAgain();

    QPointF m_last;
    QRectF m_dirty; ///< changed by the last event
    QList<Target> m_targets;
    bool m_clean = false; ///< what is painted now is on a page without ink
    bool m_active = false; ///< annotations of the page are marked as being erased
    int m_pageNumber = -1;
    quint64 m_hiddenSerial = 0; ///< renders after this one do not show the ink
    quint64 m_arrivedSerial = 0;
    QList<InkRepaint> m_repaints;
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
