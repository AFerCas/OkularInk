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

class QPainter;
class QUndoStack;

struct CanvasStroke {
    QString id;
    QString toolName; ///< as read, so unknown tools survive a save
    Ink::Brush brush;
    QList<Ink::Sample> samples;
    Ink::Lanes lanes;
    QRectF bounds;
    QJsonObject extra; ///< keys this version does not know, written back unchanged
};

struct CanvasItem {
    enum class Type { Image, Pdf, Text, Unknown };
    QString id;
    Type type = Type::Unknown;
    QRectF rect;
    QString path; ///< PDF items
    int page = 0; ///< PDF items, 0-based
    QString data; ///< image items: data URL as stored
    QImage image; ///< image items: decoded
    QString text; ///< text items
    double fontSize = 14; ///< text items, points
    QColor color; ///< text items
    QJsonObject raw; ///< as read; unknown items and keys are written back unchanged
};

/** Model of one *.okink.json note. All coordinates are in points, y down. Every change goes through the undo stack. */
class CanvasDocument : public QObject
{
    Q_OBJECT
public:
    enum class SaveResult { Ok, Conflict, Error };

    static constexpr double ExportMargin = 24.0;
    static constexpr double MaxPageSide = 14400.0;

    explicit CanvasDocument(QObject *parent = nullptr);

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
    bool blackPaper() const
    {
        return m_blackPaper;
    }
    QColor paperColor() const
    {
        return m_blackPaper ? Qt::black : Qt::white;
    }
    /** What a new note, or an empty one that says nothing about its paper, looks like. */
    void setDefaultPaper(const QString &background, bool black);
    /** The colour as it looks on this paper: dark ink turns light on black, the stored colour stays. */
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
     * Atomic write. Without @p overwrite, returns Conflict (and writes nothing) if the file changed on disk
     * since it was loaded or saved, or if @p path is another file that already exists.
     */
    SaveResult save(const QString &path, bool overwrite, QString *error);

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
    /** Ink and text; pictures are left alone. */
    void recolorElements(const QList<int> &strokes, const QList<int> &items, const QColor &color);
    /** Pen width of ink, font size of text. */
    void thickenElements(const QList<int> &strokes, const QList<int> &items, double factor);

    /** The clipboard form, readable by any note. */
    QByteArray copyElements(QList<int> strokes, QList<int> items) const;
    /** Appends the copies, centred on @p centre, with new ids. False if @p data is no such copy. */
    bool pasteElements(const QByteArray &data, QPointF centre, QList<int> *strokes, QList<int> *items);
    static QRectF copiedRect(const QByteArray &data);

    void addText(const QString &text, double fontSize, const QColor &color, const QRectF &rect);
    void setText(int index, const QString &text, double fontSize, const QColor &color);
    void setTextWidth(int index, double width);
    /** The font text is laid out with, before it is scaled to its size. */
    static QFont layoutFont();
    static double textHeight(const QString &text, double fontSize, double width);

    /** Moves everything whose middle is below @p y. */
    void elementsBelow(double y, QList<int> *strokes, QList<int> *items) const;

    /** The stroke or, below the ink, the item at a point. False if there is none. */
    bool elementAt(QPointF pos, double tolerance, int *stroke, int *item) const;
    QRectF boundsOf(const QList<int> &strokes, const QList<int> &items) const;
    void setBackground(const QString &background);
    void setBlackPaper(bool black);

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

private:
    void push(const std::function<void()> &redo, const std::function<void()> &undo);
    void replaceElements(const QList<int> &strokes, const QList<CanvasStroke> &newStrokes, const QList<int> &items, const QList<CanvasItem> &newItems);
    void appendItem(const CanvasItem &item);
    QRectF exportRect() const;
    QImage pdfImage(const CanvasItem &item, double pixelsPerPoint) const;
    QString resolvedPath(const QString &path) const;
    QByteArray toJson() const;
    QJsonObject itemToJson(const CanvasItem &item) const;

    QList<CanvasStroke> m_strokes;
    QList<CanvasItem> m_items;
    QString m_title;
    QString m_background;
    bool m_blackPaper = false;
    QString m_defaultBackground;
    bool m_defaultBlack = false;
    QJsonObject m_extra; ///< keys of the file this version does not know
    QString m_path; ///< absolute path of the file last loaded or saved
    QByteArray m_diskHash; ///< its content at that moment
    QUndoStack *m_undo;
    mutable QCache<QString, QImage> m_pdfCache; ///< cost in KiB
};

#endif
