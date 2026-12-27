/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"
#include "canvaspartfactory.h"
#include "canvasview.h"
#include "notedraft.h"

#include <KParts/ReadWritePart>

#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QStandardPaths>
#include <QTextDocument>
#include <QToolButton>
#include <QSignalSpy>
#include <QTabletEvent>
#include <QTest>
#include <QTextBlock>
#include <QTextEdit>
#include <QTextLayout>
#include <QPainter>
#include <QStyleHints>
#include <QUndoStack>

#include <cmath>
#include <memory>

class CanvasTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true); // settings and drafts
    }
    void roundTrip();
    void unknownKeys();
    void undoRedo();
    void conflict();
    void exportPageSize();
    void eraser();
    void blackPaper();
    void grayPaper();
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
    void rotate();
    void bullets();
    void viewRotate();
    void viewBullets();
    void viewBar();
    void exportLooks();
    void keepsWhatItDoesNotKnow();
    void versions();
    void unreadableFile();
    void missingFile();
    void changedDuringSave();
    void saveElsewhere();
    void autosaveOpenText();
    void textWidthWhileTyping();
    void textWidthSelected();
    void autosaveWithoutPause();
    void autosaveRetries();
    void drafts();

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
    // outlines the companion app computed from the points: only right as long as the points are the same
    QVERIFY(stroke.contains(QLatin1String("polys")));
    document.moveElements({0}, {}, QPointF(1, 1));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(!QJsonDocument::fromJson(readAll(path)).object().value(QLatin1String("strokes")).toArray().at(0).toObject().contains(QLatin1String("polys")));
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

void CanvasTest::grayPaper()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("a.okink.json"));
    QString error;
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    document.setPaperColor(QColor(0x1e, 0x1e, 0x1e));
    QVERIFY(document.darkPaper());
    QVERIFY(document.onPaper(QColor(0x11, 0x11, 0x11)).lightnessF() > 0.9);
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(readAll(path).contains("\"paper\":\"#1e1e1e\""));
    CanvasDocument second;
    QVERIFY2(second.load(path, &error), qPrintable(error));
    QCOMPARE(second.paperColor(), QColor(0x1e, 0x1e, 0x1e));
    second.setPaperColor(Qt::white);
    QCOMPARE(second.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(!readAll(path).contains("\"paper\""));
    second.undoStack()->undo();
    QCOMPARE(second.paperColor(), QColor(0x1e, 0x1e, 0x1e));
    second.undoStack()->redo();
    QCOMPARE(second.paperColor(), QColor(Qt::white));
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

    document.setPaperColor(Qt::black);
    QVERIFY(document.onPaper(brush).color.lightnessF() > 0.9);
    QCOMPARE(document.strokes().at(0).brush.color.name(), QStringLiteral("#111111")); // the ink itself is not changed
    brush.color = Qt::yellow;
    QCOMPARE(document.onPaper(brush).color.name(), QStringLiteral("#ffff00"));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);

    CanvasDocument second;
    QVERIFY2(second.load(path, &error), qPrintable(error));
    QVERIFY(second.darkPaper());
    document.undoStack()->undo();
    QVERIFY(!document.darkPaper());
    QCOMPARE(document.strokes().size(), 1);
    second.clear();
    QVERIFY(!second.darkPaper());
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
    document.setPaperColor(Qt::black);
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
    document.setDefaultPaper(QStringLiteral("grid"), Qt::black);
    QVERIFY(document.darkPaper()); // empty and new
    QVERIFY(document.undoStack()->isClean());
    // a note that says what it looks like keeps that
    const QString old = dir.filePath(QStringLiteral("old.okink.json"));
    QVERIFY(writeAll(old, "{\"version\":1,\"background\":\"plain\",\"strokes\":[],\"items\":[]}"));
    QVERIFY(document.load(old, &error));
    QCOMPARE(document.background(), QStringLiteral("plain"));
    QVERIFY(!document.darkPaper());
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
    const double width = 420; // there is room for a wide one
    const double lineHeight = CanvasDocument::textHeight(QStringLiteral("x"), 14, width);
    QString words;
    for (int i = 0; i < 60; ++i) {
        words += QString(1 + (i * 7) % 9, QLatin1Char("aeimnrstw"[i % 9])) + QLatin1Char(' ');
        editor->setPlainText(words.trimmed());
        int lines = 0;
        for (QTextBlock block = editor->document()->begin(); block.isValid(); block = block.next()) {
            lines += block.layout()->lineCount();
        }
        QCOMPARE(lines, int(std::lround(CanvasDocument::textHeight(words.trimmed(), 14, width) / lineHeight)));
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

static QJsonObject readNote(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

static const QByteArray EmptyNote = R"({"version":1,"background":"plain","strokes":[],"items":[]})";

void CanvasTest::rotate()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("r.okink.json"));
    QString error;
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Fountain), line(20)); // 10 to 110
    document.addText(QStringLiteral("word"), 14, Qt::black, QRectF(100, 100, 60, 10));
    const QRectF before = document.items().at(0).rect;
    const QPointF centre(60, 20);
    document.rotateElements({0}, {0}, centre, 90);
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(60, -30));
    QCOMPARE(document.strokes().at(0).samples.at(1).pos, QPointF(60, 70));
    QCOMPARE(document.strokes().at(0).brush.nibTurn, 90.0);
    QCOMPARE(document.items().at(0).angle, 90.0);
    QCOMPARE(document.items().at(0).rect.size(), before.size());
    const QPointF middle = before.center() - centre;
    QVERIFY(QLineF(document.items().at(0).rect.center(), centre + QPointF(-middle.y(), middle.x())).length() < 0.01);
    QVERIFY(std::abs(document.items().at(0).bounds().width() - before.height()) < 0.01);

    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    CanvasDocument again;
    QVERIFY(again.load(path, &error));
    QCOMPARE(again.strokes().at(0).brush.nibTurn, 90.0);
    QCOMPARE(again.items().at(0).angle, 90.0);

    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(0).samples.at(1).pos, QPointF(110, 20));
    QCOMPARE(document.strokes().at(0).brush.nibTurn, 0.0);
    QCOMPARE(document.items().at(0).rect, before);
    QCOMPARE(document.items().at(0).angle, 0.0);
    document.undoStack()->redo();
    QCOMPARE(document.items().at(0).angle, 90.0);
    // all the way round is as before
    document.rotateElements({0}, {0}, centre, 270);
    QVERIFY(std::abs(document.items().at(0).angle) < 0.001);
}

