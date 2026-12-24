/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasview.h"

#include "canvasdocument.h"

#include <QClipboard>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGuiApplication>
#include <QInputDevice>
#include <QKeyEvent>
#include <QLineF>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointingDevice>
#include <QStyleHints>
#include <QTabletEvent>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace
{
constexpr double EraserPixels = 8.0;
constexpr double HandlePixels = 14.0;
constexpr double ActualSize = 96.0 / 72.0;
constexpr double MinScale = 0.1 * ActualSize; // 10 %, further out writing is only dust
constexpr double MaxScale = 20.0;
constexpr double WheelZoom = 1.00065; // per 1/8 degree: 8 % for one notch of a mouse wheel
constexpr double PinchZoom = 0.6; // below 1 the paper zooms less than the fingers spread
}

CanvasView::CanvasView(CanvasDocument *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_brush(Ink::defaultBrush(Ink::Tool::Ballpoint))
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(false);
    setAcceptDrops(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(m_document, &CanvasDocument::changed, this, &CanvasView::documentChanged);
    connect(m_document, &CanvasDocument::strokeAppended, this, &CanvasView::strokeAppended);
    updateCursor();
}

QPointF CanvasView::toContent(QPointF widgetPos) const
{
    return (widgetPos - m_pan) / m_scale;
}

void CanvasView::setMode(Mode mode)
{
    finishInteraction();
    m_mode = mode;
    clearSelection();
    updateCursor();
}

void CanvasView::setBrush(const Ink::Brush &brush)
{
    finishInteraction();
    m_brush = brush;
    updateCursor();
}

void CanvasView::updateCursor(bool eraserEnd)
{
    if (m_action == Action::Pan) {
        setCursor(Qt::ClosedHandCursor);
    } else if (m_space) {
        setCursor(Qt::OpenHandCursor);
    } else if (eraserEnd || m_mode == Mode::Eraser) {
        setCursor(Ink::eraserCursor(EraserPixels, devicePixelRatioF()));
    } else if (m_mode == Mode::Pen) {
        setCursor(Ink::nibCursor(m_document->onPaper(m_brush), m_scale, devicePixelRatioF()));
    } else if (m_mode == Mode::Lasso) {
        setCursor(Qt::CrossCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void CanvasView::zoomAt(QPointF pos, double factor)
{
    const double scale = std::clamp(m_scale * factor, MinScale, MaxScale);
    m_pan = pos - (pos - m_pan) * (scale / m_scale);
    m_scale = scale;
    updateCursor();
    invalidate();
}

void CanvasView::zoomBy(double factor)
{
    zoomAt(QPointF(width() / 2.0, height() / 2.0), factor);
}

void CanvasView::resetView()
{
    m_scale = ActualSize;
    const QRectF content = m_document->contentRect();
    m_pan = content.isEmpty() ? QPointF(40, 40) : QPointF(40, 40) - content.topLeft() * m_scale;
    updateCursor();
    invalidate();
}

void CanvasView::invalidate()
{
    m_cacheValid = false;
    update();
}

void CanvasView::documentChanged()
{
    // indices may be stale now
    if (m_action != Action::Pan) {
        m_action = Action::None;
    }
    m_live.clear();
    m_rubbed.clear();
    m_lasso.clear();
    clearSelection();
    updateCursor(); // the paper may have changed
}

void CanvasView::strokeAppended()
{
    if (m_cacheValid) {
        const CanvasStroke &stroke = m_document->strokes().constLast();
        QPainter painter(&m_cache);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.translate(m_pan);
        painter.scale(m_scale, m_scale);
        Ink::paint(painter, m_document->onPaper(stroke.brush), stroke.lanes);
    }
    update();
}

void CanvasView::clearSelection()
{
    m_selectedStrokes.clear();
    m_selectedItems.clear();
    m_dragDelta = QPointF();
    invalidate();
}

void CanvasView::deleteSelection()
{
    finishInteraction();
    if (!m_selectedStrokes.isEmpty() || !m_selectedItems.isEmpty()) {
        const QList<int> strokes = m_selectedStrokes;
        const QList<int> items = m_selectedItems;
        m_document->removeElements(strokes, items);
    }
}

QRectF CanvasView::selectionRect() const
{
    QRectF rect;
    for (const int index : m_selectedStrokes) {
        rect = rect.united(m_document->strokes().at(index).bounds);
    }
    for (const int index : m_selectedItems) {
        rect = rect.united(m_document->items().at(index).rect);
    }
    return rect;
}

QRectF CanvasView::resizeHandle(const QRectF &itemRect) const
{
    const double side = HandlePixels / m_scale;
    return QRectF(itemRect.right() - side / 2, itemRect.bottom() - side / 2, side, side);
}

void CanvasView::press(QPointF pos, double pressure, bool eraser, bool pan)
{
    finishInteraction();
    // the second half of a double click on the note's symbol in a document must not draw
    if (m_shownTime.isValid() && m_shownTime.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval()
        && (mapToGlobal(pos) - m_shownPos).manhattanLength() < 2 * QGuiApplication::styleHints()->startDragDistance()) {
        return;
    }
    m_last = pos;
    const QPointF at = toContent(pos);
    m_dragStart = at;
    m_dragDelta = QPointF();

    if (pan || m_space) {
        m_action = Action::Pan;
        updateCursor();
    } else if (eraser || m_mode == Mode::Eraser) {
        clearSelection();
        m_action = Action::Erase;
        m_rubbed = m_document->strokes();
        m_rubbedAny = false;
        eraseAlong(at, at);
    } else if (m_mode == Mode::Pen) {
        m_action = Action::Draw;
        m_live = {Ink::Sample {at, pressure}};
    } else if (m_mode == Mode::Lasso) {
        if (selectionRect().contains(at)) {
            m_action = Action::Move;
            invalidate(); // take the selection out of the cache
        } else {
            clearSelection();
            m_action = Action::Lasso;
            m_lasso.clear();
            m_lasso.append(at);
        }
    } else {
        const QList<CanvasItem> &items = m_document->items();
        if (m_selectedItems.size() == 1 && resizeHandle(items.at(m_selectedItems.constFirst()).rect).contains(at)) {
            m_action = Action::Resize;
            m_resized = items.at(m_selectedItems.constFirst()).rect;
        } else {
            clearSelection();
            for (int i = items.size() - 1; i >= 0; --i) {
                if (items.at(i).rect.contains(at)) {
                    m_selectedItems = {i};
                    m_action = Action::Move;
                    break;
                }
            }
        }
        invalidate();
    }
    update();
}

void CanvasView::move(QPointF pos, double pressure)
{
    const QPointF at = toContent(pos);
    switch (m_action) {
    case Action::None:
        return;
    case Action::Draw:
        m_live.append(Ink::Sample {at, pressure});
        break;
    case Action::Erase:
        eraseAlong(toContent(m_last), at);
        break;
    case Action::Pan:
        m_pan += pos - m_last;
        invalidate();
        break;
    case Action::Lasso:
        m_lasso.append(at);
        break;
    case Action::Move:
        m_dragDelta = at - m_dragStart;
        break;
    case Action::Resize: {
        const QRectF original = m_document->items().at(m_selectedItems.constFirst()).rect;
        if (original.width() > 0 && original.height() > 0) {
            // keeps the aspect ratio
            const double factor = std::max({(at.x() - original.left()) / original.width(), (at.y() - original.top()) / original.height(), 10.0 / original.width()});
            m_resized = QRectF(original.topLeft(), original.size() * factor);
        }
        break;
    }
    }
    m_last = pos;
    update();
}

void CanvasView::release()
{
    // reset first: the document signals come back into this view
    const Action action = m_action;
    m_action = Action::None;
    switch (action) {
    case Action::None:
        break;
    case Action::Draw: {
        const QList<Ink::Sample> samples = m_live;
        m_live.clear();
        m_document->addStroke(m_brush, samples);
        break;
    }
    case Action::Erase: {
        const QList<CanvasStroke> strokes = m_rubbed;
        m_rubbed.clear();
        if (m_rubbedAny) {
            m_document->replaceStrokes(strokes);
        }
        break;
    }
    case Action::Pan:
        break;
    case Action::Lasso: {
        const QList<CanvasStroke> &strokes = m_document->strokes();
        for (int i = 0; i < strokes.size(); ++i) {
            const QList<Ink::Sample> &samples = strokes.at(i).samples;
            const auto inside = std::count_if(samples.begin(), samples.end(), [this](const Ink::Sample &sample) { return m_lasso.containsPoint(sample.pos, Qt::OddEvenFill); });
            if (inside * 2 >= samples.size()) {
                m_selectedStrokes.append(i);
            }
        }
        const QList<CanvasItem> &items = m_document->items();
        for (int i = 0; i < items.size(); ++i) {
            if (m_lasso.containsPoint(items.at(i).rect.center(), Qt::OddEvenFill)) {
                m_selectedItems.append(i);
            }
        }
        m_lasso.clear();
        break;
    }
    case Action::Move: {
        const QList<int> strokes = m_selectedStrokes;
        const QList<int> items = m_selectedItems;
        const QPointF delta = m_dragDelta;
        m_dragDelta = QPointF();
        m_document->moveElements(strokes, items, delta);
        m_selectedStrokes = strokes; // stays selected
        m_selectedItems = items;
        break;
    }
    case Action::Resize: {
        const QList<int> items = m_selectedItems;
        m_document->setItemRect(items.constFirst(), m_resized);
        m_selectedItems = items;
        break;
    }
    }
    m_button = Qt::NoButton;
    updateCursor();
    if (action == Action::Draw) {
        update(); // strokeAppended() already painted it into the cache
    } else {
        invalidate();
    }
}

void CanvasView::finishInteraction()
{
    if (m_action != Action::None) {
        release();
    }
}

void CanvasView::eraseAlong(QPointF a, QPointF b)
{
    const QRectF changed = CanvasDocument::erase(&m_rubbed, a, b, EraserPixels / m_scale);
    if (!changed.isNull()) {
        m_rubbedAny = true;
        repairCache(changed);
    }
    update();
}

void CanvasView::renderCache()
{
    const qreal dpr = devicePixelRatioF();
    const QSize pixels = size() * dpr;
    if (m_cacheValid && m_cache.size() == pixels && qFuzzyCompare(m_cache.devicePixelRatio(), dpr)) {
        return;
    }
    m_cache = QPixmap(pixels);
    m_cache.setDevicePixelRatio(dpr);
    m_cache.fill(m_document->paperColor()); // chosen per note, whatever the theme

    QPainter painter(&m_cache);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.translate(m_pan);
    painter.scale(m_scale, m_scale);
    const QRectF visible(toContent(QPointF(0, 0)), toContent(QPointF(width(), height())));
    paintContent(painter, visible);
    m_cacheValid = true;
}

void CanvasView::repairCache(const QRectF &area)
{
    if (!m_cacheValid) {
        return; // will be painted as a whole
    }
    QPainter painter(&m_cache);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect pixels = QRectF(area.topLeft() * m_scale + m_pan, area.size() * m_scale).toAlignedRect().adjusted(-1, -1, 1, 1);
    painter.setClipRect(pixels);
    painter.fillRect(pixels, m_document->paperColor());
    painter.translate(m_pan);
    painter.scale(m_scale, m_scale);
    paintContent(painter, QRectF(toContent(pixels.topLeft()), QSizeF(pixels.size()) / m_scale));
}

void CanvasView::paintContent(QPainter &painter, const QRectF &area)
{
    if (m_scale >= 0.2) { // further out the lines would only make it grey
        m_document->paintBackground(painter, area);
    }

    const bool moving = m_action == Action::Move;
    const QList<CanvasItem> &items = m_document->items();
    for (int i = 0; i < items.size(); ++i) {
        const bool lifted = (moving || m_action == Action::Resize) && m_selectedItems.contains(i);
        if (!lifted && items.at(i).rect.intersects(area)) {
            m_document->paintItem(painter, items.at(i), items.at(i).rect, m_scale * devicePixelRatioF());
        }
    }
    const QList<CanvasStroke> &strokes = m_action == Action::Erase ? m_rubbed : m_document->strokes();
    for (int i = 0; i < strokes.size(); ++i) {
        if ((moving && m_selectedStrokes.contains(i)) || !strokes.at(i).bounds.intersects(area)) {
            continue;
        }
        painter.save();
        Ink::paint(painter, m_document->onPaper(strokes.at(i).brush), strokes.at(i).lanes);
        painter.restore();
    }
}

void CanvasView::paintEvent(QPaintEvent *)
{
    if (size().isEmpty()) {
        return;
    }
    renderCache();

    QPainter painter(this);
    painter.drawPixmap(0, 0, m_cache);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(m_pan);
    painter.scale(m_scale, m_scale);

    if (m_action == Action::Draw && !m_live.isEmpty()) {
        painter.save();
        Ink::paint(painter, m_document->onPaper(m_brush), Ink::makeLanes(m_brush, m_live));
        painter.restore();
    }

    const double pixels = m_scale * devicePixelRatioF();
    if (m_action == Action::Resize) {
        const CanvasItem &item = m_document->items().at(m_selectedItems.constFirst());
        m_document->paintItem(painter, item, m_resized, pixels);
    } else if (m_action == Action::Move) {
        painter.save();
        painter.translate(m_dragDelta);
        for (const int index : std::as_const(m_selectedItems)) {
            const CanvasItem &item = m_document->items().at(index);
            m_document->paintItem(painter, item, item.rect, pixels);
        }
        for (const int index : std::as_const(m_selectedStrokes)) {
            const CanvasStroke &stroke = m_document->strokes().at(index);
            painter.save();
            Ink::paint(painter, m_document->onPaper(stroke.brush), stroke.lanes);
            painter.restore();
        }
        painter.restore();
    }

    QPen outline(QColor(0x1d, 0x76, 0xd2), 1.0, Qt::DashLine);
    outline.setCosmetic(true);
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    if (m_action == Action::Lasso) {
        painter.drawPolyline(m_lasso);
    }
    if (!m_selectedStrokes.isEmpty() || !m_selectedItems.isEmpty()) {
        const QRectF rect = m_action == Action::Resize ? m_resized : selectionRect().translated(m_dragDelta);
        painter.drawRect(rect);
        if (m_mode == Mode::Arrange) {
            painter.fillRect(resizeHandle(rect), outline.color());
        }
    }
}

void CanvasView::showEvent(QShowEvent *event)
{
    m_shownTime.start();
    m_shownPos = QCursor::pos();
    QWidget::showEvent(event);
}

void CanvasView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_cacheValid = false;
}

void CanvasView::tabletEvent(QTabletEvent *event)
{
    event->accept(); // so Qt does not synthesise mouse events
    m_seenTablet = true;
    m_tabletTime.start();
    const bool eraser = event->pointingDevice()->pointerType() == QPointingDevice::PointerType::Eraser;

    switch (event->type()) {
    case QEvent::TabletPress:
        if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
            setFocus(Qt::MouseFocusReason);
            press(event->position(), event->pressure(), eraser, event->button() == Qt::MiddleButton);
            m_fromTablet = true;
            m_button = event->button();
            if (eraser) {
                updateCursor(true);
            }
        }
        break;
    case QEvent::TabletMove:
        if (m_action != Action::None && m_fromTablet) {
            move(event->position(), event->pressure());
        } else if (m_action == Action::None) {
            updateCursor(eraser);
        }
        break;
    case QEvent::TabletRelease:
        if (m_fromTablet && event->button() == m_button) {
            release();
            m_fromTablet = false;
        }
        break;
    default:
        break;
    }
}

bool CanvasView::foreignMouse(const QMouseEvent *event) const
{
    // duplicates of tablet and touch input
    const QPointingDevice::PointerType type = event->pointingDevice()->pointerType();
    if (type == QPointingDevice::PointerType::Finger) {
        return true;
    }
    if (m_seenTablet && (type == QPointingDevice::PointerType::Pen || type == QPointingDevice::PointerType::Eraser)) {
        return true;
    }
    return m_fromTablet && m_action != Action::None;
}

void CanvasView::mousePressEvent(QMouseEvent *event)
{
    event->accept();
    if (foreignMouse(event) || (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton)) {
        return;
    }
    press(event->position(), 0.5, false, event->button() == Qt::MiddleButton);
    m_fromTablet = false;
    m_button = event->button();
}

void CanvasView::mouseMoveEvent(QMouseEvent *event)
{
    event->accept();
    if (!foreignMouse(event) && !m_fromTablet) {
        move(event->position(), 0.5);
    }
}

void CanvasView::mouseReleaseEvent(QMouseEvent *event)
{
    event->accept();
    if (!foreignMouse(event) && !m_fromTablet && event->button() == m_button) {
        release();
    }
}

void CanvasView::mouseDoubleClickEvent(QMouseEvent *event)
{
    // the default would call mousePressEvent() a second time
    event->accept();
}

bool CanvasView::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        QTouchEvent *touchEvent = static_cast<QTouchEvent *>(event);
        if (touchEvent->device()->type() == QInputDevice::DeviceType::TouchScreen) {
            touch(touchEvent);
            event->accept(); // no synthesised mouse events: a finger never draws
            return true;
        }
        break;
    }
    default:
        break;
    }
    return QWidget::event(event);
}

