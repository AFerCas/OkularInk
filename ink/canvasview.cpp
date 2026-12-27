/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasview.h"
#include "markdown.h"

#include "canvasdocument.h"
#include "shapes.h"

#include <QAbstractTextDocumentLayout>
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
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <vector>

namespace
{
constexpr double HandlePixels = 9.0;
constexpr double HandleReach = 11.0; // a handle is caught this far from its middle
constexpr double FramePixels = 6.0; // the frame keeps this distance from the selection
constexpr double TapPixels = 5.0; // a drag shorter than this is a tap
constexpr double HoldPixels = 3.5; // a resting pen trembles less than this
constexpr int HoldTime = 500; // milliseconds
constexpr double LetterSize = 45.0; // points
constexpr int LiftAsPicture = 200; // elements
constexpr double NewTextWidth = 240.0; // points, at least
constexpr double WideTextWidth = 420.0; // points, at most, as far as the window has room
constexpr int GripInside = 7; // pixels of the grip over the text, the rest is beside it
constexpr int GripOutside = 17;
constexpr double TurnPixels = 26.0; // from the frame to the handle for turning
constexpr double TurnStep = 15.0; // degrees
constexpr double TurnReach = 3.0; // degrees
constexpr int BarCell = 8; // pixels, how finely free room is searched
constexpr int BarDelay = 140; // milliseconds after moving the paper
const QColor Accent(0x1d, 0x76, 0xd2);

void paintGrip(QPainter &painter, QPointF middle)
{
    painter.setPen(QPen(Accent, 1.5));
    painter.setBrush(Qt::white);
    painter.drawRoundedRect(QRectF(middle - QPointF(4, 13), QSizeF(8, 26)), 4, 4);
    painter.setPen(QPen(Accent, 1.2));
    painter.drawLine(middle - QPointF(0, 6), middle + QPointF(0, 6));
}

/** The right edge of the text being typed. A widget of its own, so that the keyboard stays with the text. */
class TextGrip : public QWidget
{
public:
    explicit TextGrip(QWidget *parent)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("textGrip"));
        setCursor(Qt::SizeHorCursor);
        setAttribute(Qt::WA_AcceptTouchEvents);
        setAttribute(Qt::WA_NoMousePropagation);
        hide();
    }
    std::function<void()> caught;
    std::function<void(double)> dragged; ///< pixels since it was caught

protected:
    bool event(QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::TabletPress:
        case QEvent::TabletMove:
        case QEvent::TabletRelease: {
            const QTabletEvent *pen = static_cast<QTabletEvent *>(event);
            drag(event->type() == QEvent::TabletPress, pen->buttons() != Qt::NoButton, pen->globalPosition().x());
            event->accept();
            return true;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseMove:
        case QEvent::MouseButtonRelease: {
            const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
            drag(event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick, mouse->buttons() != Qt::NoButton, mouse->globalPosition().x());
            event->accept();
            return true;
        }
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel: {
            const QTouchEvent *touch = static_cast<QTouchEvent *>(event);
            if (!touch->points().isEmpty()) {
                drag(event->type() == QEvent::TouchBegin, event->type() == QEvent::TouchBegin || event->type() == QEvent::TouchUpdate, touch->points().constFirst().globalPosition().x());
            }
            event->accept();
            return true;
        }
        default:
            return QWidget::event(event);
        }
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRect seen = rect() & QRect(-pos(), parentWidget()->size()); // of a long text
        paintGrip(painter, QPointF(GripInside, seen.center().y() + 0.5));
    }

private:
    void drag(bool begins, bool down, double x)
    {
        if (begins) {
            m_start = x;
            m_down = true;
            caught();
        } else if (m_down) {
            m_down = down;
            dragged(x - m_start);
        }
    }

    double m_start = 0;
    bool m_down = false;
};
constexpr double ActualSize = 96.0 / 72.0;
constexpr double MinScale = 0.1 * ActualSize; // 10 %, further out writing is only dust
constexpr double MaxScale = 20.0;
constexpr double WheelZoom = 1.00065; // per 1/8 degree: 8 % for one notch of a mouse wheel
constexpr double PinchZoom = 0.6; // below 1 the paper zooms less than the fingers spread

QString elementsMimeType()
{
    return QStringLiteral("application/x-okularink-elements+json");
}