void CanvasTest::bullets()
{
    const QString plain = QStringLiteral("some words that need more than one line in here");
    const double width = 120;
    QVERIFY(CanvasDocument::textHeight(CanvasDocument::bullet() + plain, 14, width) >= CanvasDocument::textHeight(plain, 14, width));
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("b.okink.json"));
    QString error;
    CanvasDocument document;
    document.addText(plain, 14, Qt::black, QRectF(0, 0, width, 10));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(!readNote(path).value(QLatin1String("items")).toArray().at(0).toObject().contains(QLatin1String("bold")));
    const double height = document.items().at(0).rect.height();
    document.setBold({0}, true);
    QVERIFY(document.items().at(0).bold);
    QVERIFY(document.items().at(0).rect.height() >= height);
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    CanvasDocument again;
    QVERIFY(again.load(path, &error));
    QVERIFY(again.items().at(0).bold);
    QCOMPARE(again.items().at(0).rect.height(), document.items().at(0).rect.height());
    document.undoStack()->undo();
    QVERIFY(!document.items().at(0).bold);
    document.undoStack()->redo();
    QVERIFY(document.items().at(0).bold);
}

static void settle()
{
    // the view ignores a click just after it appeared
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
}

/** From the paper to the widget, at 100 %. */
static QPointF onScreen(const CanvasView &view, QPointF at)
{
    const QPointF centre(view.width() / 2.0, view.height() / 2.0);
    return centre + (at - view.insertRect(QSizeF(1, 1)).center()) * (96.0 / 72.0);
}

void CanvasTest::viewRotate()
{
    CanvasDocument document;
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), {Ink::Sample {QPointF(150, 200), 0.5}, Ink::Sample {QPointF(250, 200), 0.5}});
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    settle();
    view.setMode(CanvasView::Mode::Lasso);
    view.selectAll();
    QVERIFY(view.hasSelection());
    // the handle is above the middle of the frame
    const QPointF middle = onScreen(view, QPointF(200, 200));
    QPoint handle;
    for (int y = 0; y < 60 && handle.isNull(); ++y) {
        const QPoint at = middle.toPoint() - QPoint(0, y);
        QMouseEvent hover(QEvent::MouseMove, QPointF(at), view.mapToGlobal(QPointF(at)), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&view, &hover);
        if (view.cursor().shape() == Qt::PointingHandCursor) {
            handle = at - QPoint(0, 4);
        }
    }
    QVERIFY(!handle.isNull());
    const double radius = middle.y() - handle.y();
    const auto around = [&](double degrees) {
        const double a = degrees * 3.14159265358979 / 180;
        return (middle + radius * 4 * QPointF(std::sin(a), -std::cos(a))).toPoint();
    };
    drag(&view, {handle, around(20), around(60), around(88.6)});
    QCOMPARE(document.undoStack()->count(), 2);
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(200, 150)); // exactly 90 degrees
    QVERIFY(view.hasSelection());
    document.undoStack()->undo();
    QCOMPARE(document.strokes().at(0).samples.at(0).pos, QPointF(150, 200));
}

