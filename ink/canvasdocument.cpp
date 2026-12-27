/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"
#include "markdown.h"
#include "notelink.h"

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
#include <QTextLayout>
#include <QTextOption>
#include <QThread>
#include <QTransform>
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

constexpr int LayoutPixels = 100; // text is laid out at this size and scaled, so it wraps alike at every zoom and in the PDF

/** Lays out text in a box of @p width points and returns its height. Paints it if there is a painter. */
double layoutText(const QString &text, double fontSize, double width, bool bold, bool markdown, QPainter *painter, QPointF topLeft, const QColor &paper = Qt::white)
{
    if (markdown || Markdown::hasCodeBlock(text)) {
        const double pixel = fontSize / LayoutPixels;
        if (painter) {
            painter->save();
            painter->translate(topLeft);
            painter->scale(pixel, pixel);
        }
        const double height = Markdown::layout(text, LayoutPixels, width / pixel, bold, markdown, painter, paper);
        if (painter) {
            painter->restore();
        }
        return height * pixel;
    }
    const QFont font = CanvasDocument::layoutFont(bold);
    const double bulletWidth = QFontMetricsF(font).horizontalAdvance(CanvasDocument::bullet());
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    const double scale = fontSize / LayoutPixels;
    if (painter) {
        painter->save();
        painter->translate(topLeft);
        painter->scale(scale, scale);
    }
    double height = 0;
    const QStringList paragraphs = text.split(QLatin1Char('\n'));
    for (const QString &paragraph : paragraphs) {
        const double indent = paragraph.startsWith(CanvasDocument::bullet()) ? bulletWidth : 0;
        QTextLayout layout(paragraph, font);
        layout.setTextOption(option);
        bool first = true;
        layout.beginLayout();
        for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
            const double x = first ? 0 : indent;
            line.setLineWidth(std::max(1.0, width / scale - x));
            line.setPosition(QPointF(x, height));
            height += line.height();
            first = false;
        }
        layout.endLayout();
        if (painter) {
            layout.draw(painter, QPointF(0, 0));
        }
    }
    if (painter) {
        painter->restore();
    }
    return height * scale;
}

/** Shifts without computing the lanes again: fast, and the grain of a pencil stays as it is. */
void translate(CanvasStroke &stroke, QPointF delta)
{
    stroke.edited = true;
    for (Ink::Sample &sample : stroke.samples) {
        sample.pos += delta;
    }
    for (QPolygonF &path : stroke.lanes.paths) {
        path.translate(delta);
    }
    stroke.bounds.translate(delta);
}

QTransform turnAround(QPointF centre, double degrees)
{
    QTransform transform;
    transform.translate(centre.x(), centre.y());
    transform.rotate(degrees);
    transform.translate(-centre.x(), -centre.y());
    return transform;
}

/** -180 to 180, without the dust of many small turns. */
double normalAngle(double degrees)
{
    const double angle = std::remainder(degrees, 360.0);
    return std::abs(angle) < 0.001 ? 0.0 : angle;
}

/** A new size for a text, whose beginning stays where it is on the paper even if it is turned. */
void resizeText(CanvasItem &item, double width)
{
    const QPointF corner = turnAround(item.rect.center(), item.angle).map(item.rect.topLeft());
    const QSizeF size(width, CanvasDocument::textHeight(item.text, item.fontSize, width, item.bold, item.markdown));
    const QPointF centre = corner + QTransform().rotate(item.angle).map(QPointF(size.width(), size.height()) / 2);
    item.rect = QRectF(centre - QPointF(size.width(), size.height()) / 2, size);
}

QString idOf(const QJsonObject &object)
{
    return object.value(QLatin1String("id")).toVariant().toString();
}

/** Alpha and unreadable colours are not used, but stay in the file unless the colour is changed. */
QColor readColor(const QJsonValue &value, const QColor &fallback)
{
    const QColor color = QColor::fromString(value.toString());
    return color.isValid() ? color : fallback;
}

void writeColor(QJsonObject &object, const QColor &color, const QColor &fallback)
{
    if (!object.contains(QLatin1String("color")) || readColor(object.value(QLatin1String("color")), fallback) != color) {
        object.insert(QStringLiteral("color"), color.name());
    }
}

/** Writes a number unless the one in the file already means the same. */
void writeNumber(QJsonObject &object, const char *key, double value, double inFile)
{
    if (!object.value(QLatin1String(key)).isDouble() || std::abs(inFile - value) > 0.0005) {
        object.insert(QLatin1String(key), rounded(value));
    }
}

QList<Ink::Sample> readSamples(const QJsonValue &points)
{
    QList<Ink::Sample> samples;
    const QJsonArray array = points.toArray();
    for (const QJsonValue &value : array) {
        const QJsonArray point = value.toArray();
        if (point.size() >= 2 && point.at(0).isDouble() && point.at(1).isDouble()) {
            samples.append(Ink::Sample {QPointF(point.at(0).toDouble(), point.at(1).toDouble()), point.at(2).toDouble(0.5)});
        }
    }
    return samples;
}

Ink::Brush readBrush(const QJsonObject &object)
{
    Ink::Brush brush = Ink::defaultBrush(Ink::toolFromId(object.value(QLatin1String("tool")).toString()));
    brush.color = readColor(object.value(QLatin1String("color")), brush.color);
    brush.opacity = object.value(QLatin1String("opacity")).toDouble(brush.opacity);
    brush.size = object.value(QLatin1String("size")).toDouble(brush.size);
    brush.nibTurn = object.value(QLatin1String("nibTurn")).toDouble();
    return brush;
}