/** Lines that begin like a list become one. */
QString withBullets(const QString &text)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    const bool code = Markdown::hasCodeBlock(text);
    for (qsizetype i = 0; i < lines.size(); ++i) {
        QString &line = lines[i];
        if (code && Markdown::isInCodeBlock(text, int(i))) {
            continue;
        }
        if (line.startsWith(QLatin1String("- ")) || line.startsWith(QLatin1String("* "))) {
            line.replace(0, 2, CanvasDocument::bullet());
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool has(const QList<int> &sorted, int index)
{
    return std::binary_search(sorted.begin(), sorted.end(), index);
}
}

CanvasView::CanvasView(CanvasDocument *document, QWidget *parent)
    : QWidget(parent)
    , m_document(document)
    , m_brush(Ink::defaultBrush(Ink::Tool::Ballpoint))
{
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true); // for the cursor over handles
    setAcceptDrops(true);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(m_document, &CanvasDocument::changed, this, &CanvasView::documentChanged);
    connect(m_document, &CanvasDocument::strokeAppended, this, &CanvasView::strokeAppended);
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(HoldTime);
    connect(&m_holdTimer, &QTimer::timeout, this, &CanvasView::holdStill);
    m_zoomTimer.setSingleShot(true);
    m_zoomTimer.setInterval(120);
    connect(&m_zoomTimer, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    m_barTimer.setSingleShot(true);
    connect(&m_barTimer, &QTimer::timeout, this, &CanvasView::placeBar);
    m_glideTimer.setInterval(16);
    connect(&m_glideTimer, &QTimer::timeout, this, &CanvasView::glide);
    TextGrip *grip = new TextGrip(this);
    grip->caught = [this]() { m_gripWidth = m_editRect.width(); };
    grip->dragged = [this](double pixels) { dragTextWidth(pixels); };
    m_textGrip = grip;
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

void CanvasView::setEraser(double radiusPixels, bool wholeStrokes)
{
    finishInteraction();
    m_eraserPixels = radiusPixels;
    m_wholeStrokes = wholeStrokes;
    updateCursor();
}

void CanvasView::setTextStyle(double fontSize, const QColor &color, bool bold)
{
    m_textBold = bold;
    m_fontSize = fontSize;
    m_textColor = color;
    if (m_editor) {
        m_editSize = fontSize;
        m_editColor = color;
        m_editBold = bold;
        styleEditor();
        updateOpenText();
        placeOverlays();
    }
}

void CanvasView::setSelectionBar(QWidget *bar)
{
    m_bar = bar;
    bar->setParent(this);
    bar->setCursor(Qt::ArrowCursor);
    bar->setAttribute(Qt::WA_NoMousePropagation); // otherwise the pen would draw through its buttons
    bar->hide();
}

void CanvasView::setNotice(const QString &notice)
{
    if (m_notice != notice) {
        m_notice = notice;
        update();
    }
}

void CanvasView::updateCursor(bool eraserEnd)
{
    if (m_action == Action::Pan) {
        setCursor(Qt::ClosedHandCursor);
    } else if (m_space) {
        setCursor(Qt::OpenHandCursor);
    } else if (eraserEnd || m_mode == Mode::Eraser) {
        setCursor(Ink::eraserCursor(m_eraserPixels, devicePixelRatioF()));
    } else if (m_mode == Mode::Pen) {
        setCursor(Ink::nibCursor(m_document->onPaper(m_brush), m_scale, devicePixelRatioF()));
    } else if (m_mode == Mode::Lasso) {
        setCursor(Qt::CrossCursor);
    } else if (m_mode == Mode::Text) {
        setCursor(Qt::IBeamCursor);
    } else if (m_mode == Mode::Space) {
        setCursor(Qt::SplitVCursor);
    } else {
        setCursor(Qt::ArrowCursor);
    }
}

void CanvasView::zoomAt(QPointF pos, double factor)
{
    const double scale = std::clamp(m_scale * factor, MinScale, MaxScale);
    setScale(scale, pos - (pos - m_pan) * (scale / m_scale));
}

void CanvasView::setScale(double scale, QPointF pan)
{
    m_glideTimer.stop();
    m_scale = scale;
    m_pan = pan;
    m_panRest = QPointF();
    if (m_renderTime > 15) {
        m_zoomTimer.start();
    }
    updateCursor();
    invalidate();
    Q_EMIT zoomChanged(int(std::lround(m_scale / ActualSize * 100)));
}

void CanvasView::setZoom(double zoom)
{
    finishInteraction();
    zoomAt(QPointF(width() / 2.0, height() / 2.0), zoom * ActualSize / m_scale);
}

void CanvasView::zoomToFit()
{
    finishInteraction();
    const QRectF content = m_document->contentRect();
    if (content.isEmpty()) {
        resetView();
        return;
    }
    const double margin = 30;
    const double scale = std::min({ActualSize, std::max(1.0, width() - 2 * margin) / content.width(), std::max(1.0, height() - 2 * margin) / content.height()});
    const double fitted = std::max(scale, MinScale);
    setScale(fitted, QPointF(width(), height()) / 2.0 - content.center() * fitted);
}

/** Moves what is already painted and only paints what comes into view. */
void CanvasView::panBy(QPointF delta)
{
    const qreal dpr = devicePixelRatioF();
    const QPointF wanted = (delta + m_panRest) * dpr;
    const QPoint pixels(int(std::lround(wanted.x())), int(std::lround(wanted.y())));
    const QPointF moved = QPointF(pixels) / dpr;
    m_panRest = delta + m_panRest - moved;
    m_pan += moved;
    const QSize size = m_cache.size();
    if (!m_cacheValid || isLifted() || std::abs(pixels.x()) >= size.width() || std::abs(pixels.y()) >= size.height()) {
        invalidate();
        return;
    }
    m_cache.scroll(pixels.x(), pixels.y(), m_cache.rect());
    m_cachePan = m_pan;
    const int stripX = int(std::ceil(std::abs(moved.x()))) + 1;
    const int stripY = int(std::ceil(std::abs(moved.y()))) + 1;
    if (pixels.x() != 0) {
        repairPixels(QRect(moved.x() > 0 ? 0 : width() - stripX, 0, stripX, height()));
    }
    if (pixels.y() != 0) {
        repairPixels(QRect(0, moved.y() > 0 ? 0 : height() - stripY, width(), stripY));
    }
    placeOverlays();
    update();
}

void CanvasView::glide()
{
    panBy(m_speed * m_glideTimer.interval());
    m_speed *= 0.93;
    if (std::hypot(m_speed.x(), m_speed.y()) < 0.03) {
        m_glideTimer.stop();
    }
}

void CanvasView::zoomBy(double factor)
{
    zoomAt(QPointF(width() / 2.0, height() / 2.0), factor);
}

void CanvasView::resetView()
{
    const QRectF content = m_document->contentRect();
    setScale(ActualSize, content.isEmpty() ? QPointF(40, 40) : QPointF(40, 40) - content.topLeft() * ActualSize);
}

void CanvasView::invalidate()
{
    m_cacheValid = false;
    placeOverlays();
    update();
}

void CanvasView::documentChanged()
{
    // indices may be stale now, except for a new text
    if (m_editor && m_edited < 0 && m_document->hasOpenText()) {
        styleEditor();
    } else if (m_editor) {
        m_document->setOpenText({}, -1);
        m_editor->deleteLater();
        m_editor->hide();
        m_editor = nullptr;
        m_textGrip->hide();
    }
    m_holdTimer.stop();
    m_shape.clear();
    if (m_action != Action::Pan) {
        m_action = Action::None;
        m_lifted = QPixmap();
        m_spacing = false;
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
    const bool had = hasSelection();
    m_selectedStrokes.clear();
    m_selectedItems.clear();
    m_dragDelta = QPointF();
    invalidate();
    if (had) {
        Q_EMIT selectionChanged();
    }
}

void CanvasView::select(const QList<int> &strokes, const QList<int> &items)
{
    m_selectedStrokes = strokes;
    m_selectedItems = items;
    std::sort(m_selectedStrokes.begin(), m_selectedStrokes.end());
    std::sort(m_selectedItems.begin(), m_selectedItems.end());
    m_dragDelta = QPointF();
    if (hasSelection() && m_mode != Mode::Lasso) {
        m_mode = Mode::Lasso;
        updateCursor();
        Q_EMIT modeChanged(m_mode);
    }
    placeOverlays();
    update();
    Q_EMIT selectionChanged();
}

void CanvasView::selectOnly(QPointF at)
{
    int stroke = -1;
    int item = -1;
    if (m_document->elementAt(at, 8.0 / m_scale, &stroke, &item)) {
        select(stroke >= 0 ? QList<int> {stroke} : QList<int>(), item >= 0 ? QList<int> {item} : QList<int>());
    } else {
        clearSelection();
    }
}

void CanvasView::selectAll()
{
    finishInteraction();
    QList<int> strokes(m_document->strokes().size());
    std::iota(strokes.begin(), strokes.end(), 0);
    QList<int> items(m_document->items().size());
    std::iota(items.begin(), items.end(), 0);
    select(strokes, items);
}

void CanvasView::copySelection()
{
    finishInteraction();
    if (!hasSelection()) {
        return;
    }
    QMimeData *mime = new QMimeData;
    mime->setData(elementsMimeType(), m_document->copyElements(m_selectedStrokes, m_selectedItems));
    QStringList texts;
    for (const int index : std::as_const(m_selectedItems)) {
        if (m_document->items().at(index).type == CanvasItem::Type::Text) {
            texts.append(m_document->items().at(index).text);
        }
    }
    if (!texts.isEmpty()) {
        mime->setText(texts.join(QLatin1Char('\n')));
    }
    if (texts.size() < m_selectedStrokes.size() + m_selectedItems.size()) {
        // a picture for other programs
        const QRectF rect = selectionRect().adjusted(-4, -4, 4, 4);
        const double scale = std::min(3.0, 4000.0 / std::max(rect.width(), rect.height()));
        QImage image((rect.size() * scale).toSize().expandedTo(QSize(1, 1)), QImage::Format_RGB32);
        image.fill(m_document->paperColor());
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.scale(scale, scale);
        painter.translate(-rect.topLeft());
        paintElements(painter, m_selectedStrokes, m_selectedItems, scale);
        painter.end();
        mime->setImageData(image);
    }
    QGuiApplication::clipboard()->setMimeData(mime);
}

void CanvasView::cutSelection()
{
    copySelection();
    deleteSelection();
}

void CanvasView::deleteSelection()
{
    finishInteraction();
    if (hasSelection()) {
        const QList<int> strokes = m_selectedStrokes;
        const QList<int> items = m_selectedItems;
        m_document->removeElements(strokes, items);
    }
}

void CanvasView::duplicateSelection()
{
    finishInteraction();
    if (hasSelection()) {
        const QByteArray data = m_document->copyElements(m_selectedStrokes, m_selectedItems);
        const QPointF centre = selectionRect().center() + QPointF(18, 18) / std::max(m_scale, 0.5);
        QList<int> strokes;
        QList<int> items;
        if (m_document->pasteElements(data, centre, &strokes, &items)) {
            select(strokes, items);
        }
    }
}

void CanvasView::recolorSelection(const QColor &color)
{
    finishInteraction();
    const QList<int> strokes = m_selectedStrokes;
    const QList<int> items = m_selectedItems;
    m_document->recolorElements(strokes, items, color);
    select(strokes, items); // stays selected
}

void CanvasView::thickenSelection(double factor)
{
    finishInteraction();
    const QList<int> strokes = m_selectedStrokes;
    const QList<int> items = m_selectedItems;
    m_document->thickenElements(strokes, items, factor);
    select(strokes, items);
}

bool CanvasView::selectionHasText() const
{
    return std::any_of(m_selectedItems.begin(), m_selectedItems.end(), [this](int index) { return m_document->items().at(index).type == CanvasItem::Type::Text; });
}

bool CanvasView::isSelectionBold() const
{
    return selectionHasText() && std::all_of(m_selectedItems.begin(), m_selectedItems.end(), [this](int index) {
        const CanvasItem &item = m_document->items().at(index);
        return item.type != CanvasItem::Type::Text || item.bold;
    });
}

void CanvasView::boldSelection(bool bold)
{
    finishInteraction();
    const QList<int> strokes = m_selectedStrokes;
    const QList<int> items = m_selectedItems;
    m_document->setBold(items, bold);
    select(strokes, items);
}

bool CanvasView::isMarkdown() const
{
    if (selectionHasText()) {
        return std::all_of(m_selectedItems.begin(), m_selectedItems.end(), [this](int index) {
            const CanvasItem &item = m_document->items().at(index);
            return item.type != CanvasItem::Type::Text || item.markdown;
        });
    }
    return m_editor ? m_editMarkdown : m_textMarkdown;
}

void CanvasView::setNewMarkdown(bool markdown)
{
    m_textMarkdown = markdown;
}

void CanvasView::setMarkdown(bool markdown)
{
    if (selectionHasText()) {
        const QList<int> strokes = m_selectedStrokes;
        const QList<int> items = m_selectedItems;
        m_document->setMarkdown(items, markdown);
        select(strokes, items);
    } else if (m_editor) {
        m_editMarkdown = markdown;
        updateOpenText();
    } else {
        m_textMarkdown = markdown;
    }
    Q_EMIT markdownChanged();
}

void CanvasView::toggleCodeBlock()
{
    if (!m_editor) {
        const QList<int> strokes = m_selectedStrokes;
        const QList<int> items = m_selectedItems;
        m_document->toggleCodeBlock(items);
        select(strokes, items);
        return;
    }
    // whole lines; without a selection all of them
    QTextCursor cursor = m_editor->textCursor();
    const bool all = !cursor.hasSelection();
    QTextCursor last = cursor;
    cursor.setPosition(all ? 0 : cursor.selectionStart());
    last.setPosition(all ? m_editor->document()->characterCount() - 1 : last.selectionEnd());
    if (!all && last.atBlockStart() && last.position() > cursor.position()) {
        last.movePosition(QTextCursor::PreviousCharacter); // the line break was selected, not the next line
    }
    cursor.movePosition(QTextCursor::StartOfBlock);
    last.movePosition(QTextCursor::EndOfBlock);
    const int start = cursor.position();
    cursor.setPosition(last.position(), QTextCursor::KeepAnchor);
    const QString before = cursor.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    const QString after = Markdown::toggledCodeBlock(before);
    cursor.insertText(after); // one step for undo
    // where typing goes on: at the end of the code, before the closing line
    const bool added = after.size() > before.size();
    cursor.setPosition(start + int(added ? after.lastIndexOf(QLatin1Char('\n')) : after.size()));
    m_editor->setTextCursor(cursor);
    m_editor->setFocus();
}

void CanvasView::rotateSelection(double degrees)
{
    finishInteraction();
    const QList<int> strokes = m_selectedStrokes;
    const QList<int> items = m_selectedItems;
    m_document->rotateElements(strokes, items, selectionRect().center(), degrees);
    select(strokes, items);
}

bool CanvasView::canPaste()
{
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    return mime && (mime->hasFormat(elementsMimeType()) || mime->hasImage() || mime->hasText());
}

void CanvasView::paste(const QPointF *at)
{
    finishInteraction();
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime) {
        return;
    }
    QPointF centre = toContent(at ? *at : QPointF(width() / 2.0, height() / 2.0));
    if (mime->hasFormat(elementsMimeType())) {
        QList<int> strokes;
        QList<int> items;
        if (m_document->pasteElements(mime->data(elementsMimeType()), centre, &strokes, &items)) {
            select(strokes, items);
        }
        return;
    }
    const QImage image = mime->hasImage() ? QGuiApplication::clipboard()->image() : QImage();
    if (!image.isNull()) {
        QRectF rect = insertRect(QSizeF(image.size()) * (72.0 / 96.0));
        rect.moveCenter(centre);
        m_document->addImage(image, rect);
    } else if (mime->hasText() && !mime->text().trimmed().isEmpty()) {
        const QString text = withBullets(mime->text().trimmed().remove(QLatin1Char('\r')));
        const double textWidth = std::clamp(0.8 * width() / m_scale, NewTextWidth, WideTextWidth);
        const double height = CanvasDocument::textHeight(text, m_fontSize, textWidth, m_textBold, m_textMarkdown);
        m_document->addText(text, m_fontSize, m_textColor, QRectF(centre - QPointF(textWidth, height) / 2, QSizeF(textWidth, height)), m_textBold, m_textMarkdown);
    } else {
        return;
    }
    select({}, {int(m_document->items().size()) - 1});
}

QRectF CanvasView::selectionRect() const
{
    return m_document->boundsOf(m_selectedStrokes, m_selectedItems);
}

/** Around the selection as it is being dragged. */
QRectF CanvasView::framedSelection() const
{
    QRectF rect = selectionRect();
    if (m_action == Action::Scale) {
        const QPointF origin = m_dragStart;
        rect = QRectF(origin + (rect.topLeft() - origin) * m_factor, rect.size() * m_factor);
    } else if (m_action == Action::Width) {
        const CanvasItem &item = m_document->items().at(m_selectedItems.constFirst());
        rect.setSize(QSizeF(m_textWidth, CanvasDocument::textHeight(item.text, item.fontSize, m_textWidth, item.bold, item.markdown)));
    }
    const double gap = FramePixels / m_scale;
    return rect.translated(m_dragDelta).adjusted(-gap, -gap, gap, gap);
}

QPointF CanvasView::handlePos(int handle) const
{
    const QRectF frame = framedSelection();
    switch (handle) {
    case 0:
        return frame.topLeft();
    case 1:
        return frame.topRight();
    case 2:
        return frame.bottomRight();
    case 3:
        return frame.bottomLeft();
    case 4:
        return QPointF(frame.right(), frame.center().y());
    default: {
        // above the frame, or below if there it would be out of sight
        const double gap = TurnPixels / m_scale;
        const double top = frame.top() - gap;
        const double bottom = frame.bottom() + gap;
        const bool hidden = top * m_scale + m_pan.y() < HandlePixels && bottom * m_scale + m_pan.y() < height() - HandlePixels;
        return QPointF(frame.center().x(), hidden ? bottom : top);
    }
    }
}

QList<int> CanvasView::handles() const
{
    if (!hasSelection() || m_spacing) {
        return {};
    }
    QList<int> list {0, 1, 2, 3};
    const QList<CanvasItem> &items = m_document->items();
    if (m_selectedStrokes.isEmpty() && m_selectedItems.size() == 1) {
        const CanvasItem &item = items.at(m_selectedItems.constFirst());
        if (item.type == CanvasItem::Type::Text && item.angle == 0) {
            list.append(4);
        }
    }
    if (std::all_of(m_selectedItems.begin(), m_selectedItems.end(), [&items](int index) { return items.at(index).type != CanvasItem::Type::Unknown; })) {
        list.append(5);
    }
    return list;
}

int CanvasView::handleAt(QPointF at) const
{
    if (m_mode != Mode::Lasso || !hasSelection()) {
        return -1;
    }
    int nearest = -1;
    double reach = HandleReach / m_scale;
    const QList<int> shown = handles();
    for (const int handle : shown) {
        const double distance = QLineF(handlePos(handle), at).length();
        if (distance < reach) {
            nearest = handle;
            reach = distance;
        }
    }
    // the width of a text is caught anywhere at its right edge
    if (nearest < 0 && shown.contains(4)) {
        const QRectF frame = framedSelection();
        if (std::abs(at.x() - frame.right()) < reach && at.y() > frame.top() && at.y() < frame.bottom()) {
            nearest = 4;
        }
    }
    return nearest;
}

void CanvasView::hover(QPointF pos)
{
    if (m_action != Action::None || m_space || m_mode != Mode::Lasso || !hasSelection()) {
        return;
    }
    const QPointF at = toContent(pos);
    switch (handleAt(at)) {
    case 0:
    case 2:
        setCursor(Qt::SizeFDiagCursor);
        break;
    case 1:
    case 3:
        setCursor(Qt::SizeBDiagCursor);
        break;
    case 4:
        setCursor(Qt::SizeHorCursor);
        break;
    case 5:
        setCursor(Qt::PointingHandCursor);
        break;
    default:
        setCursor(framedSelection().contains(at) ? Qt::SizeAllCursor : Qt::CrossCursor);
        break;
    }
}

void CanvasView::requestMenu(QPointF pos)
{
    finishInteraction();
    const QPointF at = toContent(pos);
    if (m_mode == Mode::Lasso && !(hasSelection() && framedSelection().contains(at))) {
        selectOnly(at);
    }
    // not from within the pen's event
    QTimer::singleShot(0, this, [this, pos]() { Q_EMIT contextMenuRequested(mapToGlobal(pos.toPoint()), pos); });
}

/** Takes what will be dragged out of the cache. */
void CanvasView::lift()
{
    m_lifted = QPixmap();
    if (m_selectedStrokes.size() + m_selectedItems.size() > LiftAsPicture) {
        const qreal dpr = devicePixelRatioF();
        m_lifted = QPixmap(size() * dpr);
        m_lifted.setDevicePixelRatio(dpr);
        m_lifted.fill(Qt::transparent);
        QPainter painter(&m_lifted);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.translate(m_pan);
        painter.scale(m_scale, m_scale);
        paintElements(painter, m_selectedStrokes, m_selectedItems, m_scale * dpr);
    }
    invalidate();
}

void CanvasView::press(QPointF pos, double pressure, bool eraser, bool pan)
{
    const bool wasTyping = m_editor;
    finishInteraction();
    m_glideTimer.stop();
    // the second half of a double click on the note's symbol in a document must not draw
    if (m_shownTime.isValid() && m_shownTime.elapsed() < QGuiApplication::styleHints()->mouseDoubleClickInterval()
        && (mapToGlobal(pos) - m_shownPos).manhattanLength() < 2 * QGuiApplication::styleHints()->startDragDistance()) {
        return;
    }
    m_last = pos;
    const QPointF at = toContent(pos);
    m_dragStart = at;
    m_dragDelta = QPointF();
    m_pressPos = pos;
    m_tap = true;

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
        m_shape.clear();
        m_holdPos = pos;
        m_holdCount = 1;
        m_liveBox = QRectF(at, QSizeF(0, 0));
        m_holdTimer.start(holdTime());
    } else if (m_mode == Mode::Lasso) {
        m_handle = handleAt(at);
        if (m_handle >= 0 && m_handle < 4) {
            const QRectF rect = selectionRect();
            const QPointF corners[] = {rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
            m_dragStart = corners[(m_handle + 2) % 4]; // the opposite corner stays
            m_factor = 1;
            m_action = Action::Scale;
            lift();
        } else if (m_handle == 4) {
            m_textWidth = selectionRect().width();
            m_action = Action::Width;
            lift();
        } else if (m_handle == 5) {
            m_dragStart = selectionRect().center();
            m_angle = 0;
            m_startAngle = m_selectedStrokes.isEmpty() && m_selectedItems.size() == 1 ? m_document->items().at(m_selectedItems.constFirst()).angle : 0;
            m_action = Action::Rotate;
            lift();
        } else if (hasSelection() && framedSelection().contains(at)) {
            m_action = Action::Move;
            lift();
        } else {
            clearSelection();
            m_action = Action::Lasso;
            m_lasso.clear();
            m_lasso.append(at);
        }
    } else if (m_mode == Mode::Space) {
        clearSelection();
        m_document->elementsBelow(at.y(), &m_selectedStrokes, &m_selectedItems);
        m_spacing = true;
        m_action = Action::Move;
        lift();
    } else if (!wasTyping) { // a tap beside a text only ends it
        m_action = Action::Type;
    }
    placeOverlays();
    update();
}

void CanvasView::move(QPointF pos, double pressure)
{
    const QPointF at = toContent(pos);
    m_tap = m_tap && QLineF(m_pressPos, pos).length() < TapPixels;
    switch (m_action) {
    case Action::None:
    case Action::Type:
        return;
    case Action::Draw:
        if (!m_shape.isEmpty()) {
            return; // already a clean shape
        }
        m_live.append(Ink::Sample {at, pressure});
        m_liveBox.setCoords(std::min(m_liveBox.left(), at.x()), std::min(m_liveBox.top(), at.y()), std::max(m_liveBox.right(), at.x()), std::max(m_liveBox.bottom(), at.y()));
        if (QLineF(pos, m_holdPos).length() > HoldPixels) {
            m_holdPos = pos;
            m_holdCount = m_live.size();
            m_holdTimer.start(holdTime());
        }
        break;
    case Action::Erase:
        eraseAlong(toContent(m_last), at);
        break;
    case Action::Pan:
        panBy(pos - m_last);
        break;
    case Action::Lasso:
        m_lasso.append(at);
        break;
    case Action::Move:
        m_dragDelta = m_spacing ? QPointF(0, at.y() - m_dragStart.y()) : at - m_dragStart;
        break;
    case Action::Scale: {
        const QRectF rect = selectionRect();
        const QPointF corners[] = {rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
        const QPointF corner = corners[m_handle] - m_dragStart;
        // from where the handle was caught: its distance to the corner does not count
        const QPointF reached = corner + at - toContent(m_pressPos);
        // along the diagonal
        const double factor = QPointF::dotProduct(reached, corner) / std::max(1e-6, QPointF::dotProduct(corner, corner));
        const double side = std::max(rect.width(), rect.height());
        m_factor = std::clamp(factor, std::min(1.0, 4.0 / side), std::max(1.0, 20000.0 / side));
        break;
    }
    case Action::Rotate: {
        // QLineF counts against the clock
        const double turned = QLineF(m_dragStart, toContent(m_pressPos)).angle() - QLineF(m_dragStart, at).angle();
        const double angle = m_startAngle + turned;
        const double step = std::round(angle / TurnStep) * TurnStep;
        m_angle = std::remainder((std::abs(angle - step) < TurnReach ? step : angle) - m_startAngle, 360.0);
        break;
    }
    case Action::Width: {
        const CanvasItem &item = m_document->items().at(m_selectedItems.constFirst());
        m_textWidth = std::max(2 * item.fontSize, item.rect.width() + at.x() - m_dragStart.x());
        break;
    }
    }
    m_last = pos;
    update();
}

/** An O or an l must not become a shape because someone thinks for a moment, and with the highlighter people rest at the end of a line. */
int CanvasView::holdTime() const
{
    const bool letter = std::max(m_liveBox.width(), m_liveBox.height()) < LetterSize;
    return letter || m_brush.tool == Ink::Tool::Highlighter ? 2 * HoldTime : HoldTime;
}

/** The pen rests at the end of a stroke: is it a shape? */
void CanvasView::holdStill()
{
    if (m_action == Action::Draw && m_shape.isEmpty() && m_holdCount > 2) {
        const Ink::ShapeResult result = Ink::recognizeShape(m_live.first(m_holdCount));
        if (m_brush.tool == Ink::Tool::Highlighter && result.shape != Ink::Shape::Line) {
            return; // marking around a word is not drawing a shape
        }
        m_shape = result.strokes;
        update();
    }
}

void CanvasView::release()
{
    // reset first: the document signals come back into this view
    const Action action = m_action;
    m_action = Action::None;
    m_lifted = QPixmap();
    m_holdTimer.stop();
    const bool tap = m_tap;
    const QList<int> strokes = m_selectedStrokes;
    const QList<int> items = m_selectedItems;
    switch (action) {
    case Action::None:
    case Action::Pan:
        break;
    case Action::Draw: {
        const QList<Ink::Sample> samples = m_live;
        const QList<QList<Ink::Sample>> shape = m_shape;
        m_live.clear();
        m_shape.clear();
        m_document->addStroke(m_brush, samples);
        m_document->shapeLastStroke(shape); // a step of its own: undo gives the hand-drawn stroke
        break;
    }
    case Action::Erase: {
        const QList<CanvasStroke> rubbed = m_rubbed;
        m_rubbed.clear();
        if (m_rubbedAny) {
            m_document->replaceStrokes(rubbed);
        }
        break;
    }
    case Action::Lasso: {
        const QPolygonF lasso = m_lasso;
        m_lasso.clear();
        if (tap) {
            selectOnly(toContent(m_pressPos));
            break;
        }
        const QRectF box = lasso.boundingRect();
        QList<int> caughtStrokes;
        QList<int> caughtItems;
        for (int i = 0; i < m_document->strokes().size(); ++i) {
            const CanvasStroke &stroke = m_document->strokes().at(i);
            if (!stroke.bounds.intersects(box)) {
                continue;
            }
            const auto inside = std::count_if(stroke.samples.begin(), stroke.samples.end(), [&lasso](const Ink::Sample &sample) { return lasso.containsPoint(sample.pos, Qt::OddEvenFill); });
            if (inside * 2 >= stroke.samples.size()) {
                caughtStrokes.append(i);
            }
        }
        for (int i = 0; i < m_document->items().size(); ++i) {
            if (lasso.containsPoint(m_document->items().at(i).rect.center(), Qt::OddEvenFill)) {
                caughtItems.append(i);
            }
        }
        select(caughtStrokes, caughtItems);
        break;
    }
    case Action::Move: {
        const QPointF delta = m_dragDelta;
        const bool spacing = m_spacing;
        m_spacing = false;
        m_dragDelta = QPointF();
        if (spacing) {
            m_selectedStrokes.clear();
            m_selectedItems.clear();
            if (!tap) {
                m_document->moveElements(strokes, items, delta);
            }
        } else if (tap) {
            const QPointF at = toContent(m_pressPos);
            const bool onText = strokes.isEmpty() && items.size() == 1 && m_document->items().at(items.constFirst()).type == CanvasItem::Type::Text && m_document->items().at(items.constFirst()).contains(at);
            if (onText) { // a second tap on a text is for changing it
                clearSelection();
                m_mode = Mode::Text;
                Q_EMIT modeChanged(m_mode);
                openEditor(at);
            } else {
                selectOnly(at);
            }
        } else {
            m_document->moveElements(strokes, items, delta);
            select(strokes, items); // stays selected
        }
        break;
    }
    case Action::Scale:
        m_document->scaleElements(strokes, items, m_dragStart, m_factor);
        select(strokes, items);
        break;
    case Action::Width:
        m_document->setTextWidth(items.constFirst(), m_textWidth);
        select(strokes, items);
        break;
    case Action::Rotate:
        m_document->rotateElements(strokes, items, m_dragStart, m_angle);
        select(strokes, items);
        break;
    case Action::Type:
        openEditor(toContent(m_pressPos));
        break;
    }
    m_button = Qt::NoButton;
    updateCursor();
    if (action == Action::Draw || action == Action::Pan) {
        update(); // already painted into the cache
        placeOverlays();
    } else {
        invalidate();
    }
}

void CanvasView::openEditor(QPointF at)
{
    m_edited = -1;
    m_editSize = m_fontSize;
    m_editColor = m_textColor;
    m_editBold = m_textBold;
    m_editMarkdown = m_textMarkdown;
    m_editRect = QRectF(at - QPointF(0, m_fontSize * 0.7), QSizeF(newTextWidth(at.x()), m_fontSize));
    QString text;
    const QList<CanvasItem> &items = m_document->items();
    for (int i = int(items.size()) - 1; i >= 0; --i) {
        const CanvasItem &item = items.at(i);
        if (item.type == CanvasItem::Type::Text && item.contains(at, 3)) {
            m_edited = i;
            m_editSize = item.fontSize;
            m_editColor = item.color;
            m_editBold = item.bold;
            m_editMarkdown = item.markdown;
            m_editRect = item.rect;
            text = item.text;
            m_fontSize = m_editSize;
            m_textColor = m_editColor;
            m_textBold = m_editBold;
            break;
        }
    }
    m_editor = new QTextEdit(this);
    m_textGrip->setFocusProxy(m_editor); // else a press on it gives the focus to the view, which ends the text
    m_editor->setAcceptRichText(false);
    m_editor->setFrameShape(QFrame::NoFrame);
    m_editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_editor->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_editor->setAttribute(Qt::WA_NoMousePropagation);
    m_editor->document()->setDocumentMargin(0);
    m_editor->document()->setUseDesignMetrics(true); // like the large font of layoutText()
    m_editor->setLineWrapMode(QTextEdit::FixedPixelWidth);
    m_editor->setPlainText(text);
    m_editor->moveCursor(QTextCursor::End);
    m_editor->installEventFilter(this);
    connect(m_editor->document(), &QTextDocument::contentsChange, this, &CanvasView::typed);
    connect(m_editor->document(), &QTextDocument::contentsChanged, this, &CanvasView::styleBlocks, Qt::QueuedConnection);
    connect(m_editor->document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this, &CanvasView::placeOverlays);
    styleEditor();
    m_editor->show();
    placeOverlays();
    styleBlocks();
    m_editor->document()->clearUndoRedoStacks(); // undoing starts with what is typed now
    m_editor->setFocus();
    connect(m_editor->document(), &QTextDocument::contentsChanged, this, &CanvasView::updateOpenText);
    if (m_edited >= 0) {
        Q_EMIT textStyleChanged(m_editSize, m_editColor, m_editBold);
    }
    Q_EMIT markdownChanged();
    invalidate(); // the item itself is hidden meanwhile
}

void CanvasView::styleEditor()
{
    m_editor->setStyleSheet(QStringLiteral("QTextEdit { border: 1px dashed %1; background: %2; color: %3; }").arg(Accent.name(), m_document->paperColor().name(), m_document->onPaper(m_editColor).name()));
}

/** What does not fit into the line of a bullet continues below its first letter, as in the finished text. */
void CanvasView::styleBlocks()
{
    if (!m_editor) {
        return;
    }
    const double indent = QFontMetricsF(m_editor->document()->defaultFont()).horizontalAdvance(CanvasDocument::bullet());
    for (QTextBlock block = m_editor->document()->begin(); block.isValid(); block = block.next()) {
        const double wanted = block.text().startsWith(CanvasDocument::bullet()) ? indent : 0;
        QTextBlockFormat format = block.blockFormat();
        if (std::abs(format.leftMargin() - wanted) > 0.01) {
            format.setLeftMargin(wanted);
            format.setTextIndent(-wanted);
            QTextCursor cursor(block);
            cursor.joinPreviousEditBlock(); // undone together with what was typed
            cursor.setBlockFormat(format);
            cursor.endEditBlock();
        }
    }
}

/** A space after a hyphen or star at the beginning of a line, by keyboard or handwriting input: a list. */
void CanvasView::typed(int position, int removed, int added)
{
    if (!m_editor || removed != 0 || added != 1) {
        return;
    }
    const QTextBlock block = m_editor->document()->findBlock(position);
    if (position - block.position() != 1 || !(block.text().startsWith(QLatin1String("- ")) || block.text().startsWith(QLatin1String("* ")))) {
        return;
    }
    if (Markdown::isInCodeBlock(m_editor->toPlainText(), block.blockNumber())) {
        return;
    }
    // not while the document is reporting; as a step of its own, so that undo brings the hyphen back
    QTimer::singleShot(0, m_editor, [editor = m_editor, start = block.position()]() {
        QTextCursor cursor(editor->document());
        cursor.setPosition(start);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        if (cursor.selectedText() == QLatin1String("-") || cursor.selectedText() == QLatin1String("*")) {
            cursor.insertText(CanvasDocument::bullet().left(1));
        }
    });
}

/** Lists: Enter continues one or, on an empty bullet, ends it. */
bool CanvasView::typeKey(QKeyEvent *event)
{
    QTextCursor cursor = m_editor->textCursor();
    if (event->matches(QKeySequence::Paste)) {
        const QString text = QGuiApplication::clipboard()->text();
        const QString listed = withBullets(QString(text).remove(QLatin1Char('\r')));
        if (listed == text || Markdown::isInCodeBlock(m_editor->toPlainText(), cursor.blockNumber())) {
            return false;
        }
        cursor.insertText(listed);
        return true;
    }
    const QString line = cursor.block().text();
    const bool newLine = (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier;
    if (newLine && (line.startsWith(QLatin1Char(' ')) || line.startsWith(QLatin1Char('\t'))) && Markdown::isInCodeBlock(m_editor->toPlainText(), cursor.blockNumber())) {
        // code goes on as far in as the line before
        qsizetype indent = 0;
        while (indent < std::min<qsizetype>(line.size(), cursor.positionInBlock()) && line.at(indent).isSpace()) {
            ++indent;
        }
        cursor.insertText(QLatin1Char('\n') + line.left(indent));
        m_editor->setTextCursor(cursor);
        return true;
    }
    const int column = cursor.positionInBlock();
    const int length = int(CanvasDocument::bullet().size());
    if (cursor.hasSelection() || !line.startsWith(CanvasDocument::bullet()) || column < length) {
        return false;
    }
    const bool enter = (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier));
    if ((enter && line.size() == length) || (event->key() == Qt::Key_Backspace && column == length)) {
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor, length);
        cursor.removeSelectedText();
        return true;
    }
    if (enter) {
        cursor.beginEditBlock();
        cursor.insertBlock();
        cursor.insertText(CanvasDocument::bullet());
        cursor.endEditBlock();
        m_editor->setTextCursor(cursor);
        m_editor->ensureCursorVisible();
        return true;
    }
    return false;
}

QString CanvasView::editedText() const
{
    QString text = m_editor->toPlainText();
    const QString bullet = CanvasDocument::bullet().trimmed();
    // spaces and empty bullets at the end
    while (!text.isEmpty() && (text.back().isSpace() || text == bullet || text.endsWith(QLatin1Char('\n') + bullet))) {
        text.chop(1);
    }
    return text;
}

void CanvasView::updateOpenText()
{
    if (!m_editor) {
        return;
    }
    const QString text = editedText();
    if (m_edited < 0) {
        m_document->setOpenText(text.isEmpty() ? std::nullopt : std::optional(CanvasDocument::makeText(text, m_editSize, m_editColor, m_editRect, m_editBold, m_editMarkdown)), -1);
    } else {
        const CanvasItem &old = m_document->items().at(m_edited);
        const bool same = old.text == text && qFuzzyCompare(old.fontSize, m_editSize) && old.color == m_editColor && old.bold == m_editBold && old.markdown == m_editMarkdown && qFuzzyCompare(old.rect.width(), m_editRect.width());
        m_document->setOpenText(same ? std::nullopt : std::optional(m_document->changedText(m_edited, text, m_editSize, m_editColor, m_editBold, m_editMarkdown, m_editRect.width())), m_edited);
    }
    Q_EMIT textEdited();
}

void CanvasView::commitText()
{
    if (!m_editor) {
        return;
    }
    const QString text = editedText();
    m_document->setOpenText({}, -1);
    m_editor->document()->disconnect(this);
    m_editor->removeEventFilter(this);
    m_editor->hide();
    m_editor->deleteLater();
    m_editor = nullptr;
    m_textGrip->hide();
    if (m_edited < 0) {
        if (!text.isEmpty()) {
            m_document->addText(text, m_editSize, m_editColor, m_editRect, m_editBold, m_editMarkdown);
        }
    } else if (text.isEmpty()) {
        m_document->removeElements({}, {m_edited});
    } else {
        m_document->setText(m_edited, text, m_editSize, m_editColor, m_editBold, m_editMarkdown, m_editRect.width());
    }
    m_edited = -1;
    invalidate();
    Q_EMIT textEdited();
    Q_EMIT markdownChanged();
}

bool CanvasView::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_editor) {
        if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
            if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
                event->accept();
                if (event->type() == QEvent::KeyPress) {
                    commitText();
                    setFocus();
                }
                return true;
            }
            if (event->type() == QEvent::KeyPress && typeKey(static_cast<QKeyEvent *>(event))) {
                return true;
            }
        } else if (event->type() == QEvent::FocusOut) {
            const Qt::FocusReason reason = static_cast<QFocusEvent *>(event)->reason();
            // menus and dialogs, such as the one for the colour, come back
            if (reason != Qt::PopupFocusReason && reason != Qt::ActiveWindowFocusReason && reason != Qt::MenuBarFocusReason) {
                QTimer::singleShot(0, this, [this, editor = QPointer<QTextEdit>(m_editor)]() {
                    if (editor && editor == m_editor && !editor->hasFocus()) {
                        commitText();
                    }
                });
            }
        }
    }
    return QWidget::eventFilter(object, event);
}

