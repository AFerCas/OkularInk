/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_CANVASDOCUMENT_H
#define OKULARINK_CANVASDOCUMENT_H

#include "inkbrush.h"

#include <QByteArray>
#include <QCache>
#include <QFont>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QRectF>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

class QPainter;
class QUndoStack;

struct CanvasStroke {
    QString id;
    QString toolName; ///< as read, so unknown tools survive a save
    Ink::Brush brush;
    QList<Ink::Sample> samples;
    Ink::Lanes lanes;
    QRectF bounds;
    QJsonObject raw; ///< as read; written back as it is until the stroke is edited
    bool edited = false; ///< then only what changed is written into raw
};

struct CanvasItem {
    enum class Type { Image, Pdf, Text, Unknown };
    QString id;
    Type type = Type::Unknown;
    QRectF rect;
    QString path; ///< PDF items, as stored
    QString file; ///< PDF items: where path points to, stays right if the note is saved elsewhere
    int page = 0; ///< PDF items, 0-based
    QString data; ///< image items: data URL as stored
    QImage image; ///< image items: decoded
    QString text; ///< text items
    double fontSize = 14; ///< text items, points
    QColor color; ///< text items
    bool bold = false; ///< text items, the whole box
    bool markdown = false; ///< text items: shown as Markdown; code blocks are always shown as such
    double angle = 0; ///< degrees clockwise around the middle of rect; unknown items have none
    QJsonObject raw; ///< as read; written back as it is until the item is edited
    bool edited = false; ///< then only what changed is written into raw

    /** What it covers as turned; rect is the item before turning. */
    QRectF bounds() const;
    bool contains(QPointF pos, double margin = 0) const;
};

/** Everything that is written into a file. Cheap to copy and safe to read in another thread. */
struct CanvasNote {
    QList<CanvasStroke> strokes;
    QList<CanvasItem> items;
    QList<std::pair<int, QJsonValue>> otherStrokes;
    QList<std::pair<int, QJsonValue>> otherItems;
    QString title;
    QString background;
    QColor paper = Qt::white;
    QJsonObject raw;

    /** For a file in @p folder: relative PDF paths are written for that place. */
    QByteArray toJson(const QString &folder) const;
};

/** Model of one *.okink.json note. All coordinates are in points, y down. Every change goes through the undo stack. */
class CanvasDocument : public QObject
{
    Q_OBJECT
public:
    /** Conflict: the file has other content than this note knows. Missing: it was renamed or removed. */
    enum class SaveResult { Ok, Conflict, Missing, Error };

    static constexpr double ExportMargin = 24.0;
    static constexpr double MaxPageSide = 14400.0;

    explicit CanvasDocument(QObject *parent = nullptr);
    ~CanvasDocument() override;

    QUndoStack *undoStack() const
    {
        return m_undo;
    }
    const QList<CanvasStroke> &strokes() const
    {
        return m_strokes;
    }
    const QList<CanvasItem> &items() const
    {
        return m_items;
    }
    QString background() const
    {
        return m_background;
    }
    QColor paperColor() const
    {
        return m_paper;
    }
    bool darkPaper() const
    {
        return m_paper.lightnessF() < 0.5F;
    }
    /** What a new note, or an empty one that says nothing about its paper, looks like. */
    void setDefaultPaper(const QString &background, const QColor &paper);
    /** The colour as it looks on this paper: dark ink turns light on dark paper, the stored colour stays. */
    QColor onPaper(const QColor &color) const;
    Ink::Brush onPaper(Ink::Brush brush) const;
    QString title() const
    {
        return m_title;
    }
    bool isEmpty() const
    {
        return m_strokes.isEmpty() && m_items.isEmpty();
    }

    /** Back to an empty, unsaved note. */
    void clear();
    /** On failure the document is left unchanged. */
    bool load(const QString &path, QString *error);
    /**
     * Atomic write. Without @p overwrite, nothing is written if the file changed on disk or disappeared
     * since it was loaded or saved, or if @p path is another file that already exists. The file is compared
     * as the very last step before it is replaced.
     */
    SaveResult save(const QString &path, bool overwrite, QString *error);

    /**
     * Saves the note and gives its file another name in the same folder, never that of an existing file.
     * The note keeps the earlier name, see NoteLink::renamed().
     */
    SaveResult rename(const QString &fileName, QString *error);

    /** Like save() to the same file, but the work is done in another thread. Ends with backgroundSaved(). */
    void saveInBackground();
    /** The same for a copy somewhere else, which does not become the note's file. */
    void saveDraftInBackground(const QString &path);
    bool saveDraft(const QString &path, QString *error);
    /** An unsaved note again. On failure the document is left unchanged. */
    bool loadDraft(const QString &path, QString *error);
    bool isSaving() const
    {
        return m_job != nullptr;
    }
    /** Waits for a background save and takes its result into account; backgroundSaved() is emitted from here. */
    void finishSaving();
    /** There is something the last save, in the background or not, did not write. */
    bool needsSave() const;
    /** Differs from its file, or has none and something was written. */
    bool isUnsaved() const;
    /** The text being typed: not part of the note yet, but saved with it. Index -1 for a new one. */
    void setOpenText(const std::optional<CanvasItem> &item, int index);
    bool hasOpenText() const
    {
        return m_openText.has_value();
    }

