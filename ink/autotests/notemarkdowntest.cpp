/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "../canvasdocument.h"
#include "../canvasview.h"
#include "../markdown.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <QUndoStack>

#include <cmath>

namespace
{
const QString Fenced = QStringLiteral("```r\nx <- 1\n```");

QImage painted(const QString &text, bool markdown, double width, const QColor &paper = Qt::white)
{
    CanvasDocument document;
    document.setPaperColor(paper);
    document.addText(text, 14, QColor(0x11, 0x11, 0x11), QRectF(0, 0, width, 10), false, markdown);
    const QRectF rect = document.items().at(0).rect;
    QImage image((rect.size() * 2).toSize(), QImage::Format_RGB32);
    image.fill(paper);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(2, 2);
    document.paintItem(painter, document.items().at(0), rect, 2);
    return image;
}
}

class MarkdownTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void widthKeepsMarkdown();
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }
    void fences();
    void toggled();
    void marks_data();
    void marks();
    void plainStaysPlain();
    void nothingIsCutOff();
    void indentation();
    void saved();
    void switched();
    void scaledAndTurned();
    void typing();
    void codeWhileTyping();
    void exported();
    void speed();
};

void MarkdownTest::fences()
{
    QVERIFY(Markdown::hasCodeBlock(Fenced));
    QVERIFY(Markdown::hasCodeBlock(QStringLiteral("text\n```\nnot closed")));
    QVERIFY(!Markdown::hasCodeBlock(QStringLiteral("a ```word``` inside")));
    QVERIFY(!Markdown::hasCodeBlock(QStringLiteral("```word``` in front")));
    const QString text = QStringLiteral("a\n```\ncode\n```\nb\n````\n```\nstill");
    const QList<bool> inside {false, true, true, true, false, true, true, true};
    for (int i = 0; i < inside.size(); ++i) {
        QCOMPARE(Markdown::isInCodeBlock(text, i), inside.at(i));
    }
}

void MarkdownTest::toggled()
{
    const QString code = QStringLiteral("# sèrie\n  x = 1\n");
    QCOMPARE(Markdown::toggledCodeBlock(code), QStringLiteral("```\n# sèrie\n  x = 1\n\n```"));
    QCOMPARE(Markdown::toggledCodeBlock(Markdown::toggledCodeBlock(code)), code);
    QCOMPARE(Markdown::toggledCodeBlock(Fenced), QStringLiteral("x <- 1"));
    const QString more = QStringLiteral("before\n") + Fenced;
    QCOMPARE(Markdown::toggledCodeBlock(Markdown::toggledCodeBlock(more)), more); // with longer marks
}

void MarkdownTest::marks_data()
{
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("same"); // looks the same without Markdown; empty: must look different
    QTest::newRow("bold") << QStringLiteral("a **b** c") << QString();
    QTest::newRow("heading") << QStringLiteral("# a") << QString();
    QTest::newRow("link") << QStringLiteral("[a](https://example.org)") << QString();
    QTest::newRow("product") << QStringLiteral("2*3*4 and 2 * 3 * 4") << QStringLiteral("2*3*4 and 2 * 3 * 4");
    QTest::newRow("names") << QStringLiteral("snake_case_name") << QStringLiteral("snake_case_name");
    QTest::newRow("unclosed") << QStringLiteral("a **b `c [d](") << QStringLiteral("a **b `c [d](");
    QTest::newRow("escaped") << QStringLiteral("\\*a\\* \\# C:\\Users") << QStringLiteral("*a* # C:\\Users");
    QTest::newRow("no space") << QStringLiteral("#include") << QStringLiteral("#include");
    QTest::newRow("html") << QStringLiteral("<b>a</b> <img src=\"file:///x.png\">") << QStringLiteral("<b>a</b> <img src=\"file:///x.png\">");
    QTest::newRow("picture") << QStringLiteral("![a cat](https://example.org/cat.png)") << QStringLiteral("a cat");
    QTest::newRow("list") << QStringLiteral("- a\n* b\n+ c") << QStringLiteral("\u2022 a\n\u2022 b\n\u2022 c");
    QTest::newRow("numbers") << QStringLiteral("1. a\n2. b") << QStringLiteral("1. a\n2. b");
    QTest::newRow("line breaks") << QStringLiteral("a\nb\n\nc") << QStringLiteral("a\nb\n\nc");
}