void CanvasView::placeOverlays()
{
    if (m_editor) {
        QFont font;
        // in points because those may be fractions: it must wrap exactly as in layoutText()
        font.setPointSizeF(std::max(1.0, m_editSize * m_scale * 72.0 / logicalDpiY()));
        font.setHintingPreference(QFont::PreferNoHinting);
        font.setBold(m_editBold);
        if (std::abs(m_editor->font().pointSizeF() - font.pointSizeF()) > 0.01 || m_editor->font().bold() != m_editBold) {
            m_editor->setFont(font);
            m_editor->document()->setDefaultFont(font);
            styleBlocks();
        }
        // letters of this size are up to some percent wider or narrower than scaled ones: with the
        // width corrected by that, the lines break where they will break on the paper
        const QString sample = QStringLiteral("The quick brown fox jumps over the lazy dog, 0123456789");
        const double wanted = QFontMetricsF(CanvasDocument::layoutFont(m_editBold)).horizontalAdvance(sample) * m_editSize * m_scale / CanvasDocument::layoutFont().pixelSize();
        const int width = std::max(1, qRound(m_editRect.width() * m_scale * QFontMetricsF(m_editor->font()).horizontalAdvance(sample) / wanted));
        if (m_editor->lineWrapColumnOrWidth() != width) {
            m_editor->setLineWrapColumnOrWidth(width);
        }
        const double height = std::max(m_editor->document()->size().height(), QFontMetricsF(font).height());
        const QPointF corner = m_editRect.topLeft() * m_scale + m_pan;
        const QRect geometry(qFloor(corner.x()) - 1, qFloor(corner.y()) - 1, width + 4, qCeil(height) + 3);
        if (m_editor->geometry() != geometry) {
            m_editor->setGeometry(geometry);
        }
        // never out of sight on the right, and never lower than a fingertip
        const int edge = std::min(geometry.right(), this->width() - GripInside);
        const int extra = std::max(0, 36 - geometry.height());
        const QRect grip(edge - GripInside, geometry.top() - extra / 2, GripInside + GripOutside, geometry.height() + extra);
        if (m_textGrip->geometry() != grip) {
            m_textGrip->setGeometry(grip);
        }
        m_textGrip->setVisible(true);
        m_textGrip->raise();
        m_textGrip->update();
    }
    if (m_bar) {
        const bool viewMoved = m_barScale != m_scale || m_barPan != m_pan;
        if (viewMoved) {
            m_bar->hide(); // comes back when the paper rests
        }
        m_barTimer.start(viewMoved ? BarDelay : 0);
    }
}