    void addStroke(const Ink::Brush &brush, const QList<Ink::Sample> &samples);
    /** Replaces the last stroke by its clean shape; undo brings the hand-drawn one back. */
    void shapeLastStroke(const QList<QList<Ink::Sample>> &shape);
    void addImage(const QImage &image, const QRectF &rect);
    void addPdfPage(const QString &path, int page, const QRectF &rect);
    /** Indices must be valid and unique. One undo step. */
    void removeElements(QList<int> strokes, QList<int> items);
    void moveElements(const QList<int> &strokes, const QList<int> &items, QPointF delta);
    /** Pen width and font size grow with the rest. */
    void scaleElements(const QList<int> &strokes, const QList<int> &items, QPointF origin, double factor);
    /** Clockwise. Unknown items only move along, this version does not know how to turn them. */
    void rotateElements(const QList<int> &strokes, const QList<int> &items, QPointF centre, double degrees);
    /** Ink and text; pictures are left alone. */
    void recolorElements(const QList<int> &strokes, const QList<int> &items, const QColor &color);
    /** Pen width of ink, font size of text. */
    void thickenElements(const QList<int> &strokes, const QList<int> &items, double factor);

    /** The clipboard form, readable by any note. */
    QByteArray copyElements(QList<int> strokes, QList<int> items) const;
    /** Appends the copies, centred on @p centre, with new ids. False if @p data is no such copy. */
    bool pasteElements(const QByteArray &data, QPointF centre, QList<int> *strokes, QList<int> *items);
    static QRectF copiedRect(const QByteArray &data);

    void addText(const QString &text, double fontSize, const QColor &color, const QRectF &rect, bool bold = false, bool markdown = false);
    /** Without a @p width the text keeps its own. */
    void setText(int index, const QString &text, double fontSize, const QColor &color, bool bold = false, bool markdown = false, double width = 0);
    void setBold(const QList<int> &items, bool bold);
    void setMarkdown(const QList<int> &items, bool markdown);
    /** Every text becomes a code block, or an ordinary text again. */
    void toggleCodeBlock(const QList<int> &items);
    static CanvasItem makeText(const QString &text, double fontSize, const QColor &color, const QRectF &rect, bool bold, bool markdown = false);
    CanvasItem changedText(int index, const QString &text, double fontSize, const QColor &color, bool bold, bool markdown = false, double width = 0) const;
    void setTextWidth(int index, double width);
    /** The font text is laid out with, before it is scaled to its size. */
    static QFont layoutFont(bool bold = false);
    static double textHeight(const QString &text, double fontSize, double width, bool bold = false, bool markdown = false);
    /** A line that starts with this is an item of a list: what does not fit into it continues below its first letter. */
    static QString bullet();

    /** Moves everything whose middle is below @p y. */
    void elementsBelow(double y, QList<int> *strokes, QList<int> *items) const;

    /** The stroke or, below the ink, the item at a point. False if there is none. */
    bool elementAt(QPointF pos, double tolerance, int *stroke, int *item) const;
    QRectF boundsOf(const QList<int> &strokes, const QList<int> &items) const;
    void setBackground(const QString &background);
    void setPaperColor(const QColor &color);

    /** Rubs out what a round eraser covers on its way from a to b. Returns the area that changed, null if none. */
    static QRectF erase(QList<CanvasStroke> *strokes, QPointF a, QPointF b, double radius, bool wholeStrokes = false);
    /** One undo step. */
    void replaceStrokes(const QList<CanvasStroke> &strokes);

    QRectF contentRect() const;
    /** Size in points of the exported page. */
    QSizeF exportPageSize() const;
    bool exportPdf(const QString &path, QString *error) const;

    void paintBackground(QPainter &painter, const QRectF &area) const;
    /** @p pixelsPerPoint decides the resolution PDF pages are rendered at. */
    void paintItem(QPainter &painter, const CanvasItem &item, const QRectF &rect, double pixelsPerPoint) const;

    /** 0 if the file cannot be read or this build has no PDF support. */
    static int pdfPageCount(const QString &path);
    static QSizeF pdfPageSize(const QString &path, int page);

Q_SIGNALS:
    /** Anything but a stroke added on top. */
    void changed();
    /** The last stroke is new; views can paint it over what they have. */
    void strokeAppended();
    void backgroundSaved(CanvasDocument::SaveResult result, const QString &error);

private:
    void push(const std::function<void()> &redo, const std::function<void()> &undo);
    void replaceElements(const QList<int> &strokes, const QList<CanvasStroke> &newStrokes, const QList<int> &items, const QList<CanvasItem> &newItems);
    void appendItem(const CanvasItem &item);
    void changeTexts(const QList<int> &items, const std::function<void(CanvasItem &)> &change);
    QRectF exportRect() const;
    QImage pdfImage(const CanvasItem &item, double pixelsPerPoint) const;
    struct Job;
    CanvasNote note() const;
    void startJob(const QString &path, bool draft);
    void takeJob();
    bool read(const QString &path, QByteArray *data, QString *error);

    QList<CanvasStroke> m_strokes;
    QList<CanvasItem> m_items;
    QString m_title;
    QString m_background;
    QColor m_paper = Qt::white;
    QString m_defaultBackground;
    QColor m_defaultPaper = Qt::white;
    QJsonObject m_raw; ///< the file as read, without strokes and items
    QList<std::pair<int, QJsonValue>> m_otherStrokes; ///< entries this version cannot show, with their place
    QList<std::pair<int, QJsonValue>> m_otherItems;
    std::optional<CanvasItem> m_openText;
    int m_openIndex = -1;
    qint64 m_revision = 0; ///< counts every change, undoing too
    qint64 m_savedRevision = 0;
    std::optional<CanvasItem> m_savedText; ///< the open text as last written
    std::unique_ptr<Job> m_job;
    QString m_path; ///< absolute path of the file last loaded or saved
    QByteArray m_diskHash; ///< its content at that moment
    QUndoStack *m_undo;
    mutable QCache<QString, QImage> m_pdfCache; ///< cost in KiB
};

#endif