CanvasStroke readStroke(const QJsonObject &object)
{
    CanvasStroke stroke;
    stroke.raw = object;
    stroke.id = idOf(object);
    if (stroke.id.isEmpty()) {
        stroke.id = newId();
    }
    stroke.toolName = object.value(QLatin1String("tool")).toString();
    stroke.brush = readBrush(object);
    stroke.samples = readSamples(object.value(QLatin1String("points")));
    return stroke;
}

QJsonObject strokeToJson(const CanvasStroke &stroke)
{
    if (!stroke.edited && !stroke.raw.isEmpty()) {
        return stroke.raw;
    }
    QJsonObject object = stroke.raw;
    object.remove(QLatin1String("polys")); // outlines the companion app computed from the points
    if (idOf(object) != stroke.id) {
        object.insert(QStringLiteral("id"), stroke.id);
    }
    if (object.value(QLatin1String("tool")).toString() != stroke.toolName) {
        object.insert(QStringLiteral("tool"), stroke.toolName);
    }
    const Ink::Brush before = readBrush(object);
    writeColor(object, stroke.brush.color, Ink::defaultBrush(stroke.brush.tool).color);
    writeNumber(object, "opacity", stroke.brush.opacity, before.opacity);
    writeNumber(object, "size", stroke.brush.size, before.size);
    if (stroke.brush.nibTurn != 0) {
        writeNumber(object, "nibTurn", stroke.brush.nibTurn, before.nibTurn);
    } else {
        object.remove(QLatin1String("nibTurn"));
    }
    const QList<Ink::Sample> old = stroke.raw.isEmpty() ? QList<Ink::Sample>() : readSamples(object.value(QLatin1String("points")));
    const bool same = std::equal(old.begin(), old.end(), stroke.samples.begin(), stroke.samples.end(), [](const Ink::Sample &a, const Ink::Sample &b) { return a.pos == b.pos && a.pressure == b.pressure; });
    if (!same) {
        QJsonArray points;
        for (const Ink::Sample &sample : stroke.samples) {
            points.append(QJsonArray {rounded(sample.pos.x()), rounded(sample.pos.y()), rounded(sample.pressure)});
        }
        object.insert(QStringLiteral("points"), points);
    }
    return object;
}

double readFontSize(const QJsonObject &object)
{
    return std::clamp(object.value(QLatin1String("size")).toDouble(14), 1.0, 1000.0);
}

const QColor TextColor(0x11, 0x11, 0x11);

/** @p folder is where the note is, empty if it has no file. */
QString filePath(const QString &path, const QString &folder)
{
    if (path.isEmpty() || folder.isEmpty() || QFileInfo(path).isAbsolute()) {
        return path;
    }
    return QDir::cleanPath(QDir(folder).absoluteFilePath(path));
}

CanvasItem readItem(const QJsonObject &object, const QString &folder)
{
    CanvasItem item;
    item.raw = object;
    item.id = idOf(object);
    if (item.id.isEmpty()) {
        item.id = newId();
    }
    item.rect = QRectF(object.value(QLatin1String("x")).toDouble(),
                       object.value(QLatin1String("y")).toDouble(),
                       object.value(QLatin1String("w")).toDouble(),
                       object.value(QLatin1String("h")).toDouble());
    const QString type = object.value(QLatin1String("type")).toString();
    if (type == QLatin1String("pdf") && object.value(QLatin1String("path")).isString()) {
        item.type = CanvasItem::Type::Pdf;
        item.path = object.value(QLatin1String("path")).toString();
        item.file = filePath(item.path, folder);
        item.page = object.value(QLatin1String("page")).toInt();
    } else if (type == QLatin1String("image") && object.value(QLatin1String("data")).isString()) {
        item.type = CanvasItem::Type::Image;
        item.data = object.value(QLatin1String("data")).toString();
        const qsizetype comma = item.data.indexOf(QLatin1Char(','));
        item.image.loadFromData(QByteArray::fromBase64(item.data.mid(comma + 1).toLatin1()));
    } else if (type == QLatin1String("text") && object.value(QLatin1String("text")).isString()) {
        item.type = CanvasItem::Type::Text;
        item.text = object.value(QLatin1String("text")).toString();
        item.fontSize = readFontSize(object);
        item.color = readColor(object.value(QLatin1String("color")), TextColor);
        item.bold = object.value(QLatin1String("bold")).toBool();
        item.markdown = object.value(QLatin1String("markdown")).toBool();
        item.angle = normalAngle(object.value(QLatin1String("angle")).toDouble());
        resizeText(item, std::max(item.rect.width(), item.fontSize));
    }
    if (item.type != CanvasItem::Type::Unknown) {
        item.angle = normalAngle(object.value(QLatin1String("angle")).toDouble());
    }
    return item;
}

QJsonObject itemToJson(const CanvasItem &item, const QString &folder)
{
    QJsonObject object = item.raw;
    const bool moved = item.type == CanvasItem::Type::Pdf && (object.isEmpty() || filePath(item.path, folder) != item.file);
    if (moved) {
        // the note goes to another folder; an absolute path stays one
        const QString path = QFileInfo(item.path).isAbsolute() || folder.isEmpty() ? item.file : QDir(folder).relativeFilePath(item.file);
        object.insert(QStringLiteral("path"), path);
    }
    if (item.type == CanvasItem::Type::Unknown || (!item.edited && !item.raw.isEmpty())) {
        return object;
    }
    if (idOf(object) != item.id) {
        object.insert(QStringLiteral("id"), item.id);
    }
    const auto put = [&object](const char *key, const QJsonValue &value) { object.insert(QLatin1String(key), value); };
    if (item.type == CanvasItem::Type::Pdf) {
        put("type", QStringLiteral("pdf"));
        if (object.value(QLatin1String("page")).toInt() != item.page || !object.contains(QLatin1String("page"))) {
            put("page", item.page);
        }
    } else if (item.type == CanvasItem::Type::Text) {
        put("type", QStringLiteral("text"));
        put("text", item.text);
        writeNumber(object, "size", item.fontSize, readFontSize(object));
        writeColor(object, item.color, TextColor);
        if (item.bold) {
            put("bold", true);
        } else {
            object.remove(QLatin1String("bold"));
        }
        if (item.markdown) {
            put("markdown", true);
        } else {
            object.remove(QLatin1String("markdown"));
        }
    } else {
        put("type", QStringLiteral("image"));
        put("data", item.data);
    }
    put("x", rounded(item.rect.x()));
    put("y", rounded(item.rect.y()));
    put("w", rounded(item.rect.width()));
    put("h", rounded(item.rect.height()));
    if (item.angle != 0) {
        put("angle", rounded(item.angle));
    } else {
        object.remove(QLatin1String("angle"));
    }
    return object;
}