double CanvasView::newTextWidth(double left) const
{
    const double room = toContent(QPointF(width() - 2 * GripOutside, 0)).x() - left;
    return std::clamp(room, NewTextWidth, WideTextWidth);
}

void CanvasView::dragTextWidth(double pixels)
{
    const double width = std::max(2 * m_editSize, m_gripWidth + pixels / m_scale);
    if (m_editor && !qFuzzyCompare(width, m_editRect.width())) {
        m_editRect.setWidth(width);
        placeOverlays();
        updateOpenText();
    }
}

/** Shows the bar near the selection where it covers nothing that was written. */
void CanvasView::placeBar()
{
    if (!m_bar) {
        return;
    }
    m_barScale = m_scale;
    m_barPan = m_pan;
    if (!hasSelection() || m_action != Action::None || m_spacing) {
        m_bar->hide();
        return;
    }
    const QSize size = m_bar->sizeHint();
    const int columns = width() / BarCell;
    const int rows = height() / BarCell;
    const int across = size.width() / BarCell + 2;
    const int down = size.height() / BarCell + 2;
    if (across > columns || down > rows) {
        m_bar->setGeometry(QRect(QPoint(0, 0), size));
        m_bar->show();
        m_bar->raise();
        return;
    }

    // a small map of what lies where: pictures are grey, everything written is white
    QImage map(columns, rows, QImage::Format_Grayscale8);
    map.fill(0);
    {
        QPainter painter(&map);
        painter.scale(1.0 / BarCell, 1.0 / BarCell);
        painter.translate(m_pan);
        painter.scale(m_scale, m_scale);
        const QRectF visible(toContent(QPointF(0, 0)), QSizeF(this->size()) / m_scale);
        painter.setPen(Qt::NoPen);
        for (const bool text : {false, true}) {
            painter.setBrush(text ? QColor(255, 255, 255) : QColor(60, 60, 60));
            for (const CanvasItem &item : m_document->items()) {
                if ((item.type == CanvasItem::Type::Text) == text && item.bounds().intersects(visible)) {
                    painter.drawRect(item.bounds());
                }
            }
        }
        QPen pen(Qt::white, 2);
        pen.setCosmetic(true);
        painter.setPen(pen);
        QPolygonF line;
        for (const CanvasStroke &stroke : m_document->strokes()) {
            if (stroke.bounds.intersects(visible)) {
                line.clear();
                for (const Ink::Sample &sample : stroke.samples) {
                    line.append(sample.pos);
                }
                if (line.size() == 1) {
                    line.append(line.constFirst() + QPointF(0.1, 0));
                }
                painter.drawPolyline(line);
            }
        }
        painter.resetTransform();
        painter.scale(1.0 / BarCell, 1.0 / BarCell);
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        const QList<int> shown = handles();
        for (const int handle : shown) {
            painter.drawRect(QRectF(handlePos(handle) * m_scale + m_pan - QPointF(12, 12), QSizeF(24, 24)));
        }
        if (!m_notice.isEmpty()) {
            painter.drawRect(QRectF(0, height() - 44, width(), 44));
        }
    }
    // sums of all cells above and to the left, so that every place costs the same four look-ups
    std::vector<int> sums(size_t(columns + 1) * size_t(rows + 1), 0);
    const auto sum = [&sums, columns](int x, int y) -> int & { return sums[size_t(y) * size_t(columns + 1) + size_t(x)]; };
    for (int y = 0; y < rows; ++y) {
        const uchar *row = map.constScanLine(y);
        for (int x = 0; x < columns; ++x) {
            sum(x + 1, y + 1) = row[x] + sum(x, y + 1) + sum(x + 1, y) - sum(x, y);
        }
    }
    const QRectF content = framedSelection();
    const QRectF frame(content.topLeft() * m_scale + m_pan, content.size() * m_scale);
    const auto cost = [&](int x, int y) {
        const double covered = sum(x + across, y + down) - sum(x, y + down) - sum(x + across, y) + sum(x, y);
        const QRectF place(x * BarCell, y * BarCell, across * BarCell, down * BarCell);
        const QRectF inside = place.intersected(frame);
        const double dx = std::max({0.0, frame.left() - place.right(), place.left() - frame.right()});
        const double dy = std::max({0.0, frame.top() - place.bottom(), place.top() - frame.bottom()});
        const double beside = std::abs(place.center().x() - frame.center().x());
        const double below = place.center().y() > frame.center().y() ? 12 : 0;
        return 20 * covered + 0.1 * inside.width() * inside.height() + std::hypot(dx, dy) + 0.15 * beside + below;
    };
    double best = -1;
    QPoint cell;
    for (int y = 0; y + down <= rows; ++y) {
        for (int x = 0; x + across <= columns; ++x) {
            const double here = cost(x, y);
            if (best < 0 || here < best) {
                best = here;
                cell = QPoint(x, y);
            }
        }
    }
    // while colours are tried out it stays under the pen
    const QPoint old = (m_bar->pos() - QPoint(BarCell, BarCell)) / BarCell;
    if (m_bar->isVisible() && m_bar->size() == size && old.x() >= 0 && old.y() >= 0 && old.x() + across <= columns && old.y() + down <= rows && cost(old.x(), old.y()) < best + 60) {
        return;
    }
    m_bar->setGeometry(QRect(cell * BarCell + QPoint(BarCell, BarCell), size));
    m_bar->show();
    m_bar->raise();
}

