/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_CANVASVIEW_H
#define OKULARINK_CANVASVIEW_H

#include "canvasdocument.h"
#include "inkbrush.h"

#include <QElapsedTimer>
#include <QList>
#include <QPixmap>
#include <QPolygonF>
#include <QUrl>
#include <QWidget>

class CanvasDocument;

/** Infinite, zoomable paper. widget position = content position (points) * scale + pan. */
class CanvasView : public QWidget
{
    Q_OBJECT
public:
    enum class Mode { Pen, Eraser, Lasso, Arrange };

    explicit CanvasView(CanvasDocument *document, QWidget *parent = nullptr);

    void setMode(Mode mode);
    void setBrush(const Ink::Brush &brush);

    void zoomBy(double factor);
    /** Zoom 100% with the content in the top left corner. */
    void resetView();
    /** Ends whatever the pointer is doing, keeping the result. Call before saving. */
    void finishInteraction();

    void pasteImage();
    /** Places an image or PDF item in the middle of the view; the size is in points. */
    QRectF insertRect(const QSizeF &size) const;

Q_SIGNALS:
    void urlsDropped(const QList<QUrl> &urls);

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void tabletEvent(QTabletEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    enum class Action { None, Draw, Erase, Pan, Lasso, Move, Resize };

    QPointF toContent(QPointF widgetPos) const;
    void press(QPointF pos, double pressure, bool eraser, bool pan);
    void move(QPointF pos, double pressure);
    void release();
    void eraseAlong(QPointF a, QPointF b);
    void zoomAt(QPointF pos, double factor);
    void touch(class QTouchEvent *event);
    bool foreignMouse(const class QMouseEvent *event) const;
    void documentChanged();
    void strokeAppended();
    void invalidate();
    void renderCache();
    /** Repaints an area (content coordinates) of a valid cache. */
    void repairCache(const QRectF &area);
    void paintContent(QPainter &painter, const QRectF &area);
    void updateCursor(bool eraserEnd = false);
    void clearSelection();
    void deleteSelection();
    QRectF selectionRect() const;
    QRectF resizeHandle(const QRectF &itemRect) const;

    CanvasDocument *m_document;
    Ink::Brush m_brush;
    Mode m_mode = Mode::Pen;
    Action m_action = Action::None;

    double m_scale = 96.0 / 72.0;
    QPointF m_pan = QPointF(40, 40);
    QPixmap m_cache;
    bool m_cacheValid = false;

    QList<Ink::Sample> m_live;
    QList<CanvasStroke> m_rubbed; ///< what is left while erasing; the document changes on release
    bool m_rubbedAny = false;
    QList<int> m_selectedStrokes;
    QList<int> m_selectedItems;
    QPolygonF m_lasso; ///< content coordinates
    QPointF m_last; ///< widget coordinates
    QPointF m_dragStart; ///< content coordinates
    QPointF m_dragDelta;
    QRectF m_resized;

    bool m_fromTablet = false;
    bool m_seenTablet = false;
    bool m_space = false;
    Qt::MouseButton m_button = Qt::NoButton;
    QElapsedTimer m_tabletTime;
    QElapsedTimer m_shownTime;
    QPoint m_shownPos; ///< where the pointer was then, global

    qsizetype m_touchCount = 0;
    QPointF m_touchCentre;
    double m_touchSpread = 0;
};

#endif
