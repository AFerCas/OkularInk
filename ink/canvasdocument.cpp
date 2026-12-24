/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"

#include <KLocalizedString>

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMarginsF>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QUndoCommand>
#include <QUndoStack>
#include <QUuid>

#ifdef OKULARINK_HAVE_POPPLER
#include <poppler-qt6.h>
#endif

#include <algorithm>
#include <cmath>
#include <memory>

namespace
{
class FunctionCommand : public QUndoCommand
{
public:
    FunctionCommand(const std::function<void()> &redoFunction, const std::function<void()> &undoFunction)
        : m_redo(redoFunction)
        , m_undo(undoFunction)
    {
    }
    void redo() override
    {
        m_redo();
    }
    void undo() override
    {
        m_undo();
    }

private:
    std::function<void()> m_redo;
    std::function<void()> m_undo;
};

QString newId()
{
    return QUuid::createUuid().toString(QUuid::Id128);
}

double rounded(double value)
{
    return std::round(value * 1000.0) / 1000.0;
}

QByteArray hashOf(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}

void updateLanes(CanvasStroke &stroke)
{
    stroke.lanes = Ink::makeLanes(stroke.brush, stroke.samples);
    stroke.bounds = Ink::boundingRect(stroke.lanes);
}

CanvasStroke readStroke(const QJsonObject &object)
{
    CanvasStroke stroke;
    stroke.id = object.value(QLatin1String("id")).toVariant().toString();
    if (stroke.id.isEmpty()) {
        stroke.id = newId();
    }
    stroke.toolName = object.value(QLatin1String("tool")).toString();
    stroke.brush = Ink::defaultBrush(Ink::toolFromId(stroke.toolName));
    const QColor color = QColor::fromString(object.value(QLatin1String("color")).toString());
    if (color.isValid()) {
        stroke.brush.color = color;
    }
    stroke.brush.opacity = object.value(QLatin1String("opacity")).toDouble(stroke.brush.opacity);
    stroke.brush.size = object.value(QLatin1String("size")).toDouble(stroke.brush.size);
    const QJsonArray points = object.value(QLatin1String("points")).toArray();
    for (const QJsonValue &value : points) {
        const QJsonArray point = value.toArray();
        if (point.size() >= 2) {
            stroke.samples.append(Ink::Sample {QPointF(point.at(0).toDouble(), point.at(1).toDouble()), point.at(2).toDouble(0.5)});
        }
    }
    return stroke;
}

CanvasItem readItem(const QJsonObject &object)
{
    CanvasItem item;
    item.raw = object;
    item.id = object.value(QLatin1String("id")).toVariant().toString();
    if (item.id.isEmpty()) {
        item.id = newId();
    }
    item.rect = QRectF(object.value(QLatin1String("x")).toDouble(),
                       object.value(QLatin1String("y")).toDouble(),
                       object.value(QLatin1String("w")).toDouble(),
                       object.value(QLatin1String("h")).toDouble());
    const QString type = object.value(QLatin1String("type")).toString();
    if (type == QLatin1String("pdf")) {
        item.type = CanvasItem::Type::Pdf;
        item.path = object.value(QLatin1String("path")).toString();
        item.page = object.value(QLatin1String("page")).toInt();
    } else if (type == QLatin1String("image")) {
        item.type = CanvasItem::Type::Image;
        item.data = object.value(QLatin1String("data")).toString();
        const qsizetype comma = item.data.indexOf(QLatin1Char(','));
        item.image.loadFromData(QByteArray::fromBase64(item.data.mid(comma + 1).toLatin1()));
    }
    return item;
}
}

CanvasDocument::CanvasDocument(QObject *parent)
    : QObject(parent)
    , m_background(QStringLiteral("plain"))
    , m_undo(new QUndoStack(this))
    , m_pdfCache(200 * 1024)
{
}

void CanvasDocument::push(const std::function<void()> &redo, const std::function<void()> &undo)
{
    m_undo->push(new FunctionCommand(redo, undo)); // runs redo
}