void CanvasView::finishInteraction()
{
    if (m_action == Action::Type) {
        m_action = Action::None; // not yet a text
    } else if (m_action != Action::None) {
        release();
    }
    commitText();
}

void CanvasView::eraseAlong(QPointF a, QPointF b)
{
    const QRectF changed = CanvasDocument::erase(&m_rubbed, a, b, m_eraserPixels / m_scale, m_wholeStrokes);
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
    QElapsedTimer timer;
    timer.start();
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
    m_cacheScale = m_scale;
    m_cachePan = m_pan;
    m_renderTime = timer.elapsed();
}

void CanvasView::repairCache(const QRectF &area)
{
    if (m_cacheValid) { // otherwise it will be painted as a whole
        repairPixels(QRectF(area.topLeft() * m_scale + m_pan, area.size() * m_scale).toAlignedRect().adjusted(-1, -1, 1, 1));
    }
}

void CanvasView::repairPixels(const QRect &pixels)
{
    QPainter painter(&m_cache);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setClipRect(pixels);
    painter.fillRect(pixels, m_document->paperColor());
    painter.translate(m_pan);
    painter.scale(m_scale, m_scale);
    paintContent(painter, QRectF(toContent(pixels.topLeft()), QSizeF(pixels.size()) / m_scale));
}

