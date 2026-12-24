/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"
#include "canvaspartfactory.h"
#include "canvasview.h"

#include <KParts/ReadWritePart>

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QSignalSpy>
#include <QTabletEvent>
#include <QTest>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextLayout>
#include <QPainter>
#include <QStyleHints>
#include <QUndoStack>

#include <memory>

class CanvasTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void roundTrip();
    void unknownKeys();
    void undoRedo();
    void conflict();
    void exportPageSize();
    void eraser();
    void blackPaper();
    void scale();
    void recolorAndThicken();
    void copyAndPaste();
    void text();
    void insertSpace();
    void shape();
    void wholeStrokes();
    void newPaper();
    void viewSelection();
    void viewTyping();
    void viewShape();
    void viewTouch();
    void viewPenButton();
    void autosave();

private:
    static void drag(QWidget *widget, const QList<QPoint> &points, bool release = true)
    {
        QTest::mousePress(widget, Qt::LeftButton, {}, points.first());
        for (const QPoint &point : points) {
            QTest::mouseMove(widget, point);
        }
        if (release) {
            QTest::mouseRelease(widget, Qt::LeftButton, {}, points.last());
        }
    }
    static QList<Ink::Sample> line(double y)
    {
        return {Ink::Sample {QPointF(10, y), 0.5}, Ink::Sample {QPointF(110, y), 0.8}};
    }
    static QByteArray readAll(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static bool writeAll(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    }
};

void CanvasTest::roundTrip()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.okink.json"));
    QString error;

    CanvasDocument first;
    first.addStroke(Ink::defaultBrush(Ink::Tool::Fountain), line(20));
    QImage image(4, 2, QImage::Format_ARGB32);
    image.fill(Qt::red);
    first.addImage(image, QRectF(5, 6, 40, 20));
    first.setBackground(QStringLiteral("grid"));
    QCOMPARE(first.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(first.undoStack()->isClean());

    CanvasDocument second;
    QVERIFY2(second.load(path, &error), qPrintable(error));
    QCOMPARE(second.background(), QStringLiteral("grid"));
    QCOMPARE(second.title(), QStringLiteral("a"));
    QCOMPARE(second.strokes().size(), 1);
    QVERIFY(second.strokes().at(0).brush.tool == Ink::Tool::Fountain);
    QCOMPARE(second.strokes().at(0).samples.size(), 2);
    QCOMPARE(second.strokes().at(0).samples.at(1).pos, QPointF(110, 20));
    QCOMPARE(second.strokes().at(0).samples.at(1).pressure, 0.8);
    QCOMPARE(second.items().size(), 1);
    QCOMPARE(second.items().at(0).rect, QRectF(5, 6, 40, 20));
    QCOMPARE(second.items().at(0).image.size(), QSize(4, 2));
}

void CanvasTest::unknownKeys()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("b.okink.json"));
    QVERIFY(writeAll(path,
                     QByteArray("{\"version\":1,\"title\":\"t\",\"background\":\"dots\",\"future\":true,"
                                "\"strokes\":[{\"id\":\"s\",\"mood\":\"good\",\"tool\":\"pencil\",\"color\":\"#ff0000\",\"opacity\":1,\"size\":2,"
                                "\"points\":[[1,2,0.5],[3,4,0.5]],\"polys\":[[[0,0],[1,1],[2,0]]]}],"
                                "\"items\":[{\"id\":\"u\",\"type\":\"sticker\",\"x\":1,\"y\":1,\"w\":2,\"h\":2,\"extra\":7}]}")));
    CanvasDocument document;
    QString error;
    QVERIFY2(document.load(path, &error), qPrintable(error));
    QCOMPARE(document.strokes().size(), 1);
    QCOMPARE(document.strokes().at(0).brush.color, QColor(Qt::red));

    // items of an unknown type are not lost
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    const QJsonObject root = QJsonDocument::fromJson(readAll(path)).object();
    QCOMPARE(root.value(QLatin1String("items")).toArray().at(0).toObject().value(QLatin1String("extra")).toInt(), 7);
    QVERIFY(root.value(QLatin1String("future")).toBool());
    const QJsonObject stroke = root.value(QLatin1String("strokes")).toArray().at(0).toObject();
    QCOMPARE(stroke.value(QLatin1String("mood")).toString(), QStringLiteral("good"));
    QVERIFY(!stroke.contains(QLatin1String("polys"))); // computed from the points by the companion app
}