void CanvasView::touch(QTouchEvent *event)
{
    QList<QPointF> fingers;
    if (event->type() != QEvent::TouchEnd && event->type() != QEvent::TouchCancel) {
        const auto &points = event->points();
        for (const QEventPoint &point : points) {
            if (point.state() != QEventPoint::State::Released) {
                fingers.append(point.position());
            }
        }
    }
    // a resting palm must not move the paper while the pen is in use
    const bool penBusy = m_action != Action::None || (m_tabletTime.isValid() && m_tabletTime.elapsed() < 500);
    if (fingers.isEmpty() || penBusy) {
        m_touchCount = 0;
        return;
    }

    QPointF centre;
    for (const QPointF &finger : std::as_const(fingers)) {
        centre += finger;
    }
    centre /= fingers.size();
    double spread = 0;
    for (const QPointF &finger : std::as_const(fingers)) {
        spread += QLineF(centre, finger).length();
    }
    spread /= fingers.size();

    if (fingers.size() == m_touchCount) {
        m_pan += centre - m_touchCentre;
        if (fingers.size() > 1 && spread > 0 && m_touchSpread > 0) {
            zoomAt(centre, std::pow(spread / m_touchSpread, PinchZoom));
        } else {
            invalidate();
        }
    }
    m_touchCount = fingers.size();
    m_touchCentre = centre;
    m_touchSpread = spread;
}