void CanvasDocument::clear()
{
    m_strokes.clear();
    m_items.clear();
    m_title.clear();
    m_background = QStringLiteral("plain");
    m_blackPaper = false;
    m_path.clear();
    m_diskHash.clear();
    m_pdfCache.clear();
    m_undo->clear();
    Q_EMIT changed();
}

bool CanvasDocument::load(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    const QByteArray data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        *error = file.errorString();
        return false;
    }

    QByteArray json = data;
    if (json.startsWith(QByteArray("\xef\xbb\xbf"))) {
        json.remove(0, 3);
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    const QJsonObject root = document.object();
    if (parseError.error != QJsonParseError::NoError || !root.value(QLatin1String("strokes")).isArray() || !root.value(QLatin1String("items")).isArray()) {
        *error = i18n("The file is not a readable note.");
        return false;
    }
    if (root.value(QLatin1String("version")).toInt(1) > 1) {
        *error = i18n("The note was written by a newer version of OkularInk.");
        return false;
    }

    QList<CanvasStroke> strokes;
    const QJsonArray strokeArray = root.value(QLatin1String("strokes")).toArray();
    for (const QJsonValue &value : strokeArray) {
        CanvasStroke stroke = readStroke(value.toObject());
        if (!stroke.samples.isEmpty()) {
            updateLanes(stroke);
            strokes.append(stroke);
        }
    }
    QList<CanvasItem> items;
    const QJsonArray itemArray = root.value(QLatin1String("items")).toArray();
    for (const QJsonValue &value : itemArray) {
        items.append(readItem(value.toObject()));
    }

    m_strokes = strokes;
    m_items = items;
    m_title = root.value(QLatin1String("title")).toString();
    m_background = root.value(QLatin1String("background")).toString(QStringLiteral("plain"));
    m_blackPaper = root.value(QLatin1String("paper")).toString() == QLatin1String("black");
    m_path = QFileInfo(path).absoluteFilePath();
    m_diskHash = hashOf(data);
    m_pdfCache.clear();
    m_undo->clear();
    Q_EMIT changed();
    return true;
}

QByteArray CanvasDocument::toJson() const
{
    QJsonArray strokes;
    for (const CanvasStroke &stroke : m_strokes) {
        QJsonArray points;
        for (const Ink::Sample &sample : stroke.samples) {
            points.append(QJsonArray {rounded(sample.pos.x()), rounded(sample.pos.y()), rounded(sample.pressure)});
        }
        QJsonObject object;
        object.insert(QStringLiteral("id"), stroke.id);
        object.insert(QStringLiteral("tool"), stroke.toolName);
        object.insert(QStringLiteral("color"), stroke.brush.color.name());
        object.insert(QStringLiteral("opacity"), stroke.brush.opacity);
        object.insert(QStringLiteral("size"), stroke.brush.size);
        object.insert(QStringLiteral("points"), points);
        strokes.append(object);
    }

    QJsonArray items;
    for (const CanvasItem &item : m_items) {
        QJsonObject object = item.raw;
        if (item.type != CanvasItem::Type::Unknown) {
            object = QJsonObject();
            object.insert(QStringLiteral("id"), item.id);
            if (item.type == CanvasItem::Type::Pdf) {
                object.insert(QStringLiteral("type"), QStringLiteral("pdf"));
                object.insert(QStringLiteral("path"), item.path);
                object.insert(QStringLiteral("page"), item.page);
            } else {
                object.insert(QStringLiteral("type"), QStringLiteral("image"));
                object.insert(QStringLiteral("data"), item.data);
            }
            object.insert(QStringLiteral("x"), rounded(item.rect.x()));
            object.insert(QStringLiteral("y"), rounded(item.rect.y()));
            object.insert(QStringLiteral("w"), rounded(item.rect.width()));
            object.insert(QStringLiteral("h"), rounded(item.rect.height()));
        }
        items.append(object);
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("title"), m_title);
    root.insert(QStringLiteral("background"), m_background);
    if (m_blackPaper) {
        root.insert(QStringLiteral("paper"), QStringLiteral("black"));
    }
    root.insert(QStringLiteral("strokes"), strokes);
    root.insert(QStringLiteral("items"), items);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

CanvasDocument::SaveResult CanvasDocument::save(const QString &path, bool overwrite, QString *error)
{
    const QFileInfo info(path);
    const QString absolute = info.absoluteFilePath();

    if (!overwrite && info.exists()) {
        QFile current(absolute);
        if (absolute != m_path || !current.open(QIODevice::ReadOnly) || hashOf(current.readAll()) != m_diskHash) {
            return SaveResult::Conflict;
        }
    }

    if (!QDir().mkpath(info.absolutePath())) {
        *error = i18n("Could not create the folder %1.", info.absolutePath());
        return SaveResult::Error;
    }

    if (m_title.isEmpty()) {
        m_title = info.fileName();
        if (m_title.endsWith(QLatin1String(".okink.json"), Qt::CaseInsensitive)) {
            m_title.chop(11);
        }
    }

    const QByteArray data = toJson();
    QSaveFile file(absolute);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        *error = file.errorString();
        return SaveResult::Error; // an uncommitted QSaveFile leaves the old file alone
    }

    m_path = absolute;
    m_diskHash = hashOf(data);
    m_undo->setClean();
    return SaveResult::Ok;
}

