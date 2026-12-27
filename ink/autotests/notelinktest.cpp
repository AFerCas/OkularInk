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

    void renamedNote()
    {
        QTemporaryDir dir;
        const QString pdf = dir.filePath(QStringLiteral("p.pdf"));
        QString error;
        const QString first = NoteLink::create(pdf, &error);
        const QString text = NoteLink::contents(QStringLiteral("Handwritten note"), first);
        const QString folder = dir.filePath(QStringLiteral("p notes"));
        const auto path = [&folder](const char *name) { return folder + QLatin1Char('/') + QString::fromUtf8(name) + QLatin1String(".okink.json"); };

        CanvasDocument note;
        QVERIFY(note.load(dir.filePath(first), &error));
        QVERIFY2(note.rename(QStringLiteral("Regles ARMA.okink.json"), &error) == CanvasDocument::SaveResult::Ok, qPrintable(error));
        QCOMPARE(note.title(), QStringLiteral("Regles ARMA"));
        QVERIFY(!QFile::exists(dir.filePath(first)));
        QString file;
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(file, path("Regles ARMA"));
        // twice, also after it was closed and opened
        CanvasDocument again;
        QVERIFY(again.load(file, &error));
        QCOMPARE(again.rename(QStringLiteral("Processos \u00e0.okink.json"), &error), CanvasDocument::SaveResult::Ok);
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(file, folder + QStringLiteral("/Processos \u00e0.okink.json"));

        // the next new note must not take over the symbol
        const QString second = NoteLink::create(pdf, &error);
        QCOMPARE(second, QStringLiteral("p notes/Note 2.okink.json"));
        // never over another note
        QCOMPARE(again.rename(QStringLiteral("Note 2.okink.json"), &error), CanvasDocument::SaveResult::Error);
        QVERIFY(QFile::exists(dir.filePath(second)));
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(again.title(), QStringLiteral("Processos \u00e0"));
        // a copy does not take the symbol with it
        QCOMPARE(again.save(path("A copy"), false, &error), CanvasDocument::SaveResult::Ok);
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(file, folder + QStringLiteral("/Processos \u00e0.okink.json"));
        // back to the first name
        CanvasDocument back;
        QVERIFY(back.load(file, &error));
        QCOMPARE(back.rename(QStringLiteral("Note 1.okink.json"), &error), CanvasDocument::SaveResult::Ok);
        QCOMPARE(NoteLink::resolve(pdf, text, &file), Status::Ok);
        QCOMPARE(file, path("Note 1"));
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
