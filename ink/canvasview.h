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
#include <QPointer>
#include <QPolygonF>
#include <QTimer>
#include <QUrl>
#include <QWidget>

class CanvasDocument;
class QTextEdit;

/** Infinite, zoomable paper. widget position = content position (points) * scale + pan. */
class CanvasView : public QWidget
{
    Q_OBJECT
public:
    enum class Mode { Pen, Eraser, Lasso, Text, Space };

    explicit CanvasView(CanvasDocument *document, QWidget *parent = nullptr);

    void setMode(Mode mode);
    Mode mode() const
    {
        return m_mode;
    }
    void setBrush(const Ink::Brush &brush);
    void setEraser(double radiusPixels, bool wholeStrokes);
    /** For new text, and for the text being typed. */
    void setTextStyle(double fontSize, const QColor &color, bool bold);

    void zoomBy(double factor);
    /** 1.0 is 100 %; keeps the middle of the view. */
    void setZoom(double zoom);
    /** Shows everything, at most at 100 %. */
    void zoomToFit();
    /** Zoom 100% with the content in the top left corner. */
    void resetView();
    /** Ends whatever the pointer is doing, keeping the result. Call before saving. */
    void finishInteraction();

    /** Drawing or dragging right now. Text being typed is known to the document. */
    bool isBusy() const
    {
        return m_action != Action::None;
    }
    bool isTyping() const
    {
        return m_editor;
    }

    bool hasSelection() const
    {
        return !m_selectedStrokes.isEmpty() || !m_selectedItems.isEmpty();
    }
    void selectAll();
    void copySelection();
    void cutSelection();
    void duplicateSelection();
    void deleteSelection();
    void recolorSelection(const QColor &color);
    void thickenSelection(double factor);
    bool selectionHasText() const;
    bool isSelectionBold() const;
    void boldSelection(bool bold);
    /** Of the selection, else of the text being typed, else of new texts. */
    bool isMarkdown() const;
    void setMarkdown(bool markdown);
    /** What new texts are. */
    void setNewMarkdown(bool markdown);
    /** The selected texts, or the selected lines of the text being typed, or all of it: into a code block and back. */
    void toggleCodeBlock();
    void rotateSelection(double degrees);
    static bool canPaste();
    /** Copied ink and items, a picture or text, in the middle of the view or at @p at (widget position). */
    void paste(const QPointF *at = nullptr);

    /** Shown beside the selection. The view becomes its parent. */
    void setSelectionBar(QWidget *bar);
    /** A line of text at the bottom, empty for none. */
    void setNotice(const QString &notice);
    /** Places an image or PDF item in the middle of the view; the size is in points. */
    QRectF insertRect(const QSizeF &size) const;

Q_SIGNALS:
    void urlsDropped(const QList<QUrl> &urls);
    void selectionChanged();
    /** The view itself went to the lasso, to show what was pasted, or to the text tool. */
    void modeChanged(CanvasView::Mode mode);
    void zoomChanged(int percent);
    /** The text being typed, see CanvasDocument::setOpenText(). */
    void textEdited();
    /** An existing text was opened; its style is the current one now. */
    void textStyleChanged(double fontSize, const QColor &color, bool bold);
    /** isMarkdown() may have changed because typing began or ended. */
    void markdownChanged();
    void contextMenuRequested(QPoint globalPos, QPointF pos);

protected:
    bool eventFilter(QObject *object, QEvent *event) override;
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
    enum class Action { None, Draw, Erase, Pan, Lasso, Move, Scale, Width, Rotate, Type };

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
    void repairPixels(const QRect &pixels);
    void paintContent(QPainter &painter, const QRectF &area);
    /** What is being dragged, at its new place. */
    void paintLifted(QPainter &painter);
    void lift();
    void paintElements(QPainter &painter, const QList<int> &strokes, const QList<int> &items, double pixelsPerPoint) const;
    bool isLifted() const
    {
        return m_action == Action::Move || m_action == Action::Scale || m_action == Action::Width || m_action == Action::Rotate;
    }
    void panBy(QPointF delta);
    void glide();
    void setScale(double scale, QPointF pan);
    void holdStill();
    int holdTime() const;
    void hover(QPointF pos);
    void requestMenu(QPointF pos);
    void select(const QList<int> &strokes, const QList<int> &items);
    void selectOnly(QPointF at);
    void openEditor(QPointF at);
    void commitText();
    void styleEditor();
    void styleBlocks();
    QString editedText() const;
    void updateOpenText();
    void typed(int position, int removed, int added);
    bool typeKey(QKeyEvent *event);
    void placeOverlays();
    /** For a new text beginning at @p left (content coordinates): what fits into the window, within reason. */
    double newTextWidth(double left) const;
    void dragTextWidth(double pixels);
    void placeBar();
    /** -1 for none, 0 to 3 for the corners from the top left clockwise, 4 for the width of a text, 5 for turning. */
    int handleAt(QPointF at) const;
    QPointF handlePos(int handle) const;
    QList<int> handles() const;
    QRectF framedSelection() const;
    void updateCursor(bool eraserEnd = false);
    void clearSelection();
    QRectF selectionRect() const;