void CanvasDocument::addStroke(const Ink::Brush &brush, const QList<Ink::Sample> &samples)
{
    if (samples.isEmpty()) {
        return;
    }
    CanvasStroke stroke;
    stroke.id = newId();
    stroke.toolName = Ink::toolId(brush.tool);
    stroke.brush = brush;
    stroke.samples = samples;
    updateLanes(stroke);
    push(
        [this, stroke]() {
            m_strokes.append(stroke);
            Q_EMIT strokeAppended();
        },
        [this]() {
            m_strokes.removeLast();
            Q_EMIT changed();
        });
}

void CanvasDocument::addImage(const QImage &image, const QRectF &rect)
{
    if (image.isNull()) {
        return;
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
        return;
    }
    CanvasItem item;
    item.id = newId();
    item.type = CanvasItem::Type::Image;
    item.rect = rect;
    item.image = image;
    item.data = QLatin1String("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
    push(
        [this, item]() {
            m_items.append(item);
            Q_EMIT changed();
        },
        [this]() {
            m_items.removeLast();
            Q_EMIT changed();
        });
}

void CanvasDocument::addPdfPage(const QString &path, int page, const QRectF &rect)
{
    CanvasItem item;
    item.id = newId();
    item.type = CanvasItem::Type::Pdf;
    item.rect = rect;
    item.path = path;
    item.page = page;
    push(
        [this, item]() {
            m_items.append(item);
            Q_EMIT changed();
        },
        [this]() {
            m_items.removeLast();
            Q_EMIT changed();
        });
}

void CanvasDocument::removeElements(QList<int> strokes, QList<int> items)
{
    if (strokes.isEmpty() && items.isEmpty()) {
        return;
    }
    std::sort(strokes.begin(), strokes.end());
    std::sort(items.begin(), items.end());
    QList<CanvasStroke> removedStrokes;
    for (const int index : std::as_const(strokes)) {
        removedStrokes.append(m_strokes.at(index));
    }
    QList<CanvasItem> removedItems;
    for (const int index : std::as_const(items)) {
        removedItems.append(m_items.at(index));
    }
    push(
        [this, strokes, items]() {
            for (qsizetype i = strokes.size() - 1; i >= 0; --i) {
                m_strokes.removeAt(strokes.at(i));
            }
            for (qsizetype i = items.size() - 1; i >= 0; --i) {
                m_items.removeAt(items.at(i));
            }
            Q_EMIT changed();
        },
        [this, strokes, items, removedStrokes, removedItems]() {
            for (qsizetype i = 0; i < strokes.size(); ++i) {
                m_strokes.insert(strokes.at(i), removedStrokes.at(i));
            }
            for (qsizetype i = 0; i < items.size(); ++i) {
                m_items.insert(items.at(i), removedItems.at(i));
            }
            Q_EMIT changed();
        });
}

void CanvasDocument::moveElements(const QList<int> &strokes, const QList<int> &items, QPointF delta)
{
    if ((strokes.isEmpty() && items.isEmpty()) || delta.isNull()) {
        return;
    }
    QList<CanvasStroke> oldStrokes;
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        oldStrokes.append(stroke);
        for (Ink::Sample &sample : stroke.samples) {
            sample.pos += delta;
        }
        updateLanes(stroke);
        newStrokes.append(stroke);
    }
    QList<CanvasItem> oldItems;
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        oldItems.append(item);
        item.rect.translate(delta);
        // unknown items are written from their raw object
        item.raw.insert(QStringLiteral("x"), item.rect.x());
        item.raw.insert(QStringLiteral("y"), item.rect.y());
        newItems.append(item);
    }
    const auto apply = [this, strokes, items](const QList<CanvasStroke> &s, const QList<CanvasItem> &it) {
        for (qsizetype i = 0; i < strokes.size(); ++i) {
            m_strokes[strokes.at(i)] = s.at(i);
        }
        for (qsizetype i = 0; i < items.size(); ++i) {
            m_items[items.at(i)] = it.at(i);
        }
        Q_EMIT changed();
    };
    push([apply, newStrokes, newItems]() { apply(newStrokes, newItems); }, [apply, oldStrokes, oldItems]() { apply(oldStrokes, oldItems); });
}