void CanvasTest::viewBullets()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    settle();
    view.setMode(CanvasView::Mode::Text);
    view.setTextStyle(14, Qt::black, true);
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(100, 100));
    QTextEdit *editor = view.findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("- "));
    QTRY_COMPARE(editor->toPlainText(), CanvasDocument::bullet());
    editor->undo();
    QCOMPARE(editor->toPlainText(), QStringLiteral("- "));
    editor->redo();
    QCOMPARE(editor->toPlainText(), CanvasDocument::bullet());
    editor->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor, QStringLiteral("first point with many words, really a lot more words than would ever fit into one line of this box"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::keyClicks(editor, QStringLiteral("two"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::keyClick(editor, Qt::Key_Return); // on an empty bullet
    QTest::keyClicks(editor, QStringLiteral("after"));
    const QString wanted = QStringLiteral("%1first point with many words, really a lot more words than would ever fit into one line of this box\n%1two\nafter").arg(CanvasDocument::bullet());
    QCOMPARE(editor->toPlainText(), wanted);
    QCoreApplication::processEvents();

    // the lines break where they will on the paper
    QList<int> lines;
    for (QTextBlock block = editor->document()->begin(); block.isValid(); block = block.next()) {
        lines.append(block.layout()->lineCount());
    }
    QVERIFY(lines.at(0) > 1);
    const double editorHeight = editor->document()->size().height() / (96.0 / 72.0);
    QTest::keyClick(editor, Qt::Key_Escape);
    QCOMPARE(document.items().size(), 1);
    QCOMPARE(document.items().at(0).text, wanted);
    QVERIFY(document.items().at(0).bold);
    QCOMPARE(document.undoStack()->count(), 1);
    QVERIFY2(std::abs(document.items().at(0).rect.height() - editorHeight) < 5, qPrintable(QStringLiteral("%1 %2").arg(document.items().at(0).rect.height()).arg(editorHeight)));
}

void CanvasTest::viewBar()
{
    CanvasDocument document;
    // the selection, and something written directly above it
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), {Ink::Sample {QPointF(200, 200), 0.5}, Ink::Sample {QPointF(300, 220), 0.5}});
    for (int y = 120; y < 185; y += 8) {
        document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), {Ink::Sample {QPointF(20, y), 0.5}, Ink::Sample {QPointF(580, y), 0.5}});
    }
    CanvasView view(&document);
    view.resize(800, 600);
    QWidget *bar = new QWidget;
    bar->setMinimumSize(300, 30);
    view.setSelectionBar(bar);
    view.show();
    settle();
    view.setMode(CanvasView::Mode::Lasso);
    const double scale = 96.0 / 72.0;
    const QPoint on = onScreen(view, QPointF(250, 210)).toPoint();
    QTest::mouseClick(&view, Qt::LeftButton, {}, on);
    QVERIFY(view.hasSelection());
    QTRY_VERIFY(bar->isVisible());
    for (const CanvasStroke &stroke : document.strokes()) {
        QVERIFY(!QRectF(bar->geometry()).intersects(QRectF(onScreen(view, stroke.bounds.topLeft()), stroke.bounds.size() * scale)));
    }
    drag(&view, {on, on + QPoint(20, 20), on + QPoint(40, 40)}, false);
    QTRY_VERIFY(!bar->isVisible());
    QTest::mouseRelease(&view, Qt::LeftButton, {}, on + QPoint(40, 40));
    QTRY_VERIFY(bar->isVisible());
}