/** Given elements, items below ink. */
void CanvasView::paintElements(QPainter &painter, const QList<int> &strokes, const QList<int> &items, double pixelsPerPoint) const
{
    for (const int index : items) {
        const CanvasItem &item = m_document->items().at(index);
        m_document->paintItem(painter, item, item.rect, pixelsPerPoint);
    }
    for (const int index : strokes) {
        const CanvasStroke &stroke = m_document->strokes().at(index);
        Ink::paint(painter, m_document->onPaper(stroke.brush), stroke.lanes);
    }
}

void CanvasView::paintLifted(QPainter &painter)
{
    painter.save();
    if (m_action == Action::Width) {
        const CanvasItem &item = m_document->items().at(m_selectedItems.constFirst());
        m_document->paintItem(painter, item, QRectF(item.rect.topLeft(), QSizeF(m_textWidth, item.rect.height())), m_scale);
    } else {
        if (m_action == Action::Scale) {
            painter.translate(m_dragStart);
            painter.scale(m_factor, m_factor);
            painter.translate(-m_dragStart);
        } else if (m_action == Action::Rotate) {
            painter.translate(m_dragStart);
            painter.rotate(m_angle);
            painter.translate(-m_dragStart);
        } else {
            painter.translate(m_dragDelta);
        }
        if (m_lifted.isNull()) {
            paintElements(painter, m_selectedStrokes, m_selectedItems, m_scale * devicePixelRatioF());
        } else {
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawPixmap(QRectF(toContent(QPointF(0, 0)), QSizeF(size()) / m_scale), m_lifted, QRectF(m_lifted.rect()));
        }
    }
    painter.restore();
}

