/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvasdocument.h"
#include "notelink.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using NoteLink::Status;

class NoteLinkTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void createAndOpen()
    {
        QTemporaryDir dir;
        const QString pdf = dir.filePath(QStringLiteral("My paper v1.2.pdf"));
        QString error;
        const QString first = NoteLink::create(pdf, &error);
        QCOMPARE(first, QStringLiteral("My paper v1.2 notes/Note 1.okink.json"));
        const QString second = NoteLink::create(pdf, &error);
        QCOMPARE(second, QStringLiteral("My paper v1.2 notes/Note 2.okink.json"));

        const QString text = NoteLink::contents(QStringLiteral("Handwritten note"), first);
        QVERIFY(NoteLink::isLink(text));
        QString file;
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(file, dir.filePath(first));
        // PDFs may come back with other line ends
        QCOMPARE(NoteLink::resolve(pdf, QStringLiteral("Handwritten note\r\n") + second + QLatin1Char('\r'), &file), Status::Ok);

        CanvasDocument note;
        QVERIFY2(note.load(dir.filePath(first), &error), qPrintable(error));
        QVERIFY(note.isEmpty());
        QCOMPARE(note.save(dir.filePath(first), false, &error), CanvasDocument::SaveResult::Ok);

        QVERIFY(QFile::remove(dir.filePath(first)));
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Missing);
    }

    void cannotCreate()
    {
        QTemporaryDir dir;
        QFile blocker(dir.filePath(QStringLiteral("a notes"))); // a file where the folder should be
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        QString error;
        QVERIFY(NoteLink::create(dir.filePath(QStringLiteral("a.pdf")), &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void ordinaryNotes()
    {
        QString file;
        QVERIFY(!NoteLink::isLink(QString()));
        QVERIFY(!NoteLink::isLink(QStringLiteral("see x.okink.json\nfor more")));
        QCOMPARE(NoteLink::resolve(QStringLiteral("/a/b.pdf"), QStringLiteral("hello"), &file), Status::NotALink);
    }

    void unsafe_data()
    {
        QTest::addColumn<QString>("path");
        QTest::newRow("up") << QStringLiteral("../secret.okink.json");
        QTest::newRow("down and up") << QStringLiteral("x/../../secret.okink.json");
        QTest::newRow("absolute") << QStringLiteral("/tmp/secret.okink.json");
        QTest::newRow("drive") << QStringLiteral("C:/secret.okink.json");
        QTest::newRow("drive relative") << QStringLiteral("C:secret.okink.json");
        QTest::newRow("server") << QStringLiteral("//server/share/secret.okink.json");
        QTest::newRow("backslashes") << QStringLiteral("..\\secret.okink.json");
        QTest::newRow("windows server") << QStringLiteral("\\\\server\\share\\secret.okink.json");
    }

    void unsafe()
    {
        QFETCH(QString, path);
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("docs")));
        QFile secret(dir.filePath(QStringLiteral("secret.okink.json")));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        QString file;
        QCOMPARE(NoteLink::resolve(dir.filePath(QStringLiteral("docs/a.pdf")), path, &file), Status::Unsafe);
    }

    void symbolicLink()
    {
#ifdef Q_OS_WIN
        QSKIP("needs symbolic links");
#endif
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir(QStringLiteral("docs")));
        QFile secret(dir.filePath(QStringLiteral("secret.okink.json")));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        QVERIFY(QFile::link(secret.fileName(), dir.filePath(QStringLiteral("docs/x.okink.json"))));
        QString file;
        QCOMPARE(NoteLink::resolve(dir.filePath(QStringLiteral("docs/a.pdf")), QStringLiteral("x.okink.json"), &file), Status::Unsafe);
    }
};

QTEST_GUILESS_MAIN(NoteLinkTest)
#include "notelinktest.moc"