void CanvasTest::exportLooks()
{
    // for looking at, and to be sure nothing of it stops the export
    const QString folder = qEnvironmentVariable("OKULARINK_EXPORT_DIR");
    QTemporaryDir temporary;
    for (const bool black : {false, true}) {
        CanvasDocument document;
        document.setPaperColor(black ? Qt::black : Qt::white);
        document.setBackground(black ? QStringLiteral("grid") : QStringLiteral("lined"));
        int row = 0;
        for (const Ink::Tool tool : {Ink::Tool::Ballpoint, Ink::Tool::Fountain, Ink::Tool::Pencil, Ink::Tool::Marker, Ink::Tool::Highlighter}) {
            QList<Ink::Sample> samples;
            for (int i = 0; i < 120; ++i) {
                samples.append(Ink::Sample {QPointF(20 + i * 1.6, 30 + row * 32 + 9 * std::sin(i * 0.35)), 0.3 + 0.5 * std::abs(std::sin(i * 0.05))});
            }
            document.addStroke(Ink::defaultBrush(tool), samples);
            ++row;
        }
        QList<int> newStrokes;
        QList<int> newItems;
        document.pasteElements(document.copyElements({0, 1, 2, 3, 4}, {}), QPointF(345, 95), &newStrokes, &newItems);
        QList<int> copies {5, 6, 7, 8, 9};
        document.rotateElements(copies, {}, QPointF(340, 100), 30);
        const QList<Ink::Sample> box {{QPointF(20, 220), 0.5}, {QPointF(120, 220), 0.5}, {QPointF(120, 280), 0.5}, {QPointF(20, 280), 0.5}, {QPointF(20, 220), 0.5}};
        document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), box);
        document.addText(QStringLiteral("Wrapped text that is quite a bit longer than the box it was put into, so it has several lines."), 14, QColor(0x11, 0x11, 0x11), QRectF(150, 210, 150, 10));
        document.addText(QStringLiteral("Bold text that also wraps to a second line"), 16, QColor(0xc6, 0x28, 0x28), QRectF(320, 230, 160, 10), true);
        document.addText(QStringLiteral("A list\n%1first with enough words to wrap below itself\n%1second").arg(CanvasDocument::bullet()), 14, QColor(0x1e, 0x78, 0xd6), QRectF(20, 310, 170, 10));
        document.addText(QStringLiteral("Turned bold text\n%1point").arg(CanvasDocument::bullet()), 14, QColor(0x11, 0x11, 0x11), QRectF(230, 340, 120, 10), true);
        document.rotateElements({}, {3}, document.items().at(3).rect.center(), -25);
        QImage image(120, 80, QImage::Format_RGB32);
        image.fill(QColor(0x2e, 0x7d, 0x32));
        {
            QPainter painter(&image);
            painter.fillRect(0, 0, 60, 40, Qt::yellow);
        }
        document.addImage(image, QRectF(380, 330, 90, 60));
        document.rotateElements({}, {4}, QPointF(425, 360), 15);
        const QString name = black ? QStringLiteral("black") : QStringLiteral("white");
        const QString base = (folder.isEmpty() ? temporary.path() : folder) + QLatin1Char('/') + name;
        QString error;
        QVERIFY2(document.exportPdf(base + QStringLiteral(".pdf"), &error), qPrintable(error));
        CanvasView view(&document);
        view.resize(900, 700);
        view.show();
        view.zoomToFit();
        QTest::qWait(400);
        QVERIFY(view.grab().save(base + QStringLiteral("-canvas.png")));
    }
}

void CanvasTest::keepsWhatItDoesNotKnow()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("k.okink.json"));
    const QByteArray json = R"({"version":1,"title":"K","background":7,"paper":"sepia","other":[1,2],
