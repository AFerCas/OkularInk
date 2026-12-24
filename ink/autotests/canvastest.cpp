/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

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

private:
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
                                "\"strokes\":[{\"id\":\"s\",\"tool\":\"pencil\",\"color\":\"#ff0000\",\"opacity\":1,\"size\":2,"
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

    const QList<int> hit = document.strokesHit(QPointF(60, 0), QPointF(60, 60), 3);
    QCOMPARE(hit, QList<int>({0, 1}));
    document.removeElements(hit, {});
    QCOMPARE(document.strokes().size(), 1);
    document.undoStack()->undo(); // one step brings both back
    QCOMPARE(document.strokes().size(), 3);
    QCOMPARE(document.strokes().at(1).samples.at(0).pos, QPointF(10, 50));
}

QTEST_MAIN(CanvasTest)
#include "canvastest.moc"
