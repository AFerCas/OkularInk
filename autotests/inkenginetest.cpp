/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include <QDomDocument>
#include <QTest>

#include "../core/annotations.h"
#include "../core/page.h"
#include "../part/inkengine.h"

class InkEngineTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testStroke_data();
    void testStroke();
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

QTEST_MAIN(InkEngineTest)
#include "inkenginetest.moc"