void MarkdownTest::marks()
{
    QFETCH(QString, source);
    QFETCH(QString, same);
    if (same.isEmpty()) {
        QVERIFY(painted(source, true, 300) != painted(source, false, 300));
    } else {
        QCOMPARE(painted(source, true, 300), painted(same, false, 300));
    }
    // nested marks do not leave any behind
    QCOMPARE(painted(QStringLiteral("*a **b** c*"), true, 300), painted(QStringLiteral("_a __b__ c_"), true, 300));
}

void MarkdownTest::plainStaysPlain()
{
    // the notes from before: only code blocks are new
    const QString text = QStringLiteral("# Carreguem les sèries\n**x** - y\n- z");
    QVERIFY(painted(text, false, 200) != painted(text, true, 200));
    QCOMPARE(CanvasDocument::textHeight(text, 14, 400), 3 * CanvasDocument::textHeight(QStringLiteral("x"), 14, 400));
    // beside a code block it is laid out as before
    const double both = CanvasDocument::textHeight(text + QLatin1Char('\n') + Fenced, 14, 400);
    QVERIFY(std::abs(both - CanvasDocument::textHeight(text, 14, 400) - CanvasDocument::textHeight(Fenced, 14, 400)) < 0.01);
}

void MarkdownTest::nothingIsCutOff()
{
    // a path without spaces, the box narrow: every pixel is inside the rectangle, on every paper
    const QString text = QStringLiteral("```r\nserT = ts(read.csv2(\"C:/Users/Mates/Time_Series_Laboratorio_7_Estacionariedad_e_invertibilidad/investment.csv\"), start = 1985)\n```");
    for (const QColor &paper : {QColor(Qt::white), QColor(0x1e, 0x1e, 0x1e), QColor(Qt::black)}) {
        CanvasDocument document;
        document.setPaperColor(paper);
        document.addText(text, 14, QColor(0x11, 0x11, 0x11), QRectF(50, 50, 120, 10));
        const QRectF rect = document.items().at(0).rect;
        QImage image((rect.size() + QSizeF(100, 100)).toSize(), QImage::Format_RGB32);
        image.fill(paper);
        QPainter painter(&image);
        document.paintItem(painter, document.items().at(0), rect, 1);
        painter.end();
        const QRect inside = rect.adjusted(-1, -1, 1, 1).toAlignedRect();
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                QVERIFY(inside.contains(x, y) || image.pixelColor(x, y) == paper);
            }
        }
        const QColor box = image.pixelColor(int(rect.left()) + 2, int(rect.center().y()));
        QVERIFY(box != paper && std::abs(box.lightness() - paper.lightness()) < 40);
    }
    QVERIFY(CanvasDocument::textHeight(text, 14, 120) > 4 * CanvasDocument::textHeight(text, 14, 4000));
    QVERIFY(CanvasDocument::textHeight(text, 14, 3) > 0); // absurdly narrow
}

void MarkdownTest::indentation()
{
    QVERIFY(painted(QStringLiteral("```\nif x:\n    y\n```"), true, 200) != painted(QStringLiteral("```\nif x:\ny\n```"), true, 200));
    QCOMPARE(painted(QStringLiteral("```\n\ty\n```"), true, 200), painted(QStringLiteral("```\n    y\n```"), true, 200));
    const double one = CanvasDocument::textHeight(QStringLiteral("```\na\n```"), 14, 200);
    const double two = CanvasDocument::textHeight(QStringLiteral("```\na\nb\n```"), 14, 200);
    const double empty = CanvasDocument::textHeight(QStringLiteral("```\na\n\nb\n```"), 14, 200);
    QVERIFY(two > one);
    QVERIFY(std::abs(empty - two - (two - one)) < 0.01);
    QCOMPARE(CanvasDocument::textHeight(QStringLiteral("```\na"), 14, 200), one); // not closed
}

void MarkdownTest::saved()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("m.okink.json"));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"version":1,"strokes":[],"items":[{"id":"a","type":"text","text":"# a","size":14,"color":"#111111","x":0,"y":0,"w":200,"h":20,"later":1}]})");
    file.close();
    const auto items = [&path]() {
        QFile note(path);
        return note.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(note.readAll()).object().value(QLatin1String("items")).toArray() : QJsonArray();
    };
    QString error;
    CanvasDocument document;
    QVERIFY(document.load(path, &error));
    QVERIFY(!document.items().at(0).markdown);
    document.addText(QStringLiteral("**b**"), 14, Qt::black, QRectF(0, 100, 200, 10), false, true);
    QCOMPARE(document.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QVERIFY(!items().at(0).toObject().contains(QLatin1String("markdown")));
    QCOMPARE(items().at(1).toObject().value(QLatin1String("markdown")).toBool(), true);
    QCOMPARE(items().at(1).toObject().value(QLatin1String("text")).toString(), QStringLiteral("**b**"));

    CanvasDocument again;
    QVERIFY(again.load(path, &error));
    QVERIFY(again.items().at(1).markdown);
    QCOMPARE(again.items().at(1).rect, document.items().at(1).rect);
    again.setMarkdown({0, 1}, true);
    QCOMPARE(again.undoStack()->count(), 1);
    again.setMarkdown({1}, false);
    QCOMPARE(again.save(path, false, &error), CanvasDocument::SaveResult::Ok);
    QCOMPARE(items().at(0).toObject().value(QLatin1String("markdown")).toBool(), true);
    QCOMPARE(items().at(0).toObject().value(QLatin1String("later")).toInt(), 1);
    QVERIFY(!items().at(1).toObject().contains(QLatin1String("markdown")));
}

