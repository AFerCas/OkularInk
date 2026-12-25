/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include <QDomDocument>
#include <QMimeDatabase>
#include <QTest>

#include "../core/annotations.h"
#include "../core/document.h"
#include "../core/page.h"
#include "../part/inkengine.h"
#include "../part/underlinealign.h"
#include "../settings_core.h"

class InkEngineTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testStroke_data();
    void testStroke();
    void testEraser_data();
    void testEraser();
    void testAlignUnderline_data();
    void testAlignUnderline();
};

void InkEngineTest::testStroke_data()
{
    QTest::addColumn<bool>("drag");
    QTest::newRow("tap") << false;
    QTest::newRow("drag") << true;
}

void InkEngineTest::testStroke()
{
    QFETCH(bool, drag);

    QDomDocument doc;
    QVERIFY(bool(doc.setContent(QStringLiteral("<engine type=\"InkPen\" pen=\"ballpoint\"><annotation type=\"Ink\" color=\"#ff0000\" width=\"2\"/></engine>"))));
    InkPenEngine engine(doc.documentElement(), nullptr);
    // a page outside a document has 72 DPI, so its units are points
    const Okular::Page page(0, 600, 800, Okular::Rotation0);

    const AnnotatorEngine::Modifiers modifiers;
    engine.event(AnnotatorEngine::Press, AnnotatorEngine::Left, modifiers, 0.5, 0.5, 1200, 1600, &page);
    const double x = drag ? 0.6 : 0.5;
    if (drag) {
        engine.event(AnnotatorEngine::Move, AnnotatorEngine::Left, modifiers, x, 0.5, 1200, 1600, &page);
    }
    engine.event(AnnotatorEngine::Release, AnnotatorEngine::Left, modifiers, x, 0.5, 1200, 1600, &page);
    QVERIFY(engine.creationCompleted());

    const QList<Okular::Annotation *> annotations = engine.end();
    QCOMPARE(annotations.size(), 1);
    QVERIFY(!engine.creationCompleted());
    std::unique_ptr<Okular::InkAnnotation> ink(static_cast<Okular::InkAnnotation *>(annotations.first()));
    QVERIFY(ink->uniqueName().startsWith(QLatin1String("okularink-")));
    QVERIFY(!ink->inkPaths().isEmpty());
    QCOMPARE(ink->style().width(), engine.finishedLanes().penWidth);
    const Okular::NormalizedRect rect = ink->boundingRectangle();
    QVERIFY(rect.left < 0.5 && rect.right > x && rect.top < 0.5 && rect.bottom > 0.5);
}

void InkEngineTest::testEraser_data()
{
    QTest::addColumn<int>("rotation");
    for (int rotation = 0; rotation < 4; ++rotation) {
        QTest::newRow(qPrintable(QString::number(rotation * 90))) << rotation;
    }
}