void CanvasTest::undoRedo()
{
    CanvasDocument document;
    const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    document.addStroke(brush, line(10));
    document.addStroke(brush, line(50));
    document.moveElements({0}, {}, QPointF(5, 0));
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(15, 10));

    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(10, 10));
    document.undoStack()->undo();
    document.undoStack()->undo();
    QVERIFY(document.isEmpty());
    QVERIFY(document.undoStack()->isClean());
    document.undoStack()->redo();
    document.undoStack()->redo();
    QCOMPARE(document.strokes().size(), 2);
}

void CanvasTest::conflict()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("c.okink.json"));
    QString error;
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(10));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);

    QVERIFY(writeAll(path, QByteArray("changed elsewhere")));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(30));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Conflict);
    QCOMPARE(readAll(path), QByteArray("changed elsewhere"));
    QVERIFY(!document.undoStack()->isClean());
    QCOMPARE(document.save(path, true, &error), CanvasDocument::SaveResult::Ok);

    // another document must not silently replace the file either
    CanvasDocument other;
    QCOMPARE(other.save(path, false, &error), CanvasDocument::SaveResult::Conflict);
}

void CanvasTest::exportPageSize()
{
    CanvasDocument document;
    QImage image(2, 2, QImage::Format_ARGB32);
    image.fill(Qt::blue);
    document.addImage(image, QRectF(100, 100, 200, 100));
    QCOMPARE(document.exportPageSize(), QSizeF(248, 148));

    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("d.pdf"));
    QString error;
    QVERIFY2(document.exportPdf(path, &error), qPrintable(error));
    QVERIFY(readAll(path).startsWith("%PDF"));

    document.addImage(image, QRectF(100, 100, 30000, 100));
    QCOMPARE(document.exportPageSize().width(), CanvasDocument::MaxPageSide);
}

void CanvasTest::eraser()
{
    CanvasDocument document;
    const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    document.addStroke(brush, line(10));
    document.addStroke(brush, line(50));
    document.addStroke(brush, line(90));

    // across the middle of the first two lines, in two moves
    QList<CanvasStroke> strokes = document.strokes();
    const QString id = strokes.at(0).id;
    QVERIFY(CanvasDocument::erase(&strokes, QPointF(60, 0), QPointF(60, 30), 3).contains(QPointF(60, 10)));
    QVERIFY(!CanvasDocument::erase(&strokes, QPointF(60, 30), QPointF(60, 60), 3).isNull());
    QVERIFY(CanvasDocument::erase(&strokes, QPointF(200, 0), QPointF(200, 60), 3).isNull());
    QCOMPARE(document.strokes().size(), 3); // so far only the copy
    document.replaceStrokes(strokes);

    QCOMPARE(document.strokes().size(), 5);
    QCOMPARE(document.strokes().at(0).id, id);
    QVERIFY(document.strokes().at(1).id != id);
    QCOMPARE(document.strokes().at(0).samples.first().pos, QPointF(10, 10));
    // the bounds include a margin of half a lane
    QVERIFY(document.strokes().at(0).bounds.right() <= 57.5);
    QVERIFY(document.strokes().at(1).bounds.left() >= 62.5);
    QCOMPARE(document.strokes().at(4).samples.size(), 2); // the third line is untouched

    document.undoStack()->undo(); // one step brings everything back
    QCOMPARE(document.strokes().size(), 3);
    QCOMPARE(document.strokes().at(1).samples.at(1).pos, QPointF(110, 50));
    document.undoStack()->redo();
    QCOMPARE(document.strokes().size(), 5);
}