void CanvasDocument::setItemRect(int index, const QRectF &rect)
{
    const CanvasItem before = m_items.at(index);
    if (before.rect == rect) {
        return;
    }
    CanvasItem after = before;
    after.rect = rect;
    after.raw.insert(QStringLiteral("x"), rect.x());
    after.raw.insert(QStringLiteral("y"), rect.y());
    after.raw.insert(QStringLiteral("w"), rect.width());
    after.raw.insert(QStringLiteral("h"), rect.height());
    push(
        [this, index, after]() {
            m_items[index] = after;
            Q_EMIT changed();
        },
        [this, index, before]() {
            m_items[index] = before;
            Q_EMIT changed();
        });
}

void CanvasDocument::setBackground(const QString &background)
{
    const QString before = m_background;
    if (before == background) {
        return;
    }
    push(
        [this, background]() {
            m_background = background;
            Q_EMIT changed();
        },
        [this, before]() {
            m_background = before;
            Q_EMIT changed();
        });
}

void CanvasDocument::setBlackPaper(bool black)
{
    if (m_blackPaper == black) {
        return;
    }
    const auto apply = [this](bool value) {
        m_blackPaper = value;
        Q_EMIT changed();
    };
    push([apply, black]() { apply(black); }, [apply, black]() { apply(!black); });
}

Ink::Brush CanvasDocument::onPaper(Ink::Brush brush) const
{
    const QColor hsl = brush.color.toHsl();
    if (m_blackPaper && hsl.lightnessF() < 0.5F) {
        brush.color = QColor::fromHslF(std::max(0.0F, hsl.hslHueF()), hsl.hslSaturationF(), 1.0F - hsl.lightnessF()).toRgb();
    }
    return brush;
}

QRectF CanvasDocument::erase(QList<CanvasStroke> *strokes, QPointF a, QPointF b, double radius)
{
    const QRectF reach = QRectF(a, b).normalized().adjusted(-radius - 1, -radius - 1, radius + 1, radius + 1);
    QRectF changed;
    QList<CanvasStroke> result;
    for (const CanvasStroke &stroke : std::as_const(*strokes)) {
        QList<QList<Ink::Sample>> pieces;
        if (!stroke.bounds.intersects(reach) || !Ink::erase(stroke.brush, stroke.samples, a, b, radius, &pieces)) {
            result.append(stroke);
            continue;
        }
        changed = changed.united(stroke.bounds);
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            CanvasStroke piece = stroke;
            if (i > 0) {
                piece.id = newId();
            }
            piece.samples = pieces.at(i);
            updateLanes(piece);
            changed = changed.united(piece.bounds);
            result.append(piece);
        }
    }
    if (!changed.isNull()) {
        *strokes = result;
    }
    return changed;
}