    CanvasDocument *m_document;
    Ink::Brush m_brush;
    Mode m_mode = Mode::Pen;
    Action m_action = Action::None;

    double m_scale = 96.0 / 72.0;
    QPointF m_pan = QPointF(40, 40);
    QPixmap m_cache;
    bool m_cacheValid = false;
    double m_cacheScale = 1; ///< what the cache was painted with
    QPointF m_cachePan;
    qint64 m_renderTime = 0; ///< milliseconds the last full painting took
    QTimer m_zoomTimer; ///< while it runs, a slow note is stretched instead of painted anew
    QPointF m_panRest; ///< less than a pixel

    QList<Ink::Sample> m_live;
    QList<CanvasStroke> m_rubbed; ///< what is left while erasing; the document changes on release
    bool m_rubbedAny = false;
    double m_eraserPixels = 8.0;
    bool m_wholeStrokes = false;
    QList<int> m_selectedStrokes; ///< ascending
    QList<int> m_selectedItems;
    QPixmap m_lifted; ///< a large selection being dragged, as a picture
    bool m_spacing = false; ///< the dragged elements are those below m_dragStart, not a selection
    int m_handle = -1;
    double m_factor = 1;
    double m_textWidth = 0;
    double m_angle = 0; ///< degrees the selection is being turned
    double m_startAngle = 0; ///< of a single item
    QPolygonF m_lasso; ///< content coordinates
    QPointF m_last; ///< widget coordinates
    QPointF m_pressPos; ///< widget coordinates
    bool m_tap = false; ///< has stayed where it was pressed; a closed lasso ends there too
    QPointF m_dragStart; ///< content coordinates
    QPointF m_dragDelta;

    QTimer m_holdTimer;
    QRectF m_liveBox;
    QPointF m_holdPos; ///< widget coordinates
    qsizetype m_holdCount = 0; ///< samples when the pen came to rest
    QList<QList<Ink::Sample>> m_shape; ///< the clean shape, replaces the live stroke

    double m_fontSize = 14;
    QColor m_textColor = QColor(0x11, 0x11, 0x11);
    bool m_textBold = false;
    QTextEdit *m_editor = nullptr;
    int m_edited = -1; ///< item, -1 for a new text
    QRectF m_editRect;
    QWidget *m_textGrip = nullptr; ///< at the right edge of the text being typed
    double m_gripWidth = 0; ///< of the text when the grip was caught
    double m_editSize = 14;
    QColor m_editColor;
    bool m_editBold = false;
    bool m_textMarkdown = false; ///< of new texts; CanvasPart turns it on
    bool m_editMarkdown = false;

    QPointer<QWidget> m_bar;
    QTimer m_barTimer;
    double m_barScale = 0; ///< the view the bar was placed in
    QPointF m_barPan;
    QString m_notice;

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
    QElapsedTimer m_touchTime;
    QPointF m_speed; ///< pixels per millisecond
    QTimer m_glideTimer;
};

#endif