void CanvasTest::blackPaper()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.okink.json"));
    QString error;
    CanvasDocument document;
    Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    brush.color = QColor(0x11, 0x11, 0x11);
    document.addStroke(brush, line(20));
    QCOMPARE(document.onPaper(brush).color.name(), QStringLiteral("#111111"));

    document.setBlackPaper(true);
    QVERIFY(document.onPaper(brush).color.lightnessF() > 0.9);
    QCOMPARE(document.strokes().at(0).brush.color.name(), QStringLiteral("#111111")); // the ink itself is not changed
    brush.color = Qt::yellow;
    QCOMPARE(document.onPaper(brush).color.name(), QStringLiteral("#ffff00"));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);

    CanvasDocument second;
    QVERIFY2(second.load(path, &error), qPrintable(error));
    QVERIFY(second.blackPaper());
    document.undoStack()->undo();
    QVERIFY(!document.blackPaper());
    QCOMPARE(document.strokes().size(), 1);
    second.clear();
    QVERIFY(!second.blackPaper());
}

void CanvasTest::scale()
{
    CanvasDocument document;
    const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    document.addStroke(brush, line(10));
    document.addStroke(brush, line(50));
    document.addText(QStringLiteral("word"), 10, Qt::black, QRectF(20, 60, 100, 10));
    const double height = document.items().at(0).rect.height();
    document.scaleElements({1}, {0}, QPointF(10, 50), 2);
    QCOMPARE(document.strokes().at(0).samples.at(1).pos, QPointF(110, 10));
    QCOMPARE(document.strokes().at(1).samples.at(1).pos, QPointF(210, 50));
    QCOMPARE(document.strokes().at(1).brush.size, 2 * brush.size);
    QVERIFY(document.strokes().at(1).lanes.penWidth > document.strokes().at(0).lanes.penWidth);
    QCOMPARE(document.items().at(0).rect, QRectF(30, 70, 200, 2 * height));
    QCOMPARE(document.items().at(0).fontSize, 20.0);
    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(1).samples.at(1).pos, QPointF(110, 50));
    QCOMPARE(document.items().at(0).fontSize, 10.0);
    document.undoStack()->redo();
    QCOMPARE(document.strokes().at(1).brush.size, 2 * brush.size);
}

void CanvasTest::recolorAndThicken()
{
    CanvasDocument document;
    const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    document.addStroke(brush, line(10));
    document.addText(QStringLiteral("word"), 10, Qt::black, QRectF(20, 60, 100, 10));
    const int steps = document.undoStack()->index();
    document.recolorElements({0}, {0}, Qt::red);
    document.recolorElements({0}, {0}, Qt::red); // nothing to do
    QCOMPARE(document.undoStack()->index(), steps + 1);
    QCOMPARE(document.strokes().at(0).brush.color, QColor(Qt::red));
    QCOMPARE(document.items().at(0).color, QColor(Qt::red));
    document.thickenElements({0}, {0}, 2);
    QCOMPARE(document.strokes().at(0).brush.size, 2 * brush.size);
    QCOMPARE(document.items().at(0).fontSize, 20.0);
    QCOMPARE(document.items().at(0).rect.width(), 100.0);
    document.undoStack()->undo();
    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(0).brush.color, brush.color);
    QCOMPARE(document.strokes().at(0).brush.size, brush.size);
    document.undoStack()->redo();
    QCOMPARE(document.strokes().at(0).brush.color, QColor(Qt::red));
}