void CanvasView::paintContent(QPainter &painter, const QRectF &area)
{
    if (m_scale >= 0.2) { // further out the lines would only make it grey
        m_document->paintBackground(painter, area);
    }

    const bool lifted = isLifted();
    const QList<CanvasItem> &items = m_document->items();
    for (int i = 0; i < items.size(); ++i) {
        const bool hidden = (lifted && has(m_selectedItems, i)) || (m_editor && i == m_edited);
        if (!hidden && items.at(i).bounds().intersects(area)) {
            m_document->paintItem(painter, items.at(i), items.at(i).rect, m_scale * devicePixelRatioF());
        }
    }
    const QList<CanvasStroke> &strokes = m_action == Action::Erase ? m_rubbed : m_document->strokes();
    for (int i = 0; i < strokes.size(); ++i) {
        if (!strokes.at(i).bounds.intersects(area) || (lifted && has(m_selectedStrokes, i))) {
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
    const bool stretched = !m_cacheValid && m_zoomTimer.isActive() && !m_cache.isNull() && m_action == Action::None;
    if (!stretched) {
        renderCache();
    }

    QPainter painter(this);
    if (stretched) {
        painter.fillRect(rect(), m_document->paperColor());
        const double factor = m_scale / m_cacheScale;
        painter.drawPixmap(QRectF(m_pan - m_cachePan * factor, m_cache.deviceIndependentSize() * factor), m_cache, QRectF(m_cache.rect()));
    } else {
        painter.drawPixmap(0, 0, m_cache);
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(m_pan);
    painter.scale(m_scale, m_scale);

    if (m_action == Action::Draw && !m_live.isEmpty()) {
        painter.save();
        if (m_shape.isEmpty()) {
            Ink::paint(painter, m_document->onPaper(m_brush), Ink::makeLanes(m_brush, m_live));
        } else {
            for (const QList<Ink::Sample> &samples : std::as_const(m_shape)) {
                Ink::paint(painter, m_document->onPaper(m_brush), Ink::makeLanes(m_brush, samples));
            }
        }
        painter.restore();
    }
    if (isLifted()) {
        paintLifted(painter);
    }

    QPen outline(Accent, 1.2, Qt::DashLine);
    outline.setCosmetic(true);
    painter.setPen(outline);
    painter.setBrush(Qt::NoBrush);
    if (m_action == Action::Lasso) {
        painter.drawPolyline(m_lasso);
    } else if (m_spacing) {
        const double left = toContent(QPointF(0, 0)).x();
        const double right = toContent(QPointF(width(), 0)).x();
        const double from = m_dragStart.y();
        const double to = from + m_dragDelta.y();
        QColor band = Accent;
        band.setAlpha(28);
        painter.fillRect(QRectF(QPointF(left, from), QPointF(right, to)).normalized(), band);
        painter.drawLine(QPointF(left, from), QPointF(right, from));
        outline.setStyle(Qt::SolidLine);
        painter.setPen(outline);
        painter.drawLine(QPointF(left, to), QPointF(right, to));
    } else if (hasSelection()) {
        if (m_action == Action::Rotate) {
            painter.translate(m_dragStart);
            painter.rotate(m_angle);
            painter.translate(-m_dragStart);
        }
        const QTransform turned = painter.transform();
        const QList<int> shown = m_action == Action::Move ? QList<int>() : handles();
        const QRectF frame = framedSelection();
        painter.drawRect(frame);
        if (shown.contains(5)) {
            const QPointF turn = handlePos(5);
            painter.drawLine(QPointF(turn.x(), turn.y() < frame.top() ? frame.top() : frame.bottom()), turn);
        }
        painter.resetTransform();
        painter.setPen(QPen(Accent, 1.5));
        painter.setBrush(Qt::white);
        for (const int handle : shown) {
            const QPointF middle = turned.map(handlePos(handle));
            if (handle == 4) {
                paintGrip(painter, middle);
                painter.setPen(QPen(Accent, 1.5));
                continue;
            }
            if (handle != 5) {
                painter.drawEllipse(middle, HandlePixels / 2, HandlePixels / 2);
                continue;
            }
            // an arrow going round
            painter.drawEllipse(middle, 9, 9);
            const QRectF circle(middle - QPointF(4.5, 4.5), QSizeF(9, 9));
            painter.drawArc(circle, 60 * 16, 290 * 16);
            const QPointF tip = middle + QPointF(4.5 * std::cos(0.17), 4.5 * std::sin(0.17));
            painter.drawPolyline(QPolygonF({tip + QPointF(-3.6, -1.2), tip, tip + QPointF(1.4, -3.6)}));
        }
        if (m_action == Action::Rotate) {
            const QString degrees = QString::number(qRound(std::remainder(m_startAngle + m_angle, 360.0))) + QChar(0x00B0);
            const QRectF box = QRectF(turned.map(handlePos(5)) + QPointF(16, -12), QSizeF(48, 24));
            painter.setPen(Qt::NoPen);
            painter.setBrush(Accent);
            painter.drawRoundedRect(box, 5, 5);
            painter.setPen(Qt::white);
            painter.drawText(box, Qt::AlignCenter, degrees);
        }
    }
    if (!m_notice.isEmpty()) {
        painter.resetTransform();
        const QRectF line = painter.boundingRect(QRectF(16, 0, width() - 32, height() - 16), Qt::AlignHCenter | Qt::AlignBottom | Qt::TextWordWrap, m_notice);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0xff, 0xe0, 0x82));
        painter.drawRoundedRect(line.adjusted(-10, -6, 10, 6), 6, 6);
        painter.setPen(QColor(0x3a, 0x2c, 0x00));
        painter.drawText(line, Qt::AlignCenter | Qt::TextWordWrap, m_notice);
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
    invalidate();
}

void CanvasView::tabletEvent(QTabletEvent *event)
{
    event->accept(); // so Qt does not synthesise mouse events
    m_seenTablet = true;
    m_tabletTime.start();
    const bool eraser = event->pointingDevice()->pointerType() == QPointingDevice::PointerType::Eraser;

    switch (event->type()) {
    case QEvent::TabletPress:
        if (event->button() == Qt::RightButton && m_action == Action::None) {
            requestMenu(event->position());
        } else if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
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
            hover(event->position());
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
    if (event->button() == Qt::RightButton && !foreignMouse(event) && m_action == Action::None) {
        requestMenu(event->position());
        return;
    }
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
        hover(event->position());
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
    // two quick strokes, such as the dots of an umlaut, are not a double click
    if (m_shownTime.isValid() && m_shownTime.elapsed() < 2 * QGuiApplication::styleHints()->mouseDoubleClickInterval()) {
        event->accept();
        return;
    }
    mousePressEvent(event);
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
        if (fingers.isEmpty() && !penBusy && m_touchCount > 0 && m_touchTime.isValid() && m_touchTime.elapsed() < 60 && std::hypot(m_speed.x(), m_speed.y()) > 0.15) {
            m_glideTimer.start(); // runs out gently
        }
        m_touchCount = 0;
        return;
    }
    if (m_touchCount == 0) {
        m_glideTimer.stop();
        m_speed = QPointF();
        m_touchTime.start();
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
        const QPointF delta = centre - m_touchCentre;
        const double factor = fingers.size() > 1 && spread > 0 && m_touchSpread > 0 ? std::pow(spread / m_touchSpread, PinchZoom) : 1.0;
        if (std::abs(factor - 1.0) > 0.002) {
            m_pan += delta;
            zoomAt(centre, factor);
            m_touchSpread = spread;
        } else {
            panBy(delta); // much cheaper; the rest of the spread counts later
        }
        const qint64 elapsed = std::max<qint64>(1, m_touchTime.restart());
        m_speed = m_speed * 0.6 + delta / double(elapsed) * 0.4;
    } else {
        m_touchSpread = spread;
    }
    m_touchCount = fingers.size();
    m_touchCentre = centre;
}

void CanvasView::wheelEvent(QWheelEvent *event)
{
    event->accept();
    m_glideTimer.stop();
    if (event->modifiers() & Qt::ControlModifier) {
        zoomAt(event->position(), std::pow(WheelZoom, std::clamp(event->angleDelta().y(), -240, 240)));
        return;
    }
    QPointF delta = event->pixelDelta().isNull() ? QPointF(event->angleDelta()) / 2.0 : QPointF(event->pixelDelta());
    if ((event->modifiers() & Qt::ShiftModifier) && delta.x() == 0) {
        delta = QPointF(delta.y(), 0);
    }
    panBy(delta);
}

void CanvasView::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat()) {
            m_space = true;
            updateCursor();
        }
    } else if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && hasSelection()) {
        deleteSelection();
    } else if (event->key() == Qt::Key_Escape && hasSelection()) {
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

#include "moc_canvasview.cpp"