"strokes":[
{"id":"a","tool":"pen","color":"#80112233","opacity":1,"size":1.4,"points":[[1,2,0.5,99],[30,4,0.5,98]]},
{"id":"empty","tool":"pen","points":[]},
"not an object",
{"id":5,"tool":"brush9","color":"nonsense","opacity":"high","size":null,"points":[[1,20],[30,20]]}],
"items":[17,
{"id":"t","type":"text","text":"big","size":5000,"color":"zzz","x":0,"y":50,"w":60,"h":1},
{"id":"u","type":"video","x":1,"y":2,"w":3,"h":4},
{"id":"wrong","type":"text","text":5,"x":"1"}]})";
    QVERIFY(writeAll(path, json));
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    QCOMPARE(document.strokes().size(), 2);
    QCOMPARE(document.items().size(), 3);
    const QJsonObject before = readNote(path);
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(90));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QJsonObject after = readNote(path);
    QJsonArray strokes = after.value(QLatin1String("strokes")).toArray();
    QCOMPARE(strokes.size(), 5);
    strokes.removeLast();
    QCOMPARE(strokes, before.value(QLatin1String("strokes")).toArray());
    after.insert(QStringLiteral("strokes"), strokes);
    QCOMPARE(after, before);

    // moving one leaves its colour alone, and recolouring the size
    document.moveElements({0}, {0}, QPointF(5, 0));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    after = readNote(path);
    QCOMPARE(after.value(QLatin1String("strokes")).toArray().at(0).toObject().value(QLatin1String("color")).toString(), QStringLiteral("#80112233"));
    const QJsonObject text = after.value(QLatin1String("items")).toArray().at(1).toObject();
    QCOMPARE(text.value(QLatin1String("size")).toDouble(), 5000.0);
    QCOMPARE(text.value(QLatin1String("color")).toString(), QStringLiteral("zzz"));
    QCOMPARE(text.value(QLatin1String("x")).toDouble(), 5.0);
}

void CanvasTest::versions()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("v.okink.json"));
    const auto loads = [&](const char *version) {
        CanvasDocument document;
        QString error;
        writeAll(path, QByteArray("{") + version + R"("strokes":[],"items":[]})");
        const bool ok = document.load(path, &error);
        return ok == error.isEmpty() ? ok : false;
    };
    QVERIFY(loads("\"version\":1,"));
    QVERIFY(loads(""));
    for (const char *version : {"\"version\":2,", "\"version\":\"1\",", "\"version\":0,", "\"version\":1.5,", "\"version\":null,"}) {
        QVERIFY2(!loads(version), version);
    }
}

void CanvasTest::unreadableFile()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("l.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner));
    if (QFile file(path); file.open(QIODevice::ReadOnly)) {
        QSKIP("this user can read everything");
    }
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Error);
    QVERIFY(!error.isEmpty());
    QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    QCOMPARE(readAll(path), EmptyNote);
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
}

void CanvasTest::missingFile()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("m.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    QVERIFY(QFile::rename(path, path + QStringLiteral(".moved")));
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Missing);
    QVERIFY(!QFile::exists(path));
    QCOMPARE(document.save(path, true, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(QFile::exists(path));
}

void CanvasTest::changedDuringSave()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("d.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    QSignalSpy saved(&document, &CanvasDocument::backgroundSaved);
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    document.saveInBackground();
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(40)); // while it is being written
    QTRY_COMPARE(saved.size(), 1);
    QCOMPARE(saved.at(0).at(0).value<CanvasDocument::SaveResult>(), CanvasDocument::SaveResult::Ok);
    QCOMPARE(readNote(path).value(QLatin1String("strokes")).toArray().size(), 1);
    QVERIFY(document.isUnsaved());
    document.undoStack()->undo();
    QVERIFY(document.isUnsaved() == document.needsSave());
    document.undoStack()->redo();
    document.saveInBackground();
    document.finishSaving();
    QCOMPARE(readNote(path).value(QLatin1String("strokes")).toArray().size(), 2);
    QVERIFY(!document.isUnsaved());
    // somebody else in between
    QVERIFY(writeAll(path, EmptyNote));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(60));
    document.saveInBackground();
    document.finishSaving();
    QCOMPARE(saved.constLast().at(0).value<CanvasDocument::SaveResult>(), CanvasDocument::SaveResult::Conflict);
    QCOMPARE(readAll(path), EmptyNote);
}

void CanvasTest::saveElsewhere()
{
    QTemporaryDir dir;
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("a")));
    QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("b/c")));
    const QString path = dir.filePath(QStringLiteral("a/n.okink.json"));
    QVERIFY(writeAll(path, R"({"version":1,"strokes":[],"items":[{"id":"p","type":"pdf","path":"doc.pdf","page":0,"x":0,"y":0,"w":10,"h":10}]})"));
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    const auto stored = [](const QString &file) { return readNote(file).value(QLatin1String("items")).toArray().at(0).toObject().value(QLatin1String("path")).toString(); };
    const QString other = dir.filePath(QStringLiteral("b/c/n.okink.json"));
    QCOMPARE(document.save(other, true, &error), CanvasDocument::SaveResult::Ok);
    QCOMPARE(stored(other), QStringLiteral("../../a/doc.pdf"));
    document.addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    QCOMPARE(document.save(other, false, &error), CanvasDocument::SaveResult::Ok);
    QCOMPARE(stored(other), QStringLiteral("../../a/doc.pdf"));
    QCOMPARE(document.save(path, true, &error), CanvasDocument::SaveResult::Ok);
    QCOMPARE(stored(path), QStringLiteral("doc.pdf"));
}