void CanvasView::wheelEvent(QWheelEvent *event)
{
    event->accept();
    if (event->modifiers() & Qt::ControlModifier) {
        zoomAt(event->position(), std::pow(WheelZoom, std::clamp(event->angleDelta().y(), -240, 240)));
        return;
    }
    QPointF delta = event->pixelDelta().isNull() ? QPointF(event->angleDelta()) / 2.0 : QPointF(event->pixelDelta());
    if ((event->modifiers() & Qt::ShiftModifier) && delta.x() == 0) {
        delta = QPointF(delta.y(), 0);
    }
    m_pan += delta;
    invalidate();
}

void CanvasView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat()) {
            m_space = true;
            updateCursor();
        }
    } else if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && (!m_selectedStrokes.isEmpty() || !m_selectedItems.isEmpty())) {
        deleteSelection();
    } else if (event->key() == Qt::Key_Escape && (!m_selectedStrokes.isEmpty() || !m_selectedItems.isEmpty())) {
        finishInteraction();
        clearSelection();
    } else {
        QWidget::keyPressEvent(event);
    }
}

void CanvasView::keyReleaseEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_space = false;
        updateCursor();
    } else {
        QWidget::keyReleaseEvent(event);
    }
}

void CanvasView::focusOutEvent(QFocusEvent *event)
{
    m_space = false;
    updateCursor();
    QWidget::focusOutEvent(event);
}

void CanvasView::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void CanvasView::dropEvent(QDropEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
        Q_EMIT urlsDropped(event->mimeData()->urls());
    }
}

QRectF CanvasView::insertRect(const QSizeF &size) const
{
    // at most 80% of what is visible
    const QSizeF room = QSizeF(width(), height()) * (0.8 / m_scale);
    QSizeF fitted = size;
    if (fitted.width() > room.width() || fitted.height() > room.height()) {
        fitted.scale(room, Qt::KeepAspectRatio);
    }
    const QPointF centre = toContent(QPointF(width() / 2.0, height() / 2.0));
    return QRectF(centre - QPointF(fitted.width(), fitted.height()) / 2.0, fitted);
}

void CanvasView::pasteImage()
{
    finishInteraction();
    const QImage image = QGuiApplication::clipboard()->image();
    if (!image.isNull()) {
        m_document->addImage(image, insertRect(QSizeF(image.size()) * (72.0 / 96.0)));
    }
}

#include "moc_canvasview.cpp"