void CanvasDocument::replaceStrokes(const QList<CanvasStroke> &strokes)
{
    push(
        [this, strokes]() {
            m_strokes = strokes;
            Q_EMIT changed();
        },
        [this, before = m_strokes]() {
            m_strokes = before;
            Q_EMIT changed();
        });
}

QRectF CanvasDocument::contentRect() const
{
    QRectF rect;
    for (const CanvasStroke &stroke : m_strokes) {
        rect = rect.united(stroke.bounds);
    }
    for (const CanvasItem &item : m_items) {
        rect = rect.united(item.rect);
    }
    return rect;
}

QRectF CanvasDocument::exportRect() const
{
    QRectF rect = contentRect();
    if (rect.isEmpty()) {
        rect = QRectF(0, 0, 595 - 2 * ExportMargin, 842 - 2 * ExportMargin); // an empty note gives an A4 page
    }
    return rect.adjusted(-ExportMargin, -ExportMargin, ExportMargin, ExportMargin);
}

QSizeF CanvasDocument::exportPageSize() const
{
    const QSizeF size = exportRect().size();
    const double scale = std::min(1.0, MaxPageSide / std::max(size.width(), size.height()));
    return size * scale;
}

bool CanvasDocument::exportPdf(const QString &path, QString *error) const
{
    const QRectF area = exportRect();
    const QSizeF pageSize = exportPageSize();

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = file.errorString();
        return false;
    }
    {
        QPdfWriter writer(&file);
        writer.setCreator(QStringLiteral("OkularInk"));
        writer.setTitle(m_title);
        writer.setResolution(72); // one painter unit is one point
        writer.setPageSize(QPageSize(pageSize, QPageSize::Point, QString(), QPageSize::ExactMatch));
        writer.setPageMargins(QMarginsF(0, 0, 0, 0));

        QPainter painter;
        if (!painter.begin(&writer)) {
            *error = i18n("Could not write the PDF.");
            return false;
        }
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.scale(pageSize.width() / area.width(), pageSize.height() / area.height());
        painter.translate(-area.topLeft());
        if (m_blackPaper) {
            painter.fillRect(area, paperColor());
        }
        paintBackground(painter, area);
        for (const CanvasItem &item : m_items) {
            paintItem(painter, item, item.rect, 300.0 / 72.0);
        }
        for (const CanvasStroke &stroke : m_strokes) {
            painter.save();
            Ink::paint(painter, onPaper(stroke.brush), stroke.lanes);
            painter.restore();
        }
        if (!painter.end()) {
            *error = i18n("Could not write the PDF.");
            return false;
        }
    }
    if (!file.commit()) {
        *error = file.errorString();
        return false;
    }
    return true;
}