void CanvasTest::copyAndPaste()
{
    CanvasDocument first;
    first.addStroke(Ink::defaultBrush(Ink::Tool::Pencil), line(10));
    first.addStroke(Ink::defaultBrush(Ink::Tool::Marker), line(50));
    first.addText(QStringLiteral("a\nb"), 12, Qt::blue, QRectF(0, 100, 80, 10));
    const QByteArray data = first.copyElements({1}, {0});

    CanvasDocument second;
    second.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(0));
    QList<int> strokes;
    QList<int> items;
    QVERIFY(!second.pasteElements("no note", QPointF(), &strokes, &items));
    QVERIFY(second.pasteElements(data, QPointF(500, 500), &strokes, &items));
    QCOMPARE(strokes, QList<int> {1});
    QCOMPARE(items, QList<int> {0});
    QVERIFY(second.strokes().at(1).brush.tool == Ink::Tool::Marker);
    QVERIFY(second.strokes().at(1).id != first.strokes().at(1).id);
    QCOMPARE(second.items().at(0).text, QStringLiteral("a\nb"));
    const QPointF centre = second.boundsOf(strokes, items).center();
    QVERIFY(QLineF(centre, QPointF(500, 500)).length() < 0.01);
    second.undoStack()->undo(); // one step
    QCOMPARE(second.strokes().size(), 1);
    QCOMPARE(second.items().size(), 0);
    second.undoStack()->redo();
    QCOMPARE(second.strokes().size(), 2);
    QCOMPARE(second.items().size(), 1);
}

void CanvasTest::text()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("t.okink.json"));
    QString error;
    CanvasDocument document;
    document.addText(QStringLiteral("Grüße, two words"), 14, QColor(0x11, 0x11, 0x11), QRectF(5, 6, 200, 0));
    const double oneLine = document.items().at(0).rect.height();
    QVERIFY(oneLine > 14 && oneLine < 28);
    document.setTextWidth(0, 60);
    QVERIFY(document.items().at(0).rect.height() > 1.9 * oneLine); // wraps
    document.setText(0, QStringLiteral("new\nlines"), 20, Qt::red);
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);

    CanvasDocument second;
    QVERIFY2(second.load(path, &error), qPrintable(error));
    QCOMPARE(second.items().size(), 1);
    QVERIFY(second.items().at(0).type == CanvasItem::Type::Text);
    QCOMPARE(second.items().at(0).text, QStringLiteral("new\nlines"));
    QCOMPARE(second.items().at(0).fontSize, 20.0);
    QCOMPARE(second.items().at(0).color, QColor(Qt::red));
    QVERIFY(std::abs(second.items().at(0).rect.height() - document.items().at(0).rect.height()) < 0.01);
    QVERIFY(second.exportPdf(dir.filePath(QStringLiteral("t.pdf")), &error));

    document.undoStack()->undo();
    QCOMPARE(document.items().at(0).text, QStringLiteral("Grüße, two words"));
    document.undoStack()->undo();
    QCOMPARE(document.items().at(0).rect.width(), 200.0);
    document.undoStack()->redo();
    QCOMPARE(document.items().at(0).rect.width(), 60.0);

    // black text shows on black paper
    document.setBlackPaper(true);
    QImage image(200, 100, QImage::Format_RGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    document.paintItem(painter, document.items().at(0), QRectF(0, 0, 200, 100), 1);
    painter.end();
    int brightest = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            brightest = std::max(brightest, qGray(image.pixel(x, y)));
        }
    }
    QVERIFY(brightest > 150);
}

void CanvasTest::insertSpace()
{
    CanvasDocument document;
    const Ink::Brush brush = Ink::defaultBrush(Ink::Tool::Ballpoint);
    document.addStroke(brush, line(10));
    document.addStroke(brush, line(50));
    document.addText(QStringLiteral("x"), 10, Qt::black, QRectF(0, 60, 50, 10));
    QList<int> strokes;
    QList<int> items;
    document.elementsBelow(30, &strokes, &items);
    QCOMPARE(strokes, QList<int> {1});
    QCOMPARE(items, QList<int> {0});
    const QRectF bounds = document.strokes().at(1).bounds;
    document.moveElements(strokes, items, QPointF(0, 40));
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(10, 10));
    QCOMPARE(document.strokes().at(1).samples.at(0).pos, QPointF(10, 90));
    QCOMPARE(document.strokes().at(1).bounds, bounds.translated(0, 40));
    QCOMPARE(document.items().at(0).rect.top(), 100.0);
    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(1).samples.at(0).pos, QPointF(10, 50));
    document.undoStack()->redo();
    QCOMPARE(document.items().at(0).rect.top(), 100.0);
}