void InkEngineTest::testEraser()
{
    QFETCH(int, rotation);

    Okular::SettingsCore::instance(QStringLiteral("inkenginetest"));
    Okular::Document document(nullptr);
    const QString file = QStringLiteral(KDESRCDIR "data/file1.pdf");
    QCOMPARE(document.openDocument(file, QUrl(), QMimeDatabase().mimeTypeForFile(file)), Okular::Document::OpenSuccess);
    document.setRotation(rotation);
    const Okular::Page *page = document.page(0);
    const QSizeF size = page->sizeInPoints();

    const AnnotatorEngine::Modifiers modifiers;
    const auto drag = [&](InkEngine &engine, QPointF from, QPointF to) {
        const auto send = [&](AnnotatorEngine::EventType type, QPointF p) { engine.event(type, AnnotatorEngine::Left, modifiers, p.x(), p.y(), size.width(), size.height(), page); };
        send(AnnotatorEngine::Press, from);
        send(AnnotatorEngine::Move, (from + to) / 2);
        send(AnnotatorEngine::Release, to);
        const QList<Okular::Annotation *> made = engine.end();
        for (Okular::Annotation *annotation : made) {
            document.addPageAnnotation(0, annotation);
        }
    };
    /** Ink in the displayed page: how much there is left of, inside and right of the erased strip. */
    const auto count = [&](const Okular::Annotation *annotation) {
        QList<int> n {0, 0, 0};
        const auto paths = static_cast<const Okular::InkAnnotation *>(annotation)->transformedInkPaths();
        for (const auto &path : paths) {
            for (const Okular::NormalizedPoint &p : path) {
                const double x = (p.x - 0.5) * size.width();
                ++n[x < -7.9 ? 0 : x > 7.9 ? 2 : 1];
                if (std::abs(p.y - 0.3) * size.height() > 3) {
                    return QList<int>(); // moved somewhere else
                }
            }
        }
        return n;
    };

    QDomDocument xml;
    QVERIFY(bool(xml.setContent(QStringLiteral("<engine type=\"InkPen\" pen=\"ballpoint\"><annotation type=\"Ink\" color=\"#ff0000\" width=\"2\"/></engine>"))));
    InkPenEngine pen(xml.documentElement(), &document);
    drag(pen, {0.2, 0.3}, {0.8, 0.3});
    drag(pen, {0.1, 0.3}, {0.2, 0.3}); // not touched below
    QCOMPARE(page->annotations().size(), 2);
    const Okular::Annotation *line = page->annotations().at(0);
    const Okular::Annotation *other = page->annotations().at(1);
    const QList<int> otherBefore = count(other);
    const double left = line->transformedBoundingRectangle().left;

    InkEraserEngine eraser(QDomElement(), &document);
    // nothing there: no undo step
    drag(eraser, {0.5, 0.8}, {0.6, 0.8});
    QCOMPARE(eraser.takeRepaints().size(), 2);
    document.undo();
    QCOMPARE(page->annotations().size(), 1);
    document.redo();

    drag(eraser, {0.5, 0.2}, {0.5, 0.4});
    QCOMPARE(page->annotations().size(), 2);
    QList<int> n = count(line);
    QCOMPARE(n.size(), 3);
    QVERIFY(n[0] > 0 && n[1] == 0 && n[2] > 0);
    QVERIFY(std::abs(line->transformedBoundingRectangle().left - left) < 0.001);
    QCOMPARE(count(other), otherBefore);
    for (const Okular::Annotation *annotation : {line, other}) {
        QVERIFY(!(annotation->flags() & (Okular::Annotation::BeingMoved | Okular::Annotation::BeingResized)));
    }

    // off the whole line and the rest of it: gone, and one step back
    drag(eraser, {0.15, 0.3}, {0.85, 0.3});
    QCOMPARE(page->annotations().size(), 1);
    document.undo();
    QCOMPARE(page->annotations().size(), 2);
    document.undo();
    bool whole = false;
    const QList<Okular::Annotation *> annotations = page->annotations();
    for (const Okular::Annotation *annotation : annotations) {
        const auto paths = static_cast<const Okular::InkAnnotation *>(annotation)->transformedInkPaths();
        whole = whole || (std::abs(annotation->transformedBoundingRectangle().right - 0.8) < 0.01 && paths.first().first().x < 0.3 && paths.first().last().x > 0.7);
    }
    QVERIFY(whole);

    // given up half way: everything is shown again
    eraser.event(AnnotatorEngine::Press, AnnotatorEngine::Left, modifiers, 0.5, 0.3, size.width(), size.height(), page);
    QVERIFY(page->annotations().first()->flags() & Okular::Annotation::BeingMoved);
    eraser.reset();
    QVERIFY(!(page->annotations().first()->flags() & Okular::Annotation::BeingMoved));
    document.closeDocument();
}

void InkEngineTest::testAlignUnderline_data()
{
    QTest::addColumn<double>("bottom");
    QTest::addColumn<double>("expected");
    // the underline on the page is at 411.81 of 792 points
    QTest::newRow("same line, other screen") << 412.149 << 411.81;
    QTest::newRow("same line, a grid step higher") << 411.11 << 411.81;
    QTest::newRow("next line") << 423.0 << 423.0;
    QTest::newRow("line above") << 401.27 << 401.27;
}

void InkEngineTest::testAlignUnderline()
{
    QFETCH(double, bottom);
    QFETCH(double, expected);

    const auto makeUnderline = [](double left, double right, double bottomPoints) {
        auto *annotation = new Okular::HighlightAnnotation();
        annotation->setHighlightType(Okular::HighlightAnnotation::Underline);
        const Okular::NormalizedRect r(left, (bottomPoints - 9.0) / 792, right, bottomPoints / 792);
        annotation->setBoundingRectangle(r);
        Okular::HighlightAnnotation::Quad q;
        q.setPoint(Okular::NormalizedPoint(r.left, r.bottom), 0);
        q.setPoint(Okular::NormalizedPoint(r.right, r.bottom), 1);
        q.setPoint(Okular::NormalizedPoint(r.right, r.top), 2);
        q.setPoint(Okular::NormalizedPoint(r.left, r.top), 3);
        annotation->highlightQuads().append(q);
        return annotation;
    };

    Okular::Page page(0, 612, 792, Okular::Rotation0);
    page.addAnnotation(makeUnderline(0.18, 0.37, 411.81));
    std::unique_ptr<Okular::HighlightAnnotation> underline(makeUnderline(0.38, 0.8, bottom));
    alignUnderline(underline.get(), &page);
    const Okular::HighlightAnnotation::Quad quad = underline->highlightQuads().constFirst();
    QCOMPARE(quad.point(0).y * 792, expected);
    QCOMPARE(quad.point(1).y * 792, expected);
    QCOMPARE(quad.point(3).y * 792, bottom - 9.0);
}

QTEST_MAIN(InkEngineTest)
#include "inkenginetest.moc"