QString readBackground(const QJsonObject &root)
{
    return root.value(QLatin1String("background")).toString(QStringLiteral("plain"));
}

/** "black" or "#rrggbb"; anything else is shown as white. */
QColor readPaper(const QJsonObject &root)
{
    const QString name = root.value(QLatin1String("paper")).toString();
    if (name == QLatin1String("black")) {
        return Qt::black;
    }
    const QColor color = name.size() == 7 && name.startsWith(QLatin1Char('#')) ? QColor::fromString(name) : QColor();
    return color.isValid() ? color : QColor(Qt::white);
}

/** Puts what this version cannot show back where it was. */
void putBack(QJsonArray &array, const QList<std::pair<int, QJsonValue>> &others)
{
    for (const auto &[index, value] : others) {
        array.insert(std::min(qsizetype(index), array.size()), value);
    }
}

struct Outcome {
    CanvasDocument::SaveResult result = CanvasDocument::SaveResult::Error;
    QString error;
    QByteArray hash;
};

/** What replaces a file. @p known is the hash of the content the note knows, empty for a file it does not know. */
Outcome writeNote(const CanvasNote &note, const QString &path, bool overwrite, const QByteArray &known)
{
    Outcome outcome;
    const QFileInfo info(path);
    const auto check = [&]() {
        QFile current(path);
        if (!current.exists()) {
            return known.isEmpty() ? CanvasDocument::SaveResult::Ok : CanvasDocument::SaveResult::Missing;
        }
        if (known.isEmpty()) {
            return CanvasDocument::SaveResult::Conflict; // exists, but is not this note
        }
        QByteArray content;
        if (current.open(QIODevice::ReadOnly)) {
            content = current.readAll();
        }
        if (!current.isOpen() || current.error() != QFileDevice::NoError) {
            outcome.error = current.errorString(); // locked for the moment, says nothing about its content
            return CanvasDocument::SaveResult::Error;
        }
        return hashOf(content) == known ? CanvasDocument::SaveResult::Ok : CanvasDocument::SaveResult::Conflict;
    };
    if (!overwrite) {
        outcome.result = check();
        if (outcome.result != CanvasDocument::SaveResult::Ok) {
            return outcome;
        }
        outcome.result = CanvasDocument::SaveResult::Error;
    }
    if (!QDir().mkpath(info.absolutePath())) {
        outcome.error = i18n("Could not create the folder %1.", info.absolutePath());
        return outcome;
    }
    const QByteArray data = note.toJson(info.absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.flush()) {
        outcome.error = file.errorString();
        return outcome; // an uncommitted QSaveFile leaves the old file alone
    }
    if (!overwrite) { // again: writing took a while
        const CanvasDocument::SaveResult now = check();
        if (now != CanvasDocument::SaveResult::Ok) {
            file.cancelWriting();
            outcome.result = now;
            return outcome;
        }
    }
    if (!file.commit()) {
        outcome.error = file.errorString();
        return outcome;
    }
    outcome.result = CanvasDocument::SaveResult::Ok;
    outcome.hash = hashOf(data);
    return outcome;
}
}