void CanvasTest::shape()
{
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(10));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Fountain), line(50));
    document.shapeLastStroke({}); // not a shape
    QCOMPARE(document.undoStack()->index(), 2);
    document.shapeLastStroke({line(51), line(52)});
    QCOMPARE(document.strokes().size(), 3);
    QVERIFY(document.strokes().at(2).brush.tool == Ink::Tool::Fountain);
    document.undoStack()->undo(); // the hand-drawn stroke is back
    QCOMPARE(document.strokes().size(), 2);
    QCOMPARE(document.strokes().at(1).samples.at(0).pos, QPointF(10, 50));
    document.undoStack()->redo();
    QCOMPARE(document.strokes().size(), 3);
}

void CanvasTest::wholeStrokes()
{
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(10));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(50));
    QList<CanvasStroke> strokes = document.strokes();
    QVERIFY(!CanvasDocument::erase(&strokes, QPointF(60, 0), QPointF(60, 20), 3, true).isNull());
    QCOMPARE(strokes.size(), 1);
    QCOMPARE(strokes.at(0).samples.at(0).pos, QPointF(10, 50));
}

void CanvasTest::newPaper()
{
    QTemporaryDir dir;
    QString error;
    CanvasDocument document;
    document.setDefaultPaper(QStringLiteral("grid"), true);
    QVERIFY(document.blackPaper()); // empty and new
    QVERIFY(document.undoStack()->isClean());
    // a note that says what it looks like keeps that
    const QString old = dir.filePath(QStringLiteral("old.okink.json"));
    QVERIFY(writeAll(old, "{\"version\":1,\"background\":\"plain\",\"strokes\":[],\"items\":[]}"));
    QVERIFY(document.load(old, &error));
    QCOMPARE(document.background(), QStringLiteral("plain"));
    QVERIFY(!document.blackPaper());
    const QString fresh = dir.filePath(QStringLiteral("new.okink.json"));
    QVERIFY(writeAll(fresh, "{\"version\":1,\"strokes\":[],\"items\":[]}"));
    QVERIFY(document.load(fresh, &error));
    QCOMPARE(document.background(), QStringLiteral("grid"));
    QVERIFY(document.undoStack()->isClean());
}

void CanvasTest::viewSelection()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval()); // the view ignores a click just after it appeared
    view.setMode(CanvasView::Mode::Pen);
    drag(&view, {{200, 200}, {260, 230}, {300, 200}});
    drag(&view, {{200, 400}, {260, 430}, {300, 400}});
    QCOMPARE(document.strokes().size(), 2);
    const QPointF before = document.strokes().at(0).samples.first().pos;

    view.setMode(CanvasView::Mode::Lasso);
    drag(&view, {{260, 230}}); // a tap on the first stroke
    QVERIFY(view.hasSelection());
    drag(&view, {{250, 215}, {270, 235}, {290, 255}});
    QVERIFY(view.hasSelection()); // stays selected
    const QPointF moved = document.strokes().at(0).samples.first().pos - before;
    QVERIFY(QLineF(moved, QPointF(40, 40) * 0.75).length() < 0.01);
    // around the second stroke: selects that one only
    drag(&view, {{150, 350}, {350, 350}, {350, 480}, {150, 480}, {150, 352}});
    view.duplicateSelection();
    QCOMPARE(document.strokes().size(), 3);
    view.copySelection();
    view.paste();
    QCOMPARE(document.strokes().size(), 4);
    view.deleteSelection();
    QCOMPARE(document.strokes().size(), 3);
    view.selectAll();
    view.recolorSelection(Qt::green);
    QCOMPARE(document.strokes().at(2).brush.color, QColor(Qt::green));
    drag(&view, {{780, 590}}); // empty paper
    QVERIFY(!view.hasSelection());

    // everything below the line
    view.setMode(CanvasView::Mode::Space);
    const double top = document.strokes().at(0).samples.first().pos.y();
    const double below = document.strokes().at(1).samples.first().pos.y();
    drag(&view, {{50, 330}, {60, 380}, {50, 430}});
    QCOMPARE(document.strokes().at(0).samples.first().pos.y(), top);
    QVERIFY(std::abs(document.strokes().at(1).samples.first().pos.y() - below - 75) < 0.01);
    QVERIFY(!view.hasSelection());
}