void CanvasDocument::paintBackground(QPainter &painter, const QRectF &area) const
{
    const bool lined = m_background == QLatin1String("lined");
    const bool grid = m_background == QLatin1String("grid");
    const bool dots = m_background == QLatin1String("dots");
    if (!lined && !grid && !dots) {
        return;
    }
    const double step = lined ? 24.0 : 20.0;
    const double firstX = std::ceil(area.left() / step) * step;
    const double firstY = std::ceil(area.top() / step) * step;

    painter.save();
    painter.setPen(QPen(m_blackPaper ? QColor(0x3c, 0x44, 0x50) : QColor(0xc8, 0xd2, 0xe0), dots ? 1.6 : 0.5, Qt::SolidLine, Qt::RoundCap));
    if (dots) {
        for (double y = firstY; y <= area.bottom(); y += step) {
            for (double x = firstX; x <= area.right(); x += step) {
                painter.drawLine(QPointF(x, y), QPointF(x + 0.01, y));
            }
        }
    } else {
        for (double y = firstY; y <= area.bottom(); y += step) {
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
        if (grid) {
            for (double x = firstX; x <= area.right(); x += step) {
                painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
            }
        }
    }
    painter.restore();
}

void CanvasDocument::paintItem(QPainter &painter, const CanvasItem &item, const QRectF &rect, double pixelsPerPoint) const
{
    QImage image = item.image;
    if (item.type == CanvasItem::Type::Pdf) {
        image = pdfImage(item, pixelsPerPoint);
    }
    if (!image.isNull()) {
        painter.drawImage(rect, image);
        return;
    }
    painter.save();
    painter.setPen(QPen(Qt::gray, 1.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect);
    const QString label = item.type == CanvasItem::Type::Pdf ? item.path : i18n("Unreadable item");
    painter.drawText(rect, Qt::AlignCenter | Qt::TextWrapAnywhere, label);
    painter.restore();
}

QString CanvasDocument::resolvedPath(const QString &path) const
{
    if (QFileInfo(path).isAbsolute() || m_path.isEmpty()) {
        return path;
    }
    return QFileInfo(m_path).absoluteDir().absoluteFilePath(path);
}

#ifdef OKULARINK_HAVE_POPPLER
static std::unique_ptr<Poppler::Page> openPdfPage(const std::unique_ptr<Poppler::Document> &document, int page)
{
    if (!document || document->isLocked() || page < 0 || page >= document->numPages()) {
        return nullptr;
    }
    return document->page(page);
}
#endif

int CanvasDocument::pdfPageCount(const QString &path)
{
#ifdef OKULARINK_HAVE_POPPLER
    const std::unique_ptr<Poppler::Document> document = Poppler::Document::load(path);
    if (document && !document->isLocked()) {
        return document->numPages();
    }
#else
    Q_UNUSED(path);
#endif
    return 0;
}

QSizeF CanvasDocument::pdfPageSize(const QString &path, int page)
{
#ifdef OKULARINK_HAVE_POPPLER
    const std::unique_ptr<Poppler::Document> document = Poppler::Document::load(path);
    const std::unique_ptr<Poppler::Page> pdfPage = openPdfPage(document, page);
    if (pdfPage) {
        return pdfPage->pageSizeF();
    }
#else
    Q_UNUSED(path);
    Q_UNUSED(page);
#endif
    return QSizeF();
}

QImage CanvasDocument::pdfImage(const CanvasItem &item, double pixelsPerPoint) const
{
#ifdef OKULARINK_HAVE_POPPLER
    // resolution in steps, so zooming does not render the page again and again
    const int step = std::clamp(static_cast<int>(std::ceil(pixelsPerPoint * 2.0)), 1, 9);
    const QString key = QString::number(step) + QLatin1Char(':') + QString::number(item.page) + QLatin1Char(':') + QString::number(qRound(item.rect.width())) + QLatin1Char(':') + item.path;
    if (const QImage *cached = m_pdfCache.object(key)) {
        return *cached;
    }
    QImage image;
    std::unique_ptr<Poppler::Document> document = Poppler::Document::load(resolvedPath(item.path));
    if (document) {
        document->setRenderHint(Poppler::Document::Antialiasing);
        document->setRenderHint(Poppler::Document::TextAntialiasing);
    }
    const std::unique_ptr<Poppler::Page> page = openPdfPage(document, item.page);
    if (page) {
        const QSizeF size = page->pageSizeF();
        const double longest = std::max(size.width(), size.height());
        if (longest > 0 && size.width() > 0) {
            // the item may be larger or smaller than the page; never more than 6000 pixels
            const double dpi = std::min(36.0 * step * item.rect.width() / size.width(), 6000.0 * 72.0 / longest);
            image = page->renderToImage(dpi, dpi);
        }
    }
    // a failure is cached too, so a missing file is not retried on every repaint
    m_pdfCache.insert(key, new QImage(image), std::max<qsizetype>(1, image.sizeInBytes() / 1024));
    return image;
#else
    Q_UNUSED(item);
    Q_UNUSED(pixelsPerPoint);
    return QImage();
#endif
}

#include "moc_canvasdocument.cpp"