static void setTimes(KParts::ReadWritePart *part, int delay, int maximum)
{
    QVERIFY(QMetaObject::invokeMethod(part, "setAutosaveTimes", Q_ARG(int, delay), Q_ARG(int, maximum)));
}

void CanvasTest::autosaveOpenText()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("o.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    setTimes(part.get(), 300, 5000);
    QVERIFY(part->openUrl(QUrl::fromLocalFile(path)));
    CanvasView *view = qobject_cast<CanvasView *>(part->widget());
    view->resize(800, 600);
    view->show();
    settle();
    view->setMode(CanvasView::Mode::Text);
    QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(100, 100));
    QTextEdit *editor = view->findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("hello"));
    QVERIFY(part->isModified());
    const auto text = [&]() { return readNote(path).value(QLatin1String("items")).toArray().at(0).toObject().value(QLatin1String("text")).toString(); };
    QTRY_COMPARE(text(), QStringLiteral("hello"));
    QTRY_VERIFY(!part->isModified());
    QVERIFY(view->isTyping());
    QVERIFY(view->findChild<QTextEdit *>() == editor);
    CanvasDocument *document = part->findChild<CanvasDocument *>();
    QCOMPARE(document->undoStack()->count(), 0);
    QTest::keyClicks(editor, QStringLiteral(" you"));
    QTRY_COMPARE(text(), QStringLiteral("hello you"));
    QTest::keyClick(editor, Qt::Key_Escape);
    QCOMPARE(document->undoStack()->count(), 1);
    QCOMPARE(document->items().size(), 1);
    QTRY_VERIFY(!part->isModified());
    QCOMPARE(readNote(path).value(QLatin1String("items")).toArray().size(), 1);
    document->undoStack()->undo();
    QTRY_COMPARE(readNote(path).value(QLatin1String("items")).toArray().size(), 0);
    part->closeUrl();
}