void CanvasTest::viewTyping()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    view.setMode(CanvasView::Mode::Text);
    drag(&view, {{200, 200}});
    QVERIFY(view.isTyping());
    // wraps while typing as it will on the paper
    QTextEdit *editor = view.findChild<QTextEdit *>();
    const double lineHeight = CanvasDocument::textHeight(QStringLiteral("x"), 14, 240);
    QString words;
    for (int i = 0; i < 60; ++i) {
        words += QString(1 + (i * 7) % 9, QLatin1Char("aeimnrstw"[i % 9])) + QLatin1Char(' ');
        editor->setPlainText(words.trimmed());
        int lines = 0;
        for (QTextBlock block = editor->document()->begin(); block.isValid(); block = block.next()) {
            lines += block.layout()->lineCount();
        }
        QCOMPARE(lines, int(std::lround(CanvasDocument::textHeight(words.trimmed(), 14, 240) / lineHeight)));
    }
    editor->setPlainText(QStringLiteral("hello  \n"));
    drag(&view, {{600, 500}}); // ends the text, begins no other
    QVERIFY(!view.isTyping());
    QCOMPARE(document.items().size(), 1);
    QCOMPARE(document.items().at(0).text, QStringLiteral("hello"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    drag(&view, {{210, 200}});
    QVERIFY(view.isTyping());
    QCOMPARE(view.findChild<QTextEdit *>()->toPlainText(), QStringLiteral("hello"));
    view.findChild<QTextEdit *>()->clear();
    view.finishInteraction();
    QCOMPARE(document.items().size(), 0); // an emptied text is gone
    document.undoStack()->undo();
    QCOMPARE(document.items().size(), 1);
    // opened and left without typing
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    const int steps = document.undoStack()->index();
    drag(&view, {{600, 500}});
    view.finishInteraction();
    QCOMPARE(document.undoStack()->index(), steps);
}

void CanvasTest::viewShape()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    QList<QPoint> points;
    for (int i = 0; i <= 40; ++i) {
        points.append(QPoint(100 + 5 * i, 200 + (i % 3)));
    }
    drag(&view, points); // lifted at once
    QCOMPARE(document.undoStack()->index(), 1);
    drag(&view, points, false);
    QTest::qWait(700);
    QTest::mouseRelease(&view, Qt::LeftButton, {}, points.last());
    QCOMPARE(document.strokes().size(), 2);
    QCOMPARE(document.undoStack()->index(), 3);
    const QList<Ink::Sample> clean = document.strokes().at(1).samples;
    const QLineF ideal(clean.first().pos, clean.last().pos);
    for (const Ink::Sample &sample : clean) {
        const QLineF to(ideal.p1(), sample.pos);
        QVERIFY(std::abs(ideal.dx() * to.dy() - ideal.dy() * to.dx()) / ideal.length() < 0.01);
    }
    document.undoStack()->undo();
    QCOMPARE(document.strokes().size(), 2);
    QVERIFY(document.strokes().at(1).samples.size() > 20); // as drawn
}