QByteArray CanvasNote::toJson(const QString &folder) const
{
    QJsonArray strokeArray;
    for (const CanvasStroke &stroke : strokes) {
        strokeArray.append(strokeToJson(stroke));
    }
    putBack(strokeArray, otherStrokes);
    QJsonArray itemArray;
    for (const CanvasItem &item : items) {
        itemArray.append(itemToJson(item, folder));
    }
    putBack(itemArray, otherItems);

    QJsonObject root = raw;
    root.insert(QStringLiteral("version"), 1);
    if (!root.contains(QLatin1String("title"))) {
        root.insert(QStringLiteral("title"), title);
    }
    if ((raw.isEmpty() && !root.contains(QLatin1String("background"))) || readBackground(root) != background) {
        root.insert(QStringLiteral("background"), background);
    }
    if (readPaper(root) != paper) {
        if (paper != QColor(Qt::white)) {
            root.insert(QStringLiteral("paper"), paper == QColor(Qt::black) ? QStringLiteral("black") : paper.name());
        } else {
            root.remove(QLatin1String("paper"));
        }
    }
    root.insert(QStringLiteral("strokes"), strokeArray);
    root.insert(QStringLiteral("items"), itemArray);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

/** One save in another thread. */
struct CanvasDocument::Job {
    CanvasNote note;
    QString path;
    QByteArray known;
    bool draft = false;
    qint64 revision = 0;
    std::optional<CanvasItem> openText;
    Outcome outcome;
    std::unique_ptr<QThread> thread;
};

QRectF CanvasItem::bounds() const
{
    return angle == 0 ? rect : turnAround(rect.center(), angle).mapRect(rect);
}

bool CanvasItem::contains(QPointF pos, double margin) const
{
    return rect.adjusted(-margin, -margin, margin, margin).contains(angle == 0 ? pos : turnAround(rect.center(), -angle).map(pos));
}

CanvasDocument::CanvasDocument(QObject *parent)
    : QObject(parent)
    , m_background(QStringLiteral("plain"))
    , m_defaultBackground(m_background)
    , m_undo(new QUndoStack(this))
    , m_pdfCache(200 * 1024)
{
    connect(m_undo, &QUndoStack::indexChanged, this, [this]() { ++m_revision; });
}

CanvasDocument::~CanvasDocument()
{
    if (m_job) {
        m_job->thread->wait();
    }
}

void CanvasDocument::push(const std::function<void()> &redo, const std::function<void()> &undo)
{
    m_undo->push(new FunctionCommand(redo, undo)); // runs redo
}

void CanvasDocument::clear()
{
    finishSaving();
    m_openText.reset();
    m_savedText.reset();
    m_otherStrokes.clear();
    m_otherItems.clear();
    m_strokes.clear();
    m_items.clear();
    m_title.clear();
    m_background = m_defaultBackground;
    m_paper = m_defaultPaper;
    m_raw = QJsonObject();
    m_path.clear();
    m_diskHash.clear();
    m_pdfCache.clear();
    m_undo->clear();
    m_savedRevision = m_revision;
    Q_EMIT changed();
}

void CanvasDocument::setDefaultPaper(const QString &background, const QColor &paper)
{
    m_defaultBackground = background;
    m_defaultPaper = paper.isValid() ? QColor(paper.rgb()) : QColor(Qt::white);
    if (m_path.isEmpty() && isEmpty() && m_undo->count() == 0) {
        m_background = background;
        m_paper = m_defaultPaper;
        Q_EMIT changed();
    }
}

bool CanvasDocument::load(const QString &path, QString *error)
{
    finishSaving();
    QByteArray data;
    if (!read(path, &data, error)) {
        return false;
    }
    m_path = QFileInfo(path).absoluteFilePath();
    m_diskHash = hashOf(data);
    return true;
}

bool CanvasDocument::loadDraft(const QString &path, QString *error)
{
    finishSaving();
    QByteArray data;
    if (!read(path, &data, error)) {
        return false;
    }
    m_path.clear();
    m_diskHash.clear();
    m_raw = QJsonObject();
    m_undo->resetClean(); // it still has no file
    return true;
}

bool CanvasDocument::read(const QString &path, QByteArray *data, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = file.errorString();
        return false;
    }
    *data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        *error = file.errorString();
        return false;
    }

    QByteArray json = *data;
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
    const QJsonValue version = root.value(QLatin1String("version"));
    if (!version.isUndefined() && !(version.isDouble() && version.toDouble() == 1.0)) {
        *error = i18n("The note was written by another version of OkularInk, which this one does not know.");
        return false;
    }

    const QString folder = QFileInfo(path).absolutePath();
    QList<CanvasStroke> strokes;
    QList<std::pair<int, QJsonValue>> otherStrokes;
    const QJsonArray strokeArray = root.value(QLatin1String("strokes")).toArray();
    for (int i = 0; i < strokeArray.size(); ++i) {
        CanvasStroke stroke = readStroke(strokeArray.at(i).toObject());
        if (stroke.samples.isEmpty()) {
            otherStrokes.append({i, strokeArray.at(i)});
        } else {
            updateLanes(stroke);
            strokes.append(stroke);
        }
    }
    QList<CanvasItem> items;
    QList<std::pair<int, QJsonValue>> otherItems;
    const QJsonArray itemArray = root.value(QLatin1String("items")).toArray();
    for (int i = 0; i < itemArray.size(); ++i) {
        if (itemArray.at(i).isObject()) {
            items.append(readItem(itemArray.at(i).toObject(), folder));
        } else {
            otherItems.append({i, itemArray.at(i)});
        }
    }

    m_strokes = strokes;
    m_items = items;
    m_otherStrokes = otherStrokes;
    m_otherItems = otherItems;
    m_openText.reset();
    m_savedText.reset();
    m_title = root.value(QLatin1String("title")).toString();
    if (strokeArray.isEmpty() && itemArray.isEmpty() && !root.contains(QLatin1String("background"))) {
        m_background = m_defaultBackground; // a new note from a document
        m_paper = m_defaultPaper;
    } else {
        m_background = readBackground(root);
        m_paper = readPaper(root);
    }
    m_raw = root;
    m_raw.remove(QLatin1String("strokes"));
    m_raw.remove(QLatin1String("items"));
    m_pdfCache.clear();
    m_undo->clear();
    m_savedRevision = m_revision;
    Q_EMIT changed();
    return true;
}

CanvasNote CanvasDocument::note() const
{
    CanvasNote note {m_strokes, m_items, m_otherStrokes, m_otherItems, m_title, m_background, m_paper, m_raw};
    if (m_openText) {
        const bool known = m_openIndex >= 0 && m_openIndex < note.items.size();
        if (known && m_openText->text.isEmpty()) {
            note.items.removeAt(m_openIndex);
        } else if (known) {
            note.items[m_openIndex] = *m_openText;
        } else if (!m_openText->text.isEmpty()) {
            note.items.append(*m_openText);
        }
    }
    return note;
}

static bool sameText(const std::optional<CanvasItem> &a, const std::optional<CanvasItem> &b)
{
    if (!a || !b) {
        return a.has_value() == b.has_value();
    }
    return a->text == b->text && a->fontSize == b->fontSize && a->color == b->color && a->bold == b->bold && a->markdown == b->markdown && a->rect.topLeft() == b->rect.topLeft() && a->rect.width() == b->rect.width();
}

void CanvasDocument::setOpenText(const std::optional<CanvasItem> &item, int index)
{
    m_openText = item;
    m_openIndex = index;
}

bool CanvasDocument::needsSave() const
{
    return m_revision != m_savedRevision || !sameText(m_openText, m_savedText);
}