void CanvasTest::textWidthWhileTyping()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("w.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    setTimes(part.get(), 100, 5000);
    QVERIFY(part->openUrl(QUrl::fromLocalFile(path)));
    CanvasView *view = qobject_cast<CanvasView *>(part->widget());
    CanvasDocument *document = part->findChild<CanvasDocument *>();
    view->resize(1000, 700);
    view->show();
    settle();
    view->setMode(CanvasView::Mode::Text);
    QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(100, 100));
    QTextEdit *editor = view->findChild<QTextEdit *>();
    QWidget *grip = view->findChild<QWidget *>(QStringLiteral("textGrip"));
    QVERIFY(editor && grip && grip->isVisible());
    editor->setPlainText(QStringLiteral("serT = ts(read.csv2(\"C:/Users/Documents/Time Series/Practiques/investment.csv\"), start = 1985, freq = 4)"));
    editor->moveCursor(QTextCursor::End);
    const auto savedWidth = [&]() { return readNote(path).value(QLatin1String("items")).toArray().at(0).toObject().value(QLatin1String("w")).toDouble(); };
    QTRY_COMPARE(savedWidth(), 420.0);
    const int height = editor->height();

    // the mouse; it wraps again at once, and typing goes on
    const auto mouse = [grip](QEvent::Type type, QPoint global) {
        QMouseEvent event(type, grip->mapFromGlobal(global), global, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(grip, &event);
    };
    const double scale = 96.0 / 72.0;
    QPoint from = grip->mapToGlobal(QPoint(7, grip->height() / 2));
    QTest::mousePress(grip, Qt::LeftButton, {}, grip->mapFromGlobal(from));
    for (int i = 1; i <= 10; ++i) {
        mouse(QEvent::MouseMove, from - QPoint(24 * i, 0));
    }
    QVERIFY(editor->height() > height);
    QTest::mouseRelease(grip, Qt::LeftButton, {}, grip->mapFromGlobal(from - QPoint(240, 0)));
    QTest::qWait(20);
    QVERIFY(view->isTyping());
    QVERIFY(editor->hasFocus());
    QTRY_COMPARE(savedWidth(), 420.0 - 240 / scale); // nothing but the width changed
    QTest::keyClicks(editor, QStringLiteral("!"));

    // the pen, further than the window
    QPointingDevice pen(QStringLiteral("pen"), 7, QInputDevice::DeviceType::Stylus, QPointingDevice::PointerType::Pen, QInputDevice::Capability::Pressure, 1, 1);
    const auto tablet = [&](QEvent::Type type, QPointF global) {
        const Qt::MouseButton button = type == QEvent::TabletMove ? Qt::NoButton : Qt::LeftButton;
        QTabletEvent event(type, &pen, grip->mapFromGlobal(global), global, 0.7, 0, 0, 0, 0, 0, Qt::NoModifier, button, type == QEvent::TabletRelease ? Qt::NoButton : Qt::LeftButton);
        QCoreApplication::sendEvent(grip, &event);
    };
    from = grip->mapToGlobal(QPoint(10, 5));
    tablet(QEvent::TabletPress, from);
    tablet(QEvent::TabletMove, from + QPoint(400, 3));
    tablet(QEvent::TabletRelease, from + QPoint(800, 3));
    QVERIFY(view->isTyping());
    QCOMPARE(document->strokes().size(), 0);
    QVERIFY(view->rect().contains(grip->geometry().center().x() - 6, 100)); // can be brought back
    QVERIFY(editor->height() < height + 5);

    // a finger
    const std::unique_ptr<QPointingDevice> device(QTest::createTouchDevice());
    const QPoint start(8, 10);
    QTest::touchEvent(grip, device.get()).press(0, start);
    const QPoint finger = grip->mapToGlobal(start);
    QTest::touchEvent(grip, device.get()).move(0, grip->mapFromGlobal(finger - QPoint(300, 0)));
    QTest::touchEvent(grip, device.get()).release(0, grip->mapFromGlobal(finger - QPoint(400, 0)));
    QTest::qWait(20);
    QVERIFY(view->isTyping());
    QVERIFY(editor->hasFocus());
    const double width = 420 + (-240 + 800 - 400) / scale;

    QTest::keyClick(editor, Qt::Key_Escape);
    QVERIFY(!grip->isVisible());
    QCOMPARE(document->items().size(), 1);
    QCOMPARE(document->items().at(0).rect.width(), width);
    QVERIFY(document->items().at(0).text.endsWith(QLatin1Char('!')));
    QCOMPARE(document->undoStack()->count(), 1);

    // only the width of a finished text, one step
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    settle();
    QTest::mouseClick(view, Qt::LeftButton, {}, QPoint(120, 100));
    QVERIFY(view->isTyping());
    from = grip->mapToGlobal(QPoint(7, 5));
    QTest::mousePress(grip, Qt::LeftButton, {}, grip->mapFromGlobal(from));
    mouse(QEvent::MouseMove, from - QPoint(100, 0));
    QTest::mouseRelease(grip, Qt::LeftButton, {}, grip->mapFromGlobal(from - QPoint(100, 0)));
    QTest::qWait(20);
    QVERIFY(view->isTyping());
    view->finishInteraction();
    QCOMPARE(document->undoStack()->count(), 2);
    QCOMPARE(document->items().at(0).rect.width(), width - 100 / scale);
    QTRY_COMPARE(savedWidth(), width - 100 / scale);
    document->undoStack()->undo();
    QCOMPARE(document->items().at(0).rect.width(), width);
    part->closeUrl();
}

void CanvasTest::textWidthSelected()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(1000, 700);
    view.show();
    settle();
    document.addText(QStringLiteral("a text of several lines that is long enough to wrap at this width, more than once"), 14, Qt::black, QRectF(60, 60, 150, 10));
    const QRectF before = document.items().at(0).rect;
    view.setMode(CanvasView::Mode::Lasso);
    const auto place = [](QPointF content) { return (content * (96.0 / 72.0) + QPointF(40, 40)).toPoint(); };
    drag(&view, {place(before.center())}); // a tap selects
    QVERIFY(view.hasSelection());
    // not at its middle: the whole edge can be caught
    const QPoint edge = place(QPointF(before.right(), before.top() + before.height() * 0.3)) + QPoint(6, 0);
    drag(&view, {edge, edge + QPoint(100, 0), edge + QPoint(200, 0)});
    QCOMPARE(document.items().at(0).rect.width(), 150 + 200 / (96.0 / 72.0));
    QVERIFY(document.items().at(0).rect.height() < before.height());
    QCOMPARE(document.items().at(0).fontSize, 14.0);
    QCOMPARE(document.items().at(0).rect.topLeft(), before.topLeft());
    QVERIFY(view.hasSelection());
    document.undoStack()->undo();
    QCOMPARE(document.items().at(0).rect, before);
}