void CanvasTest::viewTouch()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    drag(&view, {{400, 300}, {440, 330}});
    const QPointF before = document.strokes().at(0).samples.first().pos;
    std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    QTest::touchEvent(&view, device.get()).press(0, QPoint(300, 200)).press(1, QPoint(400, 200));
    for (int i = 1; i <= 20; ++i) {
        QTest::qWait(8);
        QTest::touchEvent(&view, device.get()).move(0, QPoint(300, 200 + 10 * i)).move(1, QPoint(400, 200 + 10 * i));
    }
    QTest::touchEvent(&view, device.get()).release(0, QPoint(300, 400)).release(1, QPoint(400, 400));
    QTest::qWait(2000); // runs out
    drag(&view, {{400, 300}, {440, 330}});
    QCOMPARE(document.strokes().size(), 2); // fingers do not draw
    const QPointF moved = before - document.strokes().at(1).samples.first().pos;
    QVERIFY(std::abs(moved.x()) < 1);
    QVERIFY2(moved.y() > 155 && moved.y() < 600, qPrintable(QString::number(moved.y())));
    QTest::qWait(300);
    drag(&view, {{400, 300}, {440, 330}});
    QCOMPARE(document.strokes().at(2).samples.first().pos, document.strokes().at(1).samples.first().pos); // it stands still
}

void CanvasTest::viewPenButton()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    QSignalSpy menu(&view, &CanvasView::contextMenuRequested);
    const QPointingDevice pen(QStringLiteral("pen"), 7, QInputDevice::DeviceType::Stylus, QPointingDevice::PointerType::Pen, QInputDevice::Capability::Position | QInputDevice::Capability::Pressure, 1, 2);
    const auto send = [&view, &pen](QEvent::Type type, QPointF pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
        QTabletEvent event(type, &pen, pos, view.mapToGlobal(pos), 0.7, 0, 0, 0, 0, 0, Qt::NoModifier, button, buttons);
        QCoreApplication::sendEvent(&view, &event);
    };
    send(QEvent::TabletPress, QPointF(300, 300), Qt::LeftButton, Qt::LeftButton);
    for (int i = 0; i < 20; ++i) {
        send(QEvent::TabletMove, QPointF(300 + 5 * i, 300 + i % 4), Qt::NoButton, Qt::LeftButton);
    }
    send(QEvent::TabletRelease, QPointF(395, 303), Qt::LeftButton, Qt::NoButton);
    QCOMPARE(document.strokes().size(), 1);
    view.setMode(CanvasView::Mode::Lasso);
    send(QEvent::TabletPress, QPointF(350, 301), Qt::RightButton, Qt::RightButton);
    send(QEvent::TabletRelease, QPointF(350, 301), Qt::RightButton, Qt::NoButton);
    QTRY_COMPARE(menu.count(), 1);
    QVERIFY(view.hasSelection()); // what lies under the pen
    QCOMPARE(document.strokes().size(), 1);
}

void CanvasTest::autosave()
{
    QStandardPaths::setTestModeEnabled(true);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("auto.okink.json"));
    QVERIFY(writeAll(path, "{\"version\":1,\"background\":\"plain\",\"strokes\":[],\"items\":[]}"));
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    QVERIFY(part->openUrl(QUrl::fromLocalFile(path)));
    CanvasDocument *document = part->findChild<CanvasDocument *>();
    QVERIFY(document);
    document->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(10));
    QVERIFY(part->isModified());
    QTRY_VERIFY_WITH_TIMEOUT(!part->isModified(), 8000);
    QVERIFY(readAll(path).contains("ballpoint"));
    // closing saves too, without asking
    document->addStroke(Ink::defaultBrush(Ink::Tool::Marker), line(30));
    QVERIFY(part->queryClose());
    QVERIFY(readAll(path).contains("marker"));
    // never over somebody else's version
    QVERIFY(writeAll(path, "changed elsewhere"));
    document->addStroke(Ink::defaultBrush(Ink::Tool::Pencil), line(50));
    QTest::qWait(5000);
    QVERIFY(part->isModified());
    QCOMPARE(readAll(path), QByteArray("changed elsewhere"));
}

QTEST_MAIN(CanvasTest)
#include "canvastest.moc"