bool CanvasDocument::isUnsaved() const
{
    if (m_path.isEmpty()) {
        return !m_undo->isClean() || m_openText;
    }
    // undone back to what is in the file counts as saved
    return needsSave() && !(m_undo->isClean() && sameText(m_openText, m_savedText));
}

CanvasDocument::SaveResult CanvasDocument::save(const QString &path, bool overwrite, QString *error)
{
    finishSaving();
    const QString absolute = QFileInfo(path).absoluteFilePath();
    if (m_title.isEmpty() && !m_raw.contains(QLatin1String("title"))) {
        m_title = QFileInfo(path).fileName();
        if (m_title.endsWith(QLatin1String(".okink.json"), Qt::CaseInsensitive)) {
            m_title.chop(11);
        }
    }
    const QJsonObject raw = m_raw;
    if (!m_path.isEmpty() && absolute != m_path) {
        m_raw.remove(QLatin1String("formerNames")); // symbols in documents belong to the original, not to a copy
    }
    const Outcome outcome = writeNote(note(), absolute, overwrite, absolute == m_path ? m_diskHash : QByteArray());
    if (outcome.result != SaveResult::Ok) {
        m_raw = raw;
        *error = outcome.error;
        return outcome.result;
    }
    if (m_path != absolute) {
        m_path = absolute;
        m_pdfCache.clear();
    }
    m_diskHash = outcome.hash;
    m_savedRevision = m_revision;
    m_savedText = m_openText;
    if (m_openText) {
        m_undo->resetClean(); // the file is ahead of what undo knows
    } else {
        m_undo->setClean();
    }
    return SaveResult::Ok;
}

CanvasDocument::SaveResult CanvasDocument::rename(const QString &fileName, QString *error)
{
    finishSaving();
    const QFileInfo old(m_path);
    const QJsonObject raw = m_raw;
    const QString title = m_title;
    QJsonArray names;
    const QJsonArray before = m_raw.value(QLatin1String("formerNames")).toArray();
    for (const QJsonValue &name : before) {
        const QString text = name.toString();
        if (text.compare(fileName, Qt::CaseInsensitive) != 0 && text.compare(old.fileName(), Qt::CaseInsensitive) != 0) {
            names.append(name);
        }
    }
    names.append(old.fileName());
    m_raw.insert(QStringLiteral("formerNames"), names);
    m_title = NoteLink::title(fileName);
    m_raw.insert(QStringLiteral("title"), m_title);
    const SaveResult saved = save(m_path, false, error);
    if (saved != SaveResult::Ok) {
        m_raw = raw;
        m_title = title;
        return saved;
    }
    // written first, so that the symbols find the note whenever this is interrupted
    const QString path = old.absoluteDir().absoluteFilePath(fileName);
    QFile file(m_path);
    if (!file.rename(path)) {
        *error = file.errorString();
        m_raw = raw;
        m_title = title;
        QString ignored;
        save(m_path, false, &ignored);
        return SaveResult::Error;
    }
    m_path = path;
    return SaveResult::Ok;
}

void CanvasDocument::saveInBackground()
{
    if (!m_path.isEmpty()) {
        startJob(m_path, false);
    }
}

void CanvasDocument::saveDraftInBackground(const QString &path)
{
    startJob(path, true);
}

bool CanvasDocument::saveDraft(const QString &path, QString *error)
{
    finishSaving();
    const Outcome outcome = writeNote(note(), path, true, QByteArray());
    *error = outcome.error;
    if (outcome.result == SaveResult::Ok) {
        m_savedRevision = m_revision;
        m_savedText = m_openText;
        return true;
    }
    return false;
}

void CanvasDocument::startJob(const QString &path, bool draft)
{
    finishSaving();
    m_job = std::make_unique<Job>();
    Job *job = m_job.get();
    job->note = note();
    job->path = path;
    job->known = m_diskHash;
    job->draft = draft;
    job->revision = m_revision;
    job->openText = m_openText;
    // the thread only touches its job, which lives until it was waited for
    job->thread.reset(QThread::create([job]() { job->outcome = writeNote(job->note, job->path, job->draft, job->draft ? QByteArray() : job->known); }));
    connect(job->thread.get(), &QThread::finished, this, [this, job]() {
        if (m_job.get() == job) {
            takeJob();
        }
    });
    job->thread->start(QThread::LowPriority);
}

void CanvasDocument::finishSaving()
{
    if (m_job) {
        takeJob();
    }
}