void CanvasTest::autosaveWithoutPause()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("p.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    setTimes(part.get(), 600, 1500);
    QVERIFY(part->openUrl(QUrl::fromLocalFile(path)));
    CanvasDocument *document = part->findChild<CanvasDocument *>();
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 2500) {
        document->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
        QTest::qWait(150); // never long enough for the pause
    }
    QVERIFY(!readNote(path).value(QLatin1String("strokes")).toArray().isEmpty());
    part->closeUrl();
}

void CanvasTest::autosaveRetries()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("e.okink.json"));
    QVERIFY(writeAll(path, EmptyNote));
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    setTimes(part.get(), 100, 1500);
    QVERIFY(part->openUrl(QUrl::fromLocalFile(path)));
    QSignalSpy states(part.get(), SIGNAL(saveStateChanged(QString)));
    QVERIFY(QFile::rename(path, path + QStringLiteral(".away")));
    part->findChild<CanvasDocument *>()->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    QTRY_VERIFY(!states.isEmpty());
    QVERIFY(!states.constLast().at(0).toString().isEmpty());
    QVERIFY(!QFile::exists(path));
    QVERIFY(part->isModified());
    QVERIFY(QFile::rename(path + QStringLiteral(".away"), path)); // the sync service is done
    QTRY_VERIFY_WITH_TIMEOUT(!part->isModified(), 9000);
    QVERIFY(states.constLast().at(0).toString().isEmpty());
    QCOMPARE(readNote(path).value(QLatin1String("strokes")).toArray().size(), 1);
    part->closeUrl();
}

void CanvasTest::drafts()
{
    const auto files = []() { return QDir(NoteDraft::folder()).entryList({QStringLiteral("*.okink.json")}, QDir::Files); };
    for (const QString &path : NoteDraft::abandoned()) {
        NoteDraft::discard(path); // of an earlier test run
    }
    QVERIFY(files().isEmpty());
    std::unique_ptr<KParts::ReadWritePart> part(createCanvasPart(nullptr));
    std::unique_ptr<KParts::ReadWritePart> other(createCanvasPart(nullptr));
    for (KParts::ReadWritePart *each : {part.get(), other.get()}) {
        setTimes(each, 100, 1500);
        each->findChild<CanvasDocument *>()->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    }
    QTRY_COMPARE(files().size(), 2); // one each
    QVERIFY(part->isModified()); // still has no file
    QVERIFY(NoteDraft::abandoned().isEmpty()); // both are in use

    // undone completely: nothing worth keeping
    other->findChild<CanvasDocument *>()->undoStack()->undo();
    QTRY_COMPARE(files().size(), 1);
    // written again and gone without anybody being asked
    other->findChild<CanvasDocument *>()->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(20));
    other->findChild<CanvasDocument *>()->addStroke(Ink::defaultBrush(Ink::Tool::Ballpoint), line(40));
    QTRY_COMPARE(files().size(), 2);
    other.reset();
    QTRY_COMPARE(NoteDraft::abandoned().size(), 1);

    std::unique_ptr<KParts::ReadWritePart> restored(createCanvasPart(nullptr));
    bool ok = false;
    const QString left = NoteDraft::abandoned().constFirst();
    QVERIFY(QMetaObject::invokeMethod(restored.get(), "openDraft", Q_RETURN_ARG(bool, ok), Q_ARG(QString, left)));
    QVERIFY(ok);
    QVERIFY(NoteDraft::abandoned().isEmpty());
    QCOMPARE(restored->findChild<CanvasDocument *>()->strokes().size(), 2);
    QVERIFY(restored->isModified());
    QVERIFY(restored->url().isEmpty());

    // saved: the draft is gone
    QTemporaryDir dir;
    QVERIFY(restored->saveAs(QUrl::fromLocalFile(dir.filePath(QStringLiteral("s.okink.json")))));
    QVERIFY(!restored->isModified());
    QCOMPARE(files().size(), 1);
    restored->closeUrl();
    part->findChild<CanvasDocument *>()->undoStack()->undo();
    QVERIFY(files().isEmpty());
}

QTEST_MAIN(CanvasTest)
#include "canvastest.moc"