void MarkdownTest::switched()
{
    CanvasDocument document;
    document.addText(QStringLiteral("# a"), 14, Qt::black, QRectF(0, 0, 200, 10));
    const QRectF before = document.items().at(0).rect;
    document.setMarkdown({0}, true);
    QVERIFY(document.items().at(0).rect.height() > before.height());
    document.undoStack()->undo();
    QVERIFY(!document.items().at(0).markdown);
    QCOMPARE(document.items().at(0).rect, before);
    document.toggleCodeBlock({0});
    QCOMPARE(document.items().at(0).text, QStringLiteral("```\n# a\n```"));
    document.toggleCodeBlock({0});
    QCOMPARE(document.items().at(0).text, QStringLiteral("# a"));
    QCOMPARE(document.items().at(0).rect, before);

    // copies keep it
    document.setMarkdown({0}, true);
    QList<int> strokes;
    QList<int> items;
    QVERIFY(document.pasteElements(document.copyElements({}, {0}), QPointF(100, 300), &strokes, &items));
    QVERIFY(document.items().at(items.first()).markdown);
    QCOMPARE(document.items().at(items.first()).rect.size(), document.items().at(0).rect.size());
}

void MarkdownTest::scaledAndTurned()
{
    const QString text = QStringLiteral("## Title\nwords that need more than one line in this box\n") + Fenced;
    CanvasDocument document;
    document.addText(text, 14, Qt::black, QRectF(0, 0, 160, 10), false, true);
    const double height = document.items().at(0).rect.height();
    document.setTextWidth(0, 80);
    QVERIFY(document.items().at(0).rect.height() > height);
    QCOMPARE(document.items().at(0).rect.height(), CanvasDocument::textHeight(text, 14, 80, false, true));
    document.undoStack()->undo();
    QVERIFY(std::abs(CanvasDocument::textHeight(text, 28, 320, false, true) - 2 * height) < 0.01);
    document.rotateElements({}, {0}, document.items().at(0).rect.center(), 90);
    document.toggleCodeBlock({0});
    QCOMPARE(document.items().at(0).angle, 90.0);
}

void MarkdownTest::typing()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    view.setNewMarkdown(true);
    view.setMode(CanvasView::Mode::Text);
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(200, 200));
    QTextEdit *editor = view.findChild<QTextEdit *>();
    QVERIFY(editor);
    QVERIFY(view.isMarkdown());
    QTest::keyClicks(editor, QStringLiteral("# Title"));
    QCOMPARE(editor->toPlainText(), QStringLiteral("# Title"));
    QTest::keyClick(editor, Qt::Key_Escape);
    QCOMPARE(document.items().size(), 1);
    QVERIFY(document.items().at(0).markdown);
    QCOMPARE(document.items().at(0).text, QStringLiteral("# Title"));
    QCOMPARE(document.items().at(0).rect.height(), CanvasDocument::textHeight(QStringLiteral("# Title"), 14, document.items().at(0).rect.width(), false, true));

    // the source again, and switched off for this text only
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(210, 205));
    editor = view.findChild<QTextEdit *>();
    QVERIFY(editor);
    QCOMPARE(editor->toPlainText(), QStringLiteral("# Title"));
    view.setMarkdown(false);
    view.finishInteraction();
    QVERIFY(!document.items().at(0).markdown);
    QCOMPARE(document.undoStack()->count(), 2);
    QVERIFY(view.isMarkdown()); // new texts
}