void CanvasDocument::takeJob()
{
    const std::unique_ptr<Job> job = std::move(m_job);
    job->thread->wait();
    const Outcome &outcome = job->outcome;
    if (outcome.result == SaveResult::Ok) {
        m_savedRevision = job->revision;
        m_savedText = job->openText;
        if (!job->draft) {
            m_diskHash = outcome.hash;
            if (job->revision == m_revision && !job->openText) {
                m_undo->setClean();
            } else {
                // the state in the file is not the one undo would call clean
                m_undo->resetClean();
            }
        }
    }
    Q_EMIT backgroundSaved(outcome.result, outcome.error);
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

void CanvasDocument::shapeLastStroke(const QList<QList<Ink::Sample>> &shape)
{
    if (m_strokes.isEmpty() || shape.isEmpty()) {
        return;
    }
    const CanvasStroke drawn = m_strokes.constLast();
    QList<CanvasStroke> strokes = m_strokes;
    strokes.removeLast();
    for (const QList<Ink::Sample> &samples : shape) {
        CanvasStroke stroke = drawn;
        stroke.id = newId();
        stroke.raw = QJsonObject();
        stroke.samples = samples;
        updateLanes(stroke);
        strokes.append(stroke);
    }
    replaceStrokes(strokes);
}

void CanvasDocument::appendItem(const CanvasItem &item)
{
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
    appendItem(item);
}

void CanvasDocument::addPdfPage(const QString &path, int page, const QRectF &rect)
{
    CanvasItem item;
    item.id = newId();
    item.type = CanvasItem::Type::Pdf;
    item.rect = rect;
    item.path = path;
    item.file = path;
    item.page = page;
    appendItem(item);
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

void CanvasDocument::replaceElements(const QList<int> &strokes, const QList<CanvasStroke> &newStrokes, const QList<int> &items, const QList<CanvasItem> &newItems)
{
    QList<CanvasStroke> oldStrokes;
    for (const int index : strokes) {
        oldStrokes.append(m_strokes.at(index));
    }
    QList<CanvasItem> oldItems;
    for (const int index : items) {
        oldItems.append(m_items.at(index));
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

static void setRect(CanvasItem &item, const QRectF &rect)
{
    item.edited = true;
    item.rect = rect;
    // unknown items are written from their raw object
    item.raw.insert(QStringLiteral("x"), rect.x());
    item.raw.insert(QStringLiteral("y"), rect.y());
    item.raw.insert(QStringLiteral("w"), rect.width());
    item.raw.insert(QStringLiteral("h"), rect.height());
}

void CanvasDocument::moveElements(const QList<int> &strokes, const QList<int> &items, QPointF delta)
{
    if ((strokes.isEmpty() && items.isEmpty()) || delta.isNull()) {
        return;
    }
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        translate(stroke, delta);
        newStrokes.append(stroke);
    }
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        setRect(item, item.rect.translated(delta));
        newItems.append(item);
    }
    replaceElements(strokes, newStrokes, items, newItems);
}

void CanvasDocument::scaleElements(const QList<int> &strokes, const QList<int> &items, QPointF origin, double factor)
{
    if ((strokes.isEmpty() && items.isEmpty()) || !(factor > 0) || factor == 1.0) {
        return;
    }
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        for (Ink::Sample &sample : stroke.samples) {
            sample.pos = origin + (sample.pos - origin) * factor;
        }
        stroke.brush.size *= factor;
        stroke.edited = true;
        updateLanes(stroke);
        newStrokes.append(stroke);
    }
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        item.fontSize *= factor;
        setRect(item, QRectF(origin + (item.rect.topLeft() - origin) * factor, item.rect.size() * factor));
        newItems.append(item);
    }
    replaceElements(strokes, newStrokes, items, newItems);
}

void CanvasDocument::rotateElements(const QList<int> &strokes, const QList<int> &items, QPointF centre, double degrees)
{
    if ((strokes.isEmpty() && items.isEmpty()) || normalAngle(degrees) == 0) {
        return;
    }
    const QTransform turn = turnAround(centre, degrees);
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        for (Ink::Sample &sample : stroke.samples) {
            sample.pos = turn.map(sample.pos);
        }
        stroke.brush.nibTurn = normalAngle(stroke.brush.nibTurn + degrees); // thick and thin stay where they were
        stroke.edited = true;
        updateLanes(stroke);
        newStrokes.append(stroke);
    }
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        setRect(item, item.rect.translated(turn.map(item.rect.center()) - item.rect.center()));
        if (item.type != CanvasItem::Type::Unknown) {
            item.angle = normalAngle(item.angle + degrees);
        }
        newItems.append(item);
    }
    replaceElements(strokes, newStrokes, items, newItems);
}

void CanvasDocument::recolorElements(const QList<int> &strokes, const QList<int> &items, const QColor &color)
{
    QList<int> changedStrokes;
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        if (stroke.brush.color != color) {
            stroke.brush.color = color;
            stroke.edited = true;
            changedStrokes.append(index);
            newStrokes.append(stroke);
        }
    }
    QList<int> changedItems;
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        if (item.type == CanvasItem::Type::Text && item.color != color) {
            item.color = color;
            item.edited = true;
            changedItems.append(index);
            newItems.append(item);
        }
    }
    if (!changedStrokes.isEmpty() || !changedItems.isEmpty()) {
        replaceElements(changedStrokes, newStrokes, changedItems, newItems);
    }
}

void CanvasDocument::thickenElements(const QList<int> &strokes, const QList<int> &items, double factor)
{
    QList<CanvasStroke> newStrokes;
    for (const int index : strokes) {
        CanvasStroke stroke = m_strokes.at(index);
        stroke.brush.size = std::clamp(stroke.brush.size * factor, 0.3, 100.0);
        stroke.edited = true;
        updateLanes(stroke);
        newStrokes.append(stroke);
    }
    QList<int> texts;
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        if (item.type == CanvasItem::Type::Text) {
            item.fontSize = std::clamp(item.fontSize * factor, 4.0, 400.0);
            resizeText(item, item.rect.width());
            item.edited = true;
            texts.append(index);
            newItems.append(item);
        }
    }
    if (!strokes.isEmpty() || !texts.isEmpty()) {
        replaceElements(strokes, newStrokes, texts, newItems);
    }
}

QByteArray CanvasDocument::copyElements(QList<int> strokes, QList<int> items) const
{
    std::sort(strokes.begin(), strokes.end()); // keeps what lies on top on top
    std::sort(items.begin(), items.end());
    CanvasDocument copy;
    for (const int index : std::as_const(strokes)) {
        copy.m_strokes.append(m_strokes.at(index));
    }
    for (const int index : std::as_const(items)) {
        CanvasItem item = m_items.at(index);
        if (item.type == CanvasItem::Type::Pdf) {
            item.path = item.file; // the other note may be in another folder
            item.raw.insert(QStringLiteral("path"), item.file);
        }
        copy.m_items.append(item);
    }
    return copy.note().toJson(QString());
}

static bool readElements(const QByteArray &data, QList<CanvasStroke> *strokes, QList<CanvasItem> *items)
{
    const QJsonObject root = QJsonDocument::fromJson(data).object();
    const QJsonArray strokeArray = root.value(QLatin1String("strokes")).toArray();
    for (const QJsonValue &value : strokeArray) {
        CanvasStroke stroke = readStroke(value.toObject());
        if (!stroke.samples.isEmpty()) {
            updateLanes(stroke);
            strokes->append(stroke);
        }
    }
    const QJsonArray itemArray = root.value(QLatin1String("items")).toArray();
    for (const QJsonValue &value : itemArray) {
        items->append(readItem(value.toObject(), QString()));
    }
    return !strokes->isEmpty() || !items->isEmpty();
}

static QRectF rectOf(const QList<CanvasStroke> &strokes, const QList<CanvasItem> &items)
{
    QRectF rect;
    for (const CanvasStroke &stroke : strokes) {
        rect = rect.united(stroke.bounds);
    }
    for (const CanvasItem &item : items) {
        rect = rect.united(item.bounds());
    }
    return rect;
}

QRectF CanvasDocument::copiedRect(const QByteArray &data)
{
    QList<CanvasStroke> strokes;
    QList<CanvasItem> items;
    readElements(data, &strokes, &items);
    return rectOf(strokes, items);
}

bool CanvasDocument::pasteElements(const QByteArray &data, QPointF centre, QList<int> *strokes, QList<int> *items)
{
    QList<CanvasStroke> newStrokes;
    QList<CanvasItem> newItems;
    if (!readElements(data, &newStrokes, &newItems)) {
        return false;
    }
    const QPointF delta = centre - rectOf(newStrokes, newItems).center();
    for (CanvasStroke &stroke : newStrokes) {
        stroke.id = newId();
        translate(stroke, delta);
    }
    for (CanvasItem &item : newItems) {
        item.id = newId();
        item.raw.insert(QStringLiteral("id"), item.id);
        setRect(item, item.rect.translated(delta));
    }
    strokes->clear();
    items->clear();
    for (qsizetype i = 0; i < newStrokes.size(); ++i) {
        strokes->append(int(m_strokes.size() + i));
    }
    for (qsizetype i = 0; i < newItems.size(); ++i) {
        items->append(int(m_items.size() + i));
    }
    push(
        [this, newStrokes, newItems]() {
            m_strokes.append(newStrokes);
            m_items.append(newItems);
            Q_EMIT changed();
        },
        [this, s = newStrokes.size(), i = newItems.size()]() {
            m_strokes.remove(m_strokes.size() - s, s);
            m_items.remove(m_items.size() - i, i);
            Q_EMIT changed();
        });
    return true;
}

QString CanvasDocument::bullet()
{
    return QStringLiteral("\u2022 ");
}

QFont CanvasDocument::layoutFont(bool bold)
{
    QFont font;
    font.setBold(bold);
    font.setPixelSize(LayoutPixels);
    font.setHintingPreference(QFont::PreferNoHinting);
    return font;
}

double CanvasDocument::textHeight(const QString &text, double fontSize, double width, bool bold, bool markdown)
{
    return layoutText(text, fontSize, width, bold, markdown, nullptr, QPointF());
}

CanvasItem CanvasDocument::makeText(const QString &text, double fontSize, const QColor &color, const QRectF &rect, bool bold, bool markdown)
{
    CanvasItem item;
    item.id = newId();
    item.type = CanvasItem::Type::Text;
    item.text = text;
    item.fontSize = fontSize;
    item.color = color;
    item.bold = bold;
    item.markdown = markdown;
    item.rect = QRectF(rect.topLeft(), QSizeF(rect.width(), textHeight(text, fontSize, rect.width(), bold, markdown)));
    return item;
}

CanvasItem CanvasDocument::changedText(int index, const QString &text, double fontSize, const QColor &color, bool bold, bool markdown, double width) const
{
    CanvasItem item = m_items.at(index);
    const double newWidth = width > 0 ? width : item.rect.width();
    if (item.text != text || !qFuzzyCompare(item.fontSize, fontSize) || item.color != color || item.bold != bold || item.markdown != markdown || !qFuzzyCompare(item.rect.width(), newWidth)) {
        item.text = text;
        item.fontSize = fontSize;
        item.color = color;
        item.bold = bold;
        item.markdown = markdown;
        item.edited = true;
        resizeText(item, newWidth);
    }
    return item;
}

void CanvasDocument::addText(const QString &text, double fontSize, const QColor &color, const QRectF &rect, bool bold, bool markdown)
{
    appendItem(makeText(text, fontSize, color, rect, bold, markdown));
}

void CanvasDocument::setText(int index, const QString &text, double fontSize, const QColor &color, bool bold, bool markdown, double width)
{
    const CanvasItem &old = m_items.at(index);
    if (old.text != text || !qFuzzyCompare(old.fontSize, fontSize) || old.color != color || old.bold != bold || old.markdown != markdown || (width > 0 && !qFuzzyCompare(old.rect.width(), width))) {
        replaceElements({}, {}, {index}, {changedText(index, text, fontSize, color, bold, markdown, width)});
    }
}

void CanvasDocument::setBold(const QList<int> &items, bool bold)
{
    QList<int> texts;
    QList<CanvasItem> newItems;
    for (const int index : items) {
        CanvasItem item = m_items.at(index);
        if (item.type == CanvasItem::Type::Text && item.bold != bold) {
            item.bold = bold;
            resizeText(item, item.rect.width());
            item.edited = true;
            texts.append(index);
            newItems.append(item);
        }
    }
    if (!texts.isEmpty()) {
        replaceElements({}, {}, texts, newItems);
    }
}

void CanvasDocument::setMarkdown(const QList<int> &items, bool markdown)
{
    changeTexts(items, [markdown](CanvasItem &item) { item.markdown = markdown; });
}