void MarkdownTest::codeWhileTyping()
{
    CanvasDocument document;
    CanvasView view(&document);
    view.resize(800, 600);
    view.show();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    view.setMode(CanvasView::Mode::Text);
    QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(200, 200));
    QTextEdit *editor = view.findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("```"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::keyClicks(editor, QStringLiteral("- 1"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::keyClicks(editor, QStringLiteral("  a"));
    QTest::keyClick(editor, Qt::Key_Return);
    QTest::keyClicks(editor, QStringLiteral("b"));
    QCoreApplication::processEvents();
    QCOMPARE(editor->toPlainText(), QStringLiteral("```\n- 1\n  a\n  b")); // no bullet, the indent goes on

    // lines into a block and back
    editor->setPlainText(QStringLiteral("one\ntwo\nthree\nfour"));
    QTextCursor cursor = editor->textCursor();
    cursor.setPosition(5);
    cursor.setPosition(10, QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    view.toggleCodeBlock();
    QCOMPARE(editor->toPlainText(), QStringLiteral("one\n```\ntwo\nthree\n```\nfour"));
    editor->undo();
    QCOMPARE(editor->toPlainText(), QStringLiteral("one\ntwo\nthree\nfour"));
    cursor.setPosition(0);
    editor->setTextCursor(cursor);
    view.toggleCodeBlock();
    QCOMPARE(editor->toPlainText(), QStringLiteral("```\none\ntwo\nthree\nfour\n```"));
    QTest::keyClicks(editor, QStringLiteral("!"));
    QCOMPARE(editor->toPlainText(), QStringLiteral("```\none\ntwo\nthree\nfour!\n```"));
    view.toggleCodeBlock();
    QCOMPARE(editor->toPlainText(), QStringLiteral("one\ntwo\nthree\nfour!"));
    view.finishInteraction();
    QCOMPARE(document.items().size(), 1);
}

void MarkdownTest::exported()
{
    // for looking at, and to be sure nothing of it stops the export
    QTemporaryDir temporary;
    const QString folder = qEnvironmentVariable("OKULARINK_EXPORT_DIR", temporary.path());
    for (const bool black : {false, true}) {
        CanvasDocument document;
        document.setPaperColor(black ? Qt::black : Qt::white);
        document.setBackground(QStringLiteral("grid"));
        document.addText(QStringLiteral("# Exercise 2\nSome **bold**, *italic*, `code` and a [link](https://example.org)\n- one\n- two\n```r\n# Carreguem les sèries\nserT = ts(read.csv2(\"C:/Users/Time Series/Curs UB/R/Pràctiques/investment.csv\"), start = 1985, freq = 4)\n\nfor (i in 1:3) {\n    plot(serT[, i])\n}\n```"), 14, QColor(0x11, 0x11, 0x11), QRectF(20, 20, 330, 10), false, true);
        document.addText(QStringLiteral("Turned\n```python\ndef f(x):\n    return x + 1\n```"), 14, QColor(0x11, 0x11, 0x11), QRectF(380, 60, 160, 10));
        document.rotateElements({}, {1}, document.items().at(1).rect.center(), 20);
        QString error;
        const QString path = folder + (black ? QStringLiteral("/markdown-black.pdf") : QStringLiteral("/markdown-white.pdf"));
        QVERIFY2(document.exportPdf(path, &error), qPrintable(error));
        QVERIFY(QFileInfo(path).size() > 1000);
    }
}

void MarkdownTest::speed()
{
    QString text = QStringLiteral("```r");
    for (int i = 0; i < 100; ++i) {
        text += QStringLiteral("\nplot(seri, main = paste(\"Serie\", i, \":\", colnames(serT)[%1])) # sèrie").arg(i);
    }
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 10; ++i) {
        painted(text, true, 500);
    }
    qInfo("100 lines of code, height and paint: %.1f ms", timer.nsecsElapsed() / 1e7);
}

// one step that changes text and width keeps the rendering, and undoing brings all of it back
void MarkdownTest::widthKeepsMarkdown()
{
    CanvasDocument document;
    const QString code = QStringLiteral("```r\nserT = ts(read.csv2(\"C:/Users/investment.csv\"), start = 1985, freq = 4)\n```");
    document.addText(code, 14, Qt::black, QRectF(0, 0, 160, 10), false, true);
    const QRectF narrow = document.items().first().rect;
    document.setText(0, code + QStringLiteral("\n# End"), 14, Qt::black, false, true, 420);
    const CanvasItem &item = document.items().first();
    QVERIFY(item.markdown);
    QCOMPARE(item.rect.width(), 420.0);
    QCOMPARE(item.rect.height(), CanvasDocument::textHeight(item.text, 14, 420, false, true));
    document.undoStack()->undo();
    QCOMPARE(document.items().first().rect, narrow);
    QCOMPARE(document.items().first().text, code);
    QVERIFY(document.items().first().markdown);
}

QTEST_MAIN(MarkdownTest)
#include "notemarkdowntest.moc"