void CanvasDocument::toggleCodeBlock(const QList<int> &items)
{
    changeTexts(items, [](CanvasItem &item) { item.text = Markdown::toggledCodeBlock(item.text); });
}

void CanvasDocument::changeTexts(const QList<int> &items, const std::function<void(CanvasItem &)> &change)
{
    QList<int> texts;
    QList<CanvasItem> newItems;
    for (const int index : items) {
        const CanvasItem &old = m_items.at(index);
        if (old.type != CanvasItem::Type::Text) {
            continue;
        }
        CanvasItem item = old;
        change(item);
        if (item.text != old.text || item.markdown != old.markdown) {
            resizeText(item, item.rect.width());
            item.edited = true;
            texts.append(index);
            newItems.append(item);
        }
    }
    if (!texts.isEmpty()) {
        replaceElements({}, {}, texts, newItems);
    }
}

void CanvasDocument::setTextWidth(int index, double width)
{
    CanvasItem item = m_items.at(index);
    width = std::max(width, 2 * item.fontSize);
    if (qFuzzyCompare(item.rect.width(), width)) {
        return;
    }
    resizeText(item, width);
    item.edited = true;
    replaceElements({}, {}, {index}, {item});
}

void CanvasDocument::elementsBelow(double y, QList<int> *strokes, QList<int> *items) const
{
    strokes->clear();
    items->clear();
    for (int i = 0; i < m_strokes.size(); ++i) {
        if (m_strokes.at(i).bounds.center().y() > y) {
            strokes->append(i);
        }
    }
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).rect.center().y() > y) {
            items->append(i);
        }
    }
}

bool CanvasDocument::elementAt(QPointF pos, double tolerance, int *stroke, int *item) const
{
    *stroke = -1;
    *item = -1;
    for (int i = int(m_strokes.size()) - 1; i >= 0; --i) {
        const CanvasStroke &candidate = m_strokes.at(i);
        Ink::Lanes lanes = candidate.lanes; // only a test, the stroke keeps its own
        if (candidate.bounds.adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(pos) && Ink::erase(&lanes, pos, pos, tolerance)) {
            *stroke = i;
            return true;
        }
    }
    for (int i = int(m_items.size()) - 1; i >= 0; --i) {
        if (m_items.at(i).contains(pos)) {
            *item = i;
            return true;
        }
    }
    return false;
}

QRectF CanvasDocument::boundsOf(const QList<int> &strokes, const QList<int> &items) const
{
    QRectF rect;
    for (const int index : strokes) {
        rect = rect.united(m_strokes.at(index).bounds);
    }
    for (const int index : items) {
        rect = rect.united(m_items.at(index).bounds());
    }
    return rect;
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

void CanvasDocument::setPaperColor(const QColor &color)
{
    const QColor before = m_paper;
    const QColor after(color.rgb());
    if (!color.isValid() || before == after) {
        return;
    }
    const auto apply = [this](const QColor &value) {
        m_paper = value;
        Q_EMIT changed();
    };
    push([apply, after]() { apply(after); }, [apply, before]() { apply(before); });
}

QColor CanvasDocument::onPaper(const QColor &color) const
{
    const QColor hsl = color.toHsl();
    if (darkPaper() && hsl.lightnessF() < 0.5F) {
        return QColor::fromHslF(std::max(0.0F, hsl.hslHueF()), hsl.hslSaturationF(), 1.0F - hsl.lightnessF()).toRgb();
    }
    return color;
}

Ink::Brush CanvasDocument::onPaper(Ink::Brush brush) const
{
    brush.color = onPaper(brush.color);
    return brush;
}

QRectF CanvasDocument::erase(QList<CanvasStroke> *strokes, QPointF a, QPointF b, double radius, bool wholeStrokes)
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
        if (wholeStrokes) {
            continue;
        }
        for (qsizetype i = 0; i < pieces.size(); ++i) {
            CanvasStroke piece = stroke;
            if (i > 0) {
                piece.id = newId();
            }
            piece.samples = pieces.at(i);
            piece.edited = true;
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
        rect = rect.united(item.bounds());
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
        if (m_paper != QColor(Qt::white)) {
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
    QColor rule = m_paper == QColor(Qt::black) ? QColor(0x3c, 0x44, 0x50) : QColor(0xc8, 0xd2, 0xe0);
    if (m_paper != QColor(Qt::black) && m_paper != QColor(Qt::white)) {
        // a quarter of the way to a grey blue that stands out
        const QColor far = darkPaper() ? QColor(0xa0, 0xb0, 0xc8) : QColor(0x40, 0x58, 0x80);
        rule = QColor((3 * m_paper.red() + far.red()) / 4, (3 * m_paper.green() + far.green()) / 4, (3 * m_paper.blue() + far.blue()) / 4);
    }
    painter.setPen(QPen(rule, dots ? 1.6 : 0.5, Qt::SolidLine, Qt::RoundCap));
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
    if (item.angle != 0) {
        CanvasItem straight = item;
        straight.angle = 0;
        painter.save();
        painter.setTransform(turnAround(rect.center(), item.angle), true);
        paintItem(painter, straight, rect, pixelsPerPoint);
        painter.restore();
        return;
    }
    if (item.type == CanvasItem::Type::Text) {
        painter.save();
        painter.setPen(onPaper(item.color));
        layoutText(item.text, item.fontSize, rect.width(), item.bold, item.markdown, &painter, rect.topLeft(), m_paper);
        painter.restore();
        return;
    }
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
    const QString key = QString::number(step) + QLatin1Char(':') + QString::number(item.page) + QLatin1Char(':') + QString::number(qRound(item.rect.width())) + QLatin1Char(':') + item.file;
    if (const QImage *cached = m_pdfCache.object(key)) {
        return *cached;
    }
    QImage image;
    std::unique_ptr<Poppler::Document> document = Poppler::Document::load(item.file);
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
