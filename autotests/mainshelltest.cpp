/*
    SPDX-FileCopyrightText: 2014 Albert Astals Cid <aacid@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

// clazy:excludeall=qstring-allocations

#include <QTest>
#include <config-okular.h>

#include <KActionCollection> // OkularInk
#include <KConfigGroup>
#include <KLineEdit>
#include <KRecentFilesAction>

#if HAVE_DBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#endif // HAVE_DBUS
#include <QAbstractScrollArea> // OkularInk
#include <QLineEdit> // OkularInk
#include <QMimeData> // OkularInk
#include <QMouseEvent> // OkularInk
#include <QPrintDialog>
#include <QSplitter> // OkularInk
#include <QStandardPaths>
#include <QTabBar>
#include <QStyleHints> // OkularInk
#include <QTabWidget>
#include <QTemporaryDir> // OkularInk
#include <QTemporaryFile>
#include <QTextEdit> // OkularInk
#include <QTimer>
#include <qwidget.h>

#include "../core/annotations.h" // OkularInk
#include "../core/document_p.h"
#include "../core/page.h" // OkularInk
#include "../part/findbar.h"
#include "../part/part.h"
#include "../part/presentationwidget.h"
#include "../settings.h"
#include "../shell/okular_main.h"
#include "../shell/shell.h"
#include "../shell/shellutils.h"
#include "closedialoghelper.h"

#include <sys/types.h>
#ifndef Q_OS_WIN
#include <unistd.h>
#else
#include <process.h>
#endif

namespace Okular
{
class PartTest
{
public:
    Okular::Document *partDocument(Okular::Part *part) const
    {
        return part->m_document;
    }
    QWidget *presentationWidget(Okular::Part *part) const
    {
        return part->m_presentationWidget;
    }
    FindBar *findWidget(Okular::Part *part) const
    {
        return part->m_findBar;
    }
};
}

class ClosePrintDialogHelper : public QObject
{
    Q_OBJECT

public:
    explicit ClosePrintDialogHelper(int expectedTab)
        : foundDialog(false)
        , m_expectedTab(expectedTab)
    {
    }
    bool foundDialog;

public Q_SLOTS:
    void closePrintDialog();

private:
    int m_expectedTab;
};

class MainShellTest : public QObject, public Okular::PartTest
{
    Q_OBJECT

public:
    static QTabWidget *tabWidget(Shell *s)
    {
        return s->m_tabWidget;
    }

private Q_SLOTS:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void cleanup();

    void testShell_data();
    void testShell();
    void testFileRemembersPagePosition_data();
    void testFileRemembersPagePosition();
    void test2FilesError_data();
    void test2FilesError();
    void testMiddleButtonCloseUndo();
    void testNoteTabs(); // OkularInk
    void testSideBySide_data(); // OkularInk
    void testSideBySide(); // OkularInk
    void testSameFileTwice(); // OkularInk
    void testRenameNote(); // OkularInk
    void testSessionRestore_data();
    void testSessionRestore();
    void testOpenInvalidFiles_data();
    void testOpenInvalidFiles();
    void testOpenTheSameFileSeveralTimes();

private:
};

QList<Shell *> getShells()
{
    QList<Shell *> shells;
    const QList<KMainWindow *> mainWindows = KMainWindow::memberList();
    for (KMainWindow *kmw : mainWindows) {
        Shell *shell = qobject_cast<Shell *>(kmw);
        if (shell) {
            shells.append(shell);
        }
    }
    return shells;
}

Shell *findShell(Shell *ignore = nullptr)
{
    const QWidgetList wList = QApplication::topLevelWidgets();
    for (QWidget *widget : wList) {
        Shell *s = qobject_cast<Shell *>(widget);
        if (s && s != ignore) {
            return s;
        }
    }
    return nullptr;
}

void MainShellTest::initTestCase()
{
    QStandardPaths::setTestModeEnabled(true);
    // Don't pollute people's okular settings
    Okular::Settings::instance(QStringLiteral("mainshelltest"));

    // Register in bus as okular
#if HAVE_DBUS
    QDBusConnectionInterface *bus = QDBusConnection::sessionBus().interface();
    QVERIFY(bus->registerService(ShellUtils::currentProcessDbusName()) == QDBusConnectionInterface::ServiceRegistered);
#endif
    // Tell the presentationWidget and queryClose to not be annoying
    KSharedConfigPtr c = KSharedConfig::openConfig(QStringLiteral("mainshelltest.kmessagebox"));
    KConfigGroup cg = c->group(QStringLiteral("General"));
    cg.writeEntry("presentationInfo", 4);
    cg.writeEntry("ShowTabWarning", 4);
}

void MainShellTest::cleanupTestCase()
{
}

void MainShellTest::init()
{
    // Default settings for every test
    Okular::Settings::self()->setDefaults();

    // Clean docdatas
    const QList<QUrl> urls = {QUrl::fromUserInput(QStringLiteral("file://" KDESRCDIR "data/file1.pdf")),
                              QUrl::fromUserInput(QStringLiteral("file://" KDESRCDIR "data/tocreload.pdf")),
                              QUrl::fromUserInput(QStringLiteral("file://" KDESRCDIR "data/contents.epub"))};

    for (const QUrl &url : urls) {
        QFileInfo fileReadTest(url.toLocalFile());
        const QString docDataPath = Okular::DocumentPrivate::docDataFileName(url, fileReadTest.size());
        QFile::remove(docDataPath);
    }
}

void MainShellTest::cleanup()
{
    Shell *s;
    while ((s = findShell())) {
        delete s;
    }
}

void MainShellTest::testShell_data()
{
    QTest::addColumn<QStringList>("paths");
    QTest::addColumn<QString>("serializedOptions");
    QTest::addColumn<bool>("useTabs");
    QTest::addColumn<QString>("externalProcessPath");
    QTest::addColumn<uint>("expectedPage");
    QTest::addColumn<bool>("expectPresentation");
    QTest::addColumn<bool>("expectPrintDialog");
    QTest::addColumn<bool>("unique");
    QTest::addColumn<uint>("externalProcessExpectedPage");
    QTest::addColumn<bool>("externalProcessExpectPresentation");
    QTest::addColumn<bool>("externalProcessExpectPrintDialog");
    QTest::addColumn<QString>("externalProcessExpectFind");

    const QStringList contentsEpub = QStringList(QStringLiteral(KDESRCDIR "data/contents.epub"));
    const QStringList file1 = QStringList(QStringLiteral(KDESRCDIR "data/file1.pdf"));
    QStringList file1AndToc;
    file1AndToc << QStringLiteral(KDESRCDIR "data/file1.pdf");
    file1AndToc << QStringLiteral(KDESRCDIR "data/tocreload.pdf");
    const QString tocReload = QStringLiteral(KDESRCDIR "data/tocreload.pdf");

    const QString optionsPage2 = ShellUtils::serializeOptions(false, false, false, false, false, QStringLiteral("2"), QString(), QString());
    const QString optionsPage2Presentation = ShellUtils::serializeOptions(true, false, false, false, false, QStringLiteral("2"), QString(), QString());
    const QString optionsPrint = ShellUtils::serializeOptions(false, true, false, false, false, QString(), QString(), QString());
    const QString optionsUnique = ShellUtils::serializeOptions(false, false, false, true, false, QString(), QString(), QString());
    const QString optionsFind = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QStringLiteral("si:next-testing parameters!"), QString());

    QTest::newRow("just show shell") << QStringList() << QString() << false << QString() << 0u << false << false << false << 0u << false << false << QString();
    QTest::newRow("open file") << file1 << QString() << false << QString() << 0u << false << false << false << 0u << false << false << QString();
    QTest::newRow("two files no tabs") << file1AndToc << QString() << false << QString() << 0u << false << false << false << 0u << false << false << QString();
    QTest::newRow("two files with tabs") << file1AndToc << QString() << true << QString() << 0u << false << false << false << 0u << false << false << QString();
    QTest::newRow("two files sequence no tabs") << file1 << QString() << false << tocReload << 0u << false << false << false << 0u << false << false << QString();
#if HAVE_DBUS
    QTest::newRow("two files sequence with tabs") << file1 << QString() << true << tocReload << 0u << false << false << false << 0u << false << false << QString();
#endif // HAVE_DBUS
    QTest::newRow("open file page number") << contentsEpub << optionsPage2 << false << QString() << 1u << false << false << false << 0u << false << false << QString();
    QTest::newRow("open file page number and presentation") << contentsEpub << optionsPage2Presentation << false << QString() << 1u << true << false << false << 0u << false << false << QString();
    QTest::newRow("open file find") << file1 << optionsFind << false << QString() << 0u << false << false << false << 0u << false << false << QStringLiteral("si:next-testing parameters!");
    QTest::newRow("open file print") << file1 << optionsPrint << false << QString() << 0u << false << true << false << 0u << false << false << QString();
#if HAVE_DBUS
    QTest::newRow("open two files unique") << file1 << optionsUnique << false << tocReload << 0u << false << false << true << 0u << false << false << QString();
    QTest::newRow("open two files unique tabs") << file1 << optionsUnique << true << tocReload << 0u << false << false << true << 0u << false << false << QString();
    QTest::newRow("page number attach tabs") << file1 << QString() << true << contentsEpub[0] << 0u << false << false << false << 2u << false << false << QString();
    QTest::newRow("presentation attach tabs") << file1 << QString() << true << contentsEpub[0] << 0u << false << false << false << 2u << true << false << QString();
    QTest::newRow("print attach tabs") << file1 << QString() << true << contentsEpub[0] << 0u << false << true << false << 2u << false << true << QString();
    QTest::newRow("page number attach unique") << file1 << optionsUnique << false << contentsEpub[0] << 0u << false << false << true << 3u << false << false << QString();
    QTest::newRow("presentation attach unique") << file1 << optionsUnique << false << contentsEpub[0] << 0u << false << false << true << 2u << true << false << QString();
    QTest::newRow("print attach unique") << file1 << optionsUnique << false << contentsEpub[0] << 0u << false << false << true << 2u << false << true << QString();
    QTest::newRow("page number attach unique tabs") << file1 << optionsUnique << true << contentsEpub[0] << 0u << false << false << true << 3u << false << false << QString();
    QTest::newRow("presentation attach unique tabs") << file1 << optionsUnique << true << contentsEpub[0] << 0u << false << false << true << 2u << true << false << QString();
    QTest::newRow("print attach unique tabs") << file1 << optionsUnique << true << contentsEpub[0] << 0u << false << false << true << 2u << false << true << QString();
#endif // HAVE_DBUS
}

void MainShellTest::testShell()
{
    QFETCH(QStringList, paths);
    QFETCH(QString, serializedOptions);
    QFETCH(bool, useTabs);
    QFETCH(QString, externalProcessPath);
    QFETCH(uint, expectedPage);
    QFETCH(bool, expectPresentation);
    QFETCH(bool, expectPrintDialog);
    QFETCH(bool, unique);
    QFETCH(uint, externalProcessExpectedPage);
    QFETCH(bool, externalProcessExpectPresentation);
    QFETCH(bool, externalProcessExpectPrintDialog);
    QFETCH(QString, externalProcessExpectFind);

    QScopedPointer<ClosePrintDialogHelper> helper;

    Okular::Settings::self()->setShellOpenFileInTabs(useTabs);

    if (expectPrintDialog || externalProcessExpectPrintDialog) {
        const int expectedTab = externalProcessExpectPrintDialog && !unique ? 1 : 0;
        helper.reset(new ClosePrintDialogHelper(expectedTab));
        QTimer::singleShot(0, helper.data(), &ClosePrintDialogHelper::closePrintDialog);
    }

    Okular::Status status = Okular::main(paths, serializedOptions);
    QCOMPARE(status, Okular::Success);
    Shell *s = findShell();
    QVERIFY(s);

    if (paths.count() == 1) {
        QCOMPARE(s->m_tabs.count(), 1);
        Okular::Part *part = s->findChild<Okular::Part *>();
        QVERIFY(part);
        QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(paths[0]));
        QCOMPARE(partDocument(part)->currentPage(), expectedPage);
        // Testing if the bar is shown or hidden as expected
        QCOMPARE(findWidget(part)->isHidden(), externalProcessExpectFind.isEmpty());
        QCOMPARE(findWidget(part)->findChild<KLineEdit *>()->text(), externalProcessExpectFind);
        // Checking if the encryption/decryption worked
        QCOMPARE(externalProcessExpectFind, ShellUtils::find(serializedOptions));

    } else if (paths.count() == 2) {
        if (useTabs) {
            Shell *s = findShell();
            QVERIFY(s);
            QCOMPARE(s->m_tabs.count(), 2);
            Okular::Part *part = dynamic_cast<Okular::Part *>(s->m_tabs[0].part);
            Okular::Part *part2 = dynamic_cast<Okular::Part *>(s->m_tabs[1].part);
            QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(paths[0]));
            QCOMPARE(part2->url().url(), QStringLiteral("file://%1").arg(paths[1]));
            QCOMPARE(partDocument(part)->currentPage(), expectedPage);
            QCOMPARE(partDocument(part2)->currentPage(), expectedPage);
        } else {
            QSet<QString> openUrls;
            Shell *s = findShell();
            QVERIFY(s);
            QCOMPARE(s->m_tabs.count(), 1);
            Okular::Part *part = s->findChild<Okular::Part *>();
            QVERIFY(part);
            QCOMPARE(partDocument(part)->currentPage(), expectedPage);
            openUrls << part->url().url();

            Shell *s2 = findShell(s);
            QVERIFY(s2);
            QCOMPARE(s2->m_tabs.count(), 1);
            Okular::Part *part2 = s2->findChild<Okular::Part *>();
            QVERIFY(part2);
            QCOMPARE(partDocument(part2)->currentPage(), expectedPage);
            openUrls << part2->url().url();

            for (const QString &path : std::as_const(paths)) {
                QVERIFY(openUrls.contains(QStringLiteral("file://%1").arg(path)));
            }
        }
    }

    if (!externalProcessPath.isEmpty()) {
        Okular::Part *part = s->findChild<Okular::Part *>();

        QProcess p;
        QStringList args;
        args << externalProcessPath;
        if (unique) {
            args << QStringLiteral("-unique");
        }
        if (externalProcessExpectedPage != 0) {
            args << QStringLiteral("-page") << QString::number(externalProcessExpectedPage + 1);
        }
        if (externalProcessExpectPresentation) {
            args << QStringLiteral("-presentation");
        }
        if (externalProcessExpectPrintDialog) {
            args << QStringLiteral("-print");
        }
        p.start(QStringLiteral(OKULAR_BINARY), args);
        p.waitForStarted();
        QCOMPARE(p.state(), QProcess::Running);

        if (useTabs || unique) {
            // It is attaching to us, so will eventually stop
            QTRY_COMPARE_WITH_TIMEOUT(p.state(), QProcess::NotRunning, 20000);
            QCOMPARE(p.exitStatus(), QProcess::NormalExit);
            QCOMPARE(p.exitCode(), 0);

            if (unique) {
                // It is unique so part got "overwritten"
                QCOMPARE(s->m_tabs.count(), 1);
                QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(externalProcessPath));
                QCOMPARE(partDocument(part)->currentPage(), externalProcessExpectedPage);
            } else {
                // It is attaching to us so a second tab is there
                QCOMPARE(s->m_tabs.count(), 2);
                Okular::Part *part2 = dynamic_cast<Okular::Part *>(s->m_tabs[1].part);
                QCOMPARE(part2->url().url(), QStringLiteral("file://%1").arg(externalProcessPath));
                QCOMPARE(partDocument(part2)->currentPage(), externalProcessExpectedPage);
            }
        } else {
            QTest::qWait(750);

            // It opened on a new process, so it is still running, we need to kill it
            QCOMPARE(p.state(), QProcess::Running);
            p.terminate();
            p.waitForFinished();
            QVERIFY(p.state() != QProcess::Running);
            // It opened on a new process, so no change for us
            QCOMPARE(s->m_tabs.count(), 1);
            QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(paths[0]));
            QCOMPARE(partDocument(part)->currentPage(), externalProcessExpectedPage);
        }
    }

    if (expectPresentation) {
        QCOMPARE(paths.count(), 1);
        Okular::Part *part = s->findChild<Okular::Part *>();
        QTRY_VERIFY(presentationWidget(part) != nullptr);
    }

    if (externalProcessExpectPresentation) {
        Okular::Part *part;
        if (unique) {
            QCOMPARE(s->m_tabs.count(), 1);
            part = dynamic_cast<Okular::Part *>(s->m_tabs[0].part);
        } else {
            QCOMPARE(s->m_tabs.count(), 2);
            part = dynamic_cast<Okular::Part *>(s->m_tabs[1].part);
        }

        QTRY_VERIFY(presentationWidget(part) != nullptr);
    }

    if (helper) {
        QVERIFY(helper->foundDialog);
    }
}

void ClosePrintDialogHelper::closePrintDialog()
{
    Shell *s = findShell();
    QPrintDialog *dialog = s->findChild<QPrintDialog *>();
    if (!dialog) {
        QTimer::singleShot(0, this, &ClosePrintDialogHelper::closePrintDialog);
        return;
    }
    QVERIFY(dialog);
    QCOMPARE(MainShellTest::tabWidget(s)->currentIndex(), m_expectedTab);
    dialog->close();
    foundDialog = true;
}

void MainShellTest::testFileRemembersPagePosition_data()
{
    QTest::addColumn<int>("mode");

    QTest::newRow("normal") << 1;
    QTest::newRow("unique") << 2;
    QTest::newRow("tabs") << 3;
}

void MainShellTest::testFileRemembersPagePosition()
{
    QFETCH(int, mode);

    const QStringList paths = QStringList(QStringLiteral(KDESRCDIR "data/contents.epub"));
    QString serializedOptions;
    if (mode == 1 || mode == 3) {
        serializedOptions = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    } else {
        serializedOptions = ShellUtils::serializeOptions(false, false, false, true, false, QString(), QString(), QString());
    }

    Okular::Settings::self()->setShellOpenFileInTabs(mode == 3);

    Okular::Status status = Okular::main(paths, serializedOptions);
    QCOMPARE(status, Okular::Success);
    Shell *s = findShell();
    QVERIFY(s);
    Okular::Part *part = s->findChild<Okular::Part *>();
    QVERIFY(part);
    QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(paths[0]));
    QCOMPARE(partDocument(part)->currentPage(), 0u);
    partDocument(part)->setViewportPage(3);
    QCOMPARE(partDocument(part)->currentPage(), 3u);
    s->closeUrl();
    QCOMPARE(part->url().url(), QString());

    if (mode == 1) {
        delete s;
        status = Okular::main(paths, serializedOptions);
        QCOMPARE(status, Okular::Success);
    } else {
        QProcess p;
        QStringList args;
        args << paths[0];
        if (mode == 2) {
            args << QStringLiteral("-unique");
        }
        p.start(QStringLiteral(OKULAR_BINARY), args);
        p.waitForStarted();
        QCOMPARE(p.state(), QProcess::Running);

        // It is attaching to us, so will eventually stop
        QTRY_COMPARE_WITH_TIMEOUT((int)p.state(), (int)QProcess::NotRunning, 20000);
        QCOMPARE((int)p.exitStatus(), (int)QProcess::NormalExit);
        QCOMPARE(p.exitCode(), 0);
    }
    s = findShell();
    QVERIFY(s);
    part = s->findChild<Okular::Part *>();
    QVERIFY(part);
    QCOMPARE(part->url().url(), QStringLiteral("file://%1").arg(paths[0]));
    QCOMPARE(partDocument(part)->currentPage(), 3u);
}

void MainShellTest::test2FilesError_data()
{
    QTest::addColumn<QString>("serializedOptions");

    QTest::newRow("startInPresentation") << ShellUtils::serializeOptions(true, false, false, false, false, QString(), QString(), QString());
    QTest::newRow("showPrintDialog") << ShellUtils::serializeOptions(false, true, false, false, false, QString(), QString(), QString());
#if HAVE_DBUS
    QTest::newRow("unique") << ShellUtils::serializeOptions(false, false, false, true, false, QString(), QString(), QString());
    QTest::newRow("pageNumber") << ShellUtils::serializeOptions(false, false, false, false, false, QStringLiteral("3"), QString(), QString());
#endif // HAVE_DBUS
    QTest::newRow("find") << ShellUtils::serializeOptions(false, false, false, false, false, QString(), QStringLiteral("silly"), QString());
}

void MainShellTest::test2FilesError()
{
    QFETCH(QString, serializedOptions);

    QStringList paths;
    paths << QStringLiteral(KDESRCDIR "data/file1.pdf") << QStringLiteral(KDESRCDIR "data/tocreload.pdf");
    Okular::Status status = Okular::main(paths, serializedOptions);
    QCOMPARE(status, Okular::Error);

    Shell *s = findShell();
    QVERIFY(!s);
}

// OkularInk: notes have no sidebar, the other tabs keep theirs as it was, and what is typed is never lost
void MainShellTest::testNoteTabs()
{
    QTemporaryDir dir;
    const QString note = dir.filePath(QStringLiteral("n.okink.json"));
    QFile file(note);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"version":1,"strokes":[],"items":[]})");
    file.close();

    Okular::Settings::self()->setShellOpenFileInTabs(true);
    const QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    QCOMPARE(Okular::main({QStringLiteral(KDESRCDIR "data/file1.pdf")}, options), Okular::Success);
    Shell *shell = findShell();
    QVERIFY(shell);
    QVERIFY(QTest::qWaitForWindowExposed(shell));
    QWidget *sidebar = shell->findChild<QWidget *>(QStringLiteral("okular_sidebar"));
    QVERIFY(sidebar);
    if (!sidebar->isVisible()) {
        shell->m_showSidebarAction->trigger();
    }
    QTRY_VERIFY(sidebar->isVisible());
    shell->openUrl(QUrl::fromLocalFile(note));
    QCOMPARE(shell->m_tabs.size(), 2);
    QTRY_VERIFY(!sidebar->isVisible());
    shell->setActiveTab(0);
    QTRY_VERIFY(sidebar->isVisible());
    QVERIFY(shell->m_showSidebarAction->isChecked());
    shell->m_showSidebarAction->trigger();
    QTRY_VERIFY(!sidebar->isVisible());
    shell->setActiveTab(1);
    QVERIFY(!sidebar->isVisible());
    shell->setActiveTab(0);
    QCoreApplication::processEvents();
    QVERIFY(!sidebar->isVisible());
    shell->m_showSidebarAction->trigger();
    QTRY_VERIFY(sidebar->isVisible());
    shell->newNote();
    QCOMPARE(shell->m_tabs.size(), 3);
    QTRY_VERIFY(!sidebar->isVisible());

    // text that is still being typed in a new note
    QWidget *paper = shell->m_tabs[2].part->widget();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    shell->m_tabs[2].part->actionCollection()->action(QStringLiteral("canvas_text"))->trigger();
    QTest::mouseClick(paper, Qt::LeftButton, {}, QPoint(100, 100));
    QTextEdit *editor = paper->findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("important"));
    KParts::ReadWritePart *part = shell->m_tabs[2].part;
    shell->openUrl(QUrl::fromLocalFile(QStringLiteral(KDESRCDIR "data/file2.pdf")));
    QCOMPARE(shell->m_tabs.size(), 4);
    QCOMPARE(shell->m_tabs[2].part, part);
    QVERIFY(part->isModified());

    // closing the window saves notes that have a file before it asks anything
    shell->setActiveTab(1);
    paper = shell->m_tabs[1].part->widget();
    shell->m_tabs[1].part->actionCollection()->action(QStringLiteral("canvas_text"))->trigger();
    QTest::qWait(2 * QGuiApplication::styleHints()->mouseDoubleClickInterval());
    QTest::mouseClick(paper, Qt::LeftButton, {}, QPoint(100, 100));
    editor = paper->findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("saved"));
    QScopedPointer<TestingUtils::CloseDialogHelper> closeDialogHelper(new TestingUtils::CloseDialogHelper(QDialogButtonBox::No));
    shell->queryClose(); // "close 4 tabs?" - no
    QVERIFY(file.open(QIODevice::ReadOnly));
    QVERIFY(file.readAll().contains("saved"));
    file.close();

    // a tab that is not in front shows that it cannot be saved
    QVERIFY(QFile::rename(note, note + QStringLiteral(".moved")));
    shell->setActiveTab(1);
    QTest::mouseClick(paper, Qt::LeftButton, {}, QPoint(100, 300));
    editor = paper->findChild<QTextEdit *>();
    QVERIFY(editor);
    QTest::keyClicks(editor, QStringLiteral("more"));
    const QString before = shell->m_tabWidget->tabToolTip(1);
    shell->setActiveTab(0);
    QTRY_VERIFY(shell->m_tabWidget->tabToolTip(1) != before);
    QVERIFY(!QFile::exists(note));
}

namespace
{
void sendMouse(QWidget *widget, QEvent::Type type, QPoint globalPos, Qt::MouseButtons buttons)
{
    QMouseEvent event(type, widget->mapFromGlobal(globalPos), globalPos, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &event);
}

QPoint tabCentre(const QTabWidget *pane, int index)
{
    return pane->tabBar()->mapToGlobal(pane->tabBar()->tabRect(index).center());
}

QPoint pointIn(const QTabWidget *pane, double x)
{
    return pane->mapToGlobal(QPoint(static_cast<int>(pane->width() * x), pane->height() / 2));
}

void dragTab(QTabWidget *pane, int index, QPoint to, bool letGo = true)
{
    QTabBar *bar = pane->tabBar();
    const QPoint from = tabCentre(pane, index);
    sendMouse(bar, QEvent::MouseButtonPress, from, Qt::LeftButton);
    for (int i = 1; i <= 8; ++i) {
        sendMouse(bar, QEvent::MouseMove, from + (to - from) * i / 8, Qt::LeftButton);
    }
    if (letGo) {
        sendMouse(bar, QEvent::MouseButtonRelease, to, Qt::NoButton);
    }
    QCoreApplication::processEvents();
}

class ResizeCounter : public QObject
{
public:
    int count = 0;
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Move) {
            ++count;
            const QWidget *widget = static_cast<QWidget *>(object);
            qWarning() << "moved" << widget->metaObject()->className() << widget->geometry() << widget->mapTo(widget->window(), QPoint());
        }
        return false;
    }
};

bool equalWidths(const QList<QTabWidget *> &panes)
{
    for (const QTabWidget *pane : panes) {
        if (std::abs(pane->width() - panes.first()->width()) > 2) {
            qWarning() << pane->width() << "instead of" << panes.first()->width();
            return false;
        }
    }
    return true;
}
}

// OkularInk: a tab dragged to one side, and what changes when the pen goes from one side to the other
void MainShellTest::testSideBySide_data()
{
    QTest::addColumn<QByteArray>("windowState");
    QTest::newRow("new window") << QByteArray();
    // KMainWindow puts a saved layout back at every createGUI()
    QTest::newRow("restored window") << QByteArray("AAAA/wAAAAD9AAAAAQAAAAAAAACKAAADKPwCAAAAAfsAAAAcAG8AawB1AGwAYQByAF8AcwBpAGQAZQBiAGEAcgEAAABcAAADKAAAAOQA///+AAAFTAAAAygAAAAEAAAABAAAAAgAAAAI/AAAAAMAAAABAAAAAQAAACwAcQB1AGkAYwBrAEEAbgBuAG8AdABhAHQAaQBvAG4AVABvAG8AbABCAGEAcgIAAAAA/////wAAAAAAAAAAAAAAAgAAAAEAAAAWAG0AYQBpAG4AVABvAG8AbABCAGEAcgEAAAAA/////wAAAAAAAAAAAAAAAgAAAAEAAAAiAGEAbgBuAG8AdABhAHQAaQBvAG4AVABvAG8AbABCAGEAcgEAAAAA/////wAAAAAAAAAA");
}

void MainShellTest::testSideBySide()
{
    QFETCH(QByteArray, windowState);
    QTemporaryDir dir;
    const QString note = dir.filePath(QStringLiteral("n.okink.json"));
    QFile file(note);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"version":1,"strokes":[],"items":[]})");
    file.close();

    Okular::Settings::self()->setShellOpenFileInTabs(true);
    const QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    QCOMPARE(Okular::main({QStringLiteral(KDESRCDIR "data/file1.pdf")}, options), Okular::Success);
    Shell *shell = findShell();
    QVERIFY(shell);
    QVERIFY(QTest::qWaitForWindowExposed(shell));
    shell->resize(1500, 900);
    if (!windowState.isEmpty()) {
        QVERIFY(shell->restoreState(QByteArray::fromBase64(windowState)));
        shell->stateConfigGroup().writeEntry("State", windowState);
    }
    QWidget *sidebar = shell->findChild<QWidget *>(QStringLiteral("okular_sidebar"));
    if (!sidebar->isVisible()) {
        shell->m_showSidebarAction->trigger();
    }
    QTRY_VERIFY(sidebar->isVisible());
    shell->openUrl(QUrl::fromLocalFile(note));
    QCOMPARE(shell->m_tabs.size(), 2);
    QCOMPARE(shell->m_panes.size(), 1);
    KParts::ReadWritePart *const pdfPart = shell->m_tabs[0].part;
    KParts::ReadWritePart *const notePart = shell->m_tabs[1].part;
    QTest::qWait(300);

    // Escape, and letting go over the tabs, change nothing
    dragTab(shell->m_tabWidget, 1, pointIn(shell->m_tabWidget, 0.8), false);
    QVERIFY(shell->m_dropMark->isVisible());
    QTest::keyClick(shell->m_tabWidget->tabBar(), Qt::Key_Escape);
    QVERIFY(!shell->m_dropMark->isVisible());
    sendMouse(shell->m_tabWidget->tabBar(), QEvent::MouseButtonRelease, pointIn(shell->m_tabWidget, 0.8), Qt::NoButton);
    QCoreApplication::processEvents();
    QCOMPARE(shell->m_panes.size(), 1);
    QVERIFY(!QApplication::overrideCursor());

    // the note goes to the right
    dragTab(shell->m_tabWidget, 1, pointIn(shell->m_tabWidget, 0.8));
    QTRY_COMPARE(shell->m_panes.size(), 2);
    QTest::qWait(300);
    QVERIFY(!QApplication::overrideCursor());
    QVERIFY(!shell->m_dropMark->isVisible());
    QCOMPARE(shell->m_tabs[0].part, pdfPart);
    QCOMPARE(shell->m_tabs[1].part, notePart);
    QCOMPARE(shell->activeTab(), 1);
    QVERIFY(pdfPart->widget()->isVisible() && notePart->widget()->isVisible());
    QVERIFY(equalWidths(shell->m_panes));
    QVERIFY(sidebar->isVisible()); // of the document beside the note

    // touching a side makes it the active one, and nothing moves
    ResizeCounter counter;
    shell->m_panes[0]->installEventFilter(&counter);
    shell->m_panes[1]->installEventFilter(&counter);
    shell->m_splitter->installEventFilter(&counter);
    shell->m_centralStackedWidget->installEventFilter(&counter);
    QWidget *paper = notePart->widget();
    QWidget *viewport = pdfPart->widget()->findChild<QAbstractScrollArea *>(QStringLiteral("okular::pageView"))->viewport();
    for (int i = 0; i < 3; ++i) {
        QTest::mouseClick(viewport, Qt::LeftButton, {}, QPoint(20, 20));
        QCOMPARE(shell->activeTab(), 0);
        QTest::qWait(200);
        QTest::mouseClick(paper, Qt::LeftButton, {}, QPoint(100, 100 + 40 * i));
        QCOMPARE(shell->activeTab(), 1);
        QTest::qWait(200);
        QVERIFY(sidebar->isVisible());
    }
    QCOMPARE(counter.count, 0);
    QVERIFY(notePart->isModified()); // the first touch already draws

    // files from outside: at an edge every one gets a view, all of the same width
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(QStringLiteral(KDESRCDIR "data/file2.pdf"))});
    QTabWidget *left = shell->m_panes[0];
    const QPointF edge = left->mapFromGlobal(pointIn(left, 0.9));
    QDragEnterEvent enter(edge.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(left, &enter);
    QVERIFY(enter.isAccepted());
    QVERIFY(shell->m_dropMark->isVisible());
    QDropEvent drop(edge, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(left, &drop);
    QVERIFY(!shell->m_dropMark->isVisible());
    QCOMPARE(shell->m_panes.size(), 3);
    QCOMPARE(shell->m_tabs[1].part->url().fileName(), QStringLiteral("file2.pdf"));
    QCOMPARE(shell->m_tabs[2].part, notePart);
    QCOMPARE(shell->activeTab(), 1);
    QTest::qWait(300);
    QVERIFY(equalWidths(shell->m_panes));

    // the next tab may be in another view
    shell->activateNextTab();
    QCOMPARE(shell->activeTab(), 2);
    QCOMPARE(shell->m_activePane, shell->m_panes[2]);

    // into the middle of another view: a tab there, and the empty view goes away
    dragTab(shell->m_panes[1], 0, pointIn(shell->m_panes[2], 0.5));
    QTRY_COMPARE(shell->m_panes.size(), 2);
    QCOMPARE(shell->m_panes[1]->count(), 2);
    QCOMPARE(shell->m_tabs[1].part, notePart);
    QCOMPARE(shell->activeTab(), 2);
    QTest::qWait(300);
    QVERIFY(equalWidths(shell->m_panes));

    // a new note opens where the pen was last
    shell->setActiveTab(0);
    shell->newNote();
    QCOMPARE(shell->m_panes[0]->count(), 2);
    QCOMPARE(shell->activeTab(), 1);
    QVERIFY(shell->m_tabs[1].isNote);
    shell->closeTab(1);

    // the first view goes away
    shell->closeTab(0);
    QCOMPARE(shell->m_panes.size(), 1);
    QCOMPARE(shell->m_tabWidget, shell->m_panes[0]);
    QCOMPARE(shell->m_tabs.size(), 2);
    QCOMPARE(shell->m_tabs[0].part, notePart);
    shell->setActiveTab(0);
    QTRY_VERIFY(!sidebar->isVisible()); // a note alone has none
    QVERIFY(!shell->m_emptyToolBar);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// OkularInk: one PDF in two views; what is saved in one appears in the other
void MainShellTest::testSameFileTwice()
{
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("paper.pdf"));
    QVERIFY(QFile::copy(QStringLiteral(KDESRCDIR "data/file2.pdf"), path));
    QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
    Okular::Settings::self()->setShellOpenFileInTabs(true);
    const QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    QCOMPARE(Okular::main({path}, options), Okular::Success);
    Shell *shell = findShell();
    QVERIFY(shell);
    QVERIFY(QTest::qWaitForWindowExposed(shell));
    QVERIFY(shell->m_showTwiceAction->isEnabled());
    shell->m_showTwiceAction->trigger();
    QCOMPARE(shell->m_panes.size(), 2);
    QCOMPARE(shell->m_tabs[0].part->url(), shell->m_tabs[1].part->url());
    Okular::Part *first = dynamic_cast<Okular::Part *>(shell->m_tabs[0].part);
    Okular::Part *second = dynamic_cast<Okular::Part *>(shell->m_tabs[1].part);
    QVERIFY(first && second);
    QTest::qWait(300);
    QVERIFY(equalWidths(shell->m_panes));

    // dragging its only tab to the edge does the same
    dragTab(shell->m_panes[1], 0, pointIn(shell->m_panes[1], 0.8));
    QTRY_COMPARE(shell->m_panes.size(), 3);
    shell->closeTab(2);
    QCOMPARE(shell->m_panes.size(), 2);

    Okular::TextAnnotation *annotation = new Okular::TextAnnotation();
    annotation->setBoundingRectangle(Okular::NormalizedRect(0.1, 0.1, 0.15, 0.15));
    annotation->setContents(QStringLiteral("seen on both sides"));
    partDocument(first)->addPageAnnotation(0, annotation);
    QVERIFY(first->isModified());
    QCOMPARE(partDocument(second)->page(0)->annotations().size(), 0);
    QVERIFY(first->save());
    QVERIFY(!first->isModified());
    QTRY_COMPARE_WITH_TIMEOUT(partDocument(second)->page(0)->annotations().size(), 1, 10000);
    QVERIFY(!second->isModified());
}

// OkularInk: F2 or a double click on the tab
void MainShellTest::testRenameNote()
{
    QTemporaryDir dir;
    const auto path = [&dir](const QString &name) { return dir.filePath(name + QStringLiteral(".okink.json")); };
    for (const QString &name : {QStringLiteral("Note 1"), QStringLiteral("Other")}) {
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"version":1,"strokes":[],"items":[]})");
    }
    Okular::Settings::self()->setShellOpenFileInTabs(true);
    const QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    QCOMPARE(Okular::main({QStringLiteral(KDESRCDIR "data/file1.pdf")}, options), Okular::Success);
    Shell *shell = findShell();
    QVERIFY(shell);
    QVERIFY(QTest::qWaitForWindowExposed(shell));
    QVERIFY(!shell->m_renameAction->isEnabled());
    shell->openUrl(QUrl::fromLocalFile(path(QStringLiteral("Note 1"))));
    QVERIFY(shell->m_renameAction->isEnabled());
    QCOMPARE(shell->m_renameAction->shortcut(), QKeySequence(Qt::Key_F2));
    KParts::ReadWritePart *const part = shell->m_tabs[1].part;
    QTabBar *bar = shell->m_tabWidget->tabBar();

    // F2, with something drawn that is not saved yet
    QTest::mouseClick(part->widget(), Qt::LeftButton, {}, QPoint(100, 100));
    QVERIFY(part->isModified());
    shell->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(shell));
    QTest::keyClick(part->widget(), Qt::Key_F2);
    QVERIFY(shell->m_renameEdit);
    QCOMPARE(shell->m_renameEdit->text(), QStringLiteral("Note 1"));
    QTest::keyClicks(shell->m_renameEdit, QStringLiteral("Rules"));
    QTest::keyClick(shell->m_renameEdit, Qt::Key_Return);
    QVERIFY(!shell->m_renameEdit);
    QCOMPARE(part->url(), QUrl::fromLocalFile(path(QStringLiteral("Rules"))));
    QVERIFY(QFile::exists(path(QStringLiteral("Rules"))));
    QVERIFY(!QFile::exists(path(QStringLiteral("Note 1"))));
    QCOMPARE(bar->tabText(1), QStringLiteral("Rules.okink.json"));
    QVERIFY(!part->isModified());

    // it goes on saving into the renamed file
    QMetaObject::invokeMethod(part, "setAutosaveTimes", Q_ARG(int, 50), Q_ARG(int, 100));
    QTest::mouseClick(part->widget(), Qt::LeftButton, {}, QPoint(200, 200));
    QVERIFY(part->isModified());
    QTRY_VERIFY(!part->isModified());
    QVERIFY(!QFile::exists(path(QStringLiteral("Note 1"))));

    // double click, and Escape changes nothing
    const auto doubleClick = [bar](int index) {
        const QPoint pos = bar->tabRect(index).center();
        QTest::mouseClick(bar, Qt::LeftButton, {}, pos);
        QTest::mouseDClick(bar, Qt::LeftButton, {}, pos);
    };
    doubleClick(0);
    QVERIFY(!shell->m_renameEdit); // a document
    doubleClick(1);
    QVERIFY(shell->m_renameEdit);
    QVERIFY(shell->m_renameEdit->isVisible());
    QTest::keyClicks(shell->m_renameEdit, QStringLiteral("Nothing"));
    QTest::keyClick(shell->m_renameEdit, Qt::Key_Escape);
    QVERIFY(!shell->m_renameEdit);
    QVERIFY(QFile::exists(path(QStringLiteral("Rules"))));

    // names that are not possible
    for (const QString &name : {QStringLiteral("Other"), QStringLiteral("a/b"), QStringLiteral("what?"), QStringLiteral("nul"), QStringLiteral(" ")}) {
        QString error;
        QMetaObject::invokeMethod(part, "renameNote", Q_RETURN_ARG(QString, error), Q_ARG(QString, name));
        QVERIFY2(!error.isEmpty(), qPrintable(name));
    }
    QCOMPARE(part->url(), QUrl::fromLocalFile(path(QStringLiteral("Rules"))));

    // going on writing takes the name as it is
    doubleClick(1);
    QTest::keyClicks(shell->m_renameEdit, QStringLiteral("Rules 2"));
    part->widget()->setFocus();
    QVERIFY(!shell->m_renameEdit);
    QVERIFY(QFile::exists(path(QStringLiteral("Rules 2"))));

    // a pen does not take the focus; the stroke it begins is kept
    doubleClick(1);
    QTest::keyClicks(shell->m_renameEdit, QStringLiteral("Rules 3"));
    part->widget()->setFocusPolicy(Qt::NoFocus);
    QTest::mouseClick(part->widget(), Qt::LeftButton, {}, QPoint(300, 200));
    QVERIFY(!shell->m_renameEdit);
    QVERIFY(QFile::exists(path(QStringLiteral("Rules 3"))));
    QVERIFY(part->isModified());

    // closing the tab ends it too
    doubleClick(1);
    QTest::keyClicks(shell->m_renameEdit, QStringLiteral("Rules 4"));
    shell->closeTab(1);
    QVERIFY(!shell->m_renameEdit);
    QVERIFY(QFile::exists(path(QStringLiteral("Rules 4"))));
    QCOMPARE(shell->m_tabs.size(), 1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void MainShellTest::testSessionRestore_data()
{
    QTest::addColumn<QStringList>("paths");
    QTest::addColumn<QString>("options");
    QTest::addColumn<bool>("useTabsOpen");
    QTest::addColumn<bool>("useTabsRestore");

    QStringList oneDocPaths(QStringLiteral(KDESRCDIR "data/file1.pdf"));
    QStringList twoDocPaths(oneDocPaths);
    twoDocPaths << QStringLiteral(KDESRCDIR "data/formSamples.pdf");

    const QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());

    QTest::newRow("1 doc, 1 window, tabs") << oneDocPaths << options << true << true;
    QTest::newRow("2 docs, 1 window, tabs") << twoDocPaths << options << true << true;
    QTest::newRow("2 docs, 2 windows, tabs") << twoDocPaths << options << false << true;
    QTest::newRow("2 docs, 2 windows, no tabs") << twoDocPaths << options << false << false;
    QTest::newRow("2 docs, 1 window, no tabs") << twoDocPaths << options << true << false;
}

void MainShellTest::testSessionRestore()
{
    QFETCH(QStringList, paths);
    QFETCH(QString, options);
    QFETCH(bool, useTabsOpen);
    QFETCH(bool, useTabsRestore);

    Okular::Settings::self()->setShellOpenFileInTabs(useTabsOpen);

    Okular::Status status = Okular::main(paths, options);
    QCOMPARE(status, Okular::Success);

    // Gather some information about the state
    // Verify that the correct number of windows/tabs were opened
    QList<Shell *> shells = getShells();
    QVERIFY(!shells.isEmpty());
    int numDocs = 0;
    for (Shell *shell : std::as_const(shells)) {
        QVERIFY(QTest::qWaitForWindowExposed(shell));
        numDocs += shell->m_tabs.size();
    }

    QCOMPARE(numDocs, paths.size());
    QCOMPARE(shells.size(), useTabsOpen ? 1 : paths.size());
    QTest::qWait(100);

    // Simulate session shutdown. The actual shutdown path comes through
    // QSessionManager XSMP handlers, then KApplication::commitData/saveState,
    // then KMWSessionManager::commitData/saveState. Without simulating an X
    // session manager, the best we can do here is to make a temporary Config
    // and call KMainWindows save functions directly.
    QTemporaryFile configFile;
    QVERIFY(configFile.open());

    int numWindows = 0;
    { // Scope for config so that we can reconstruct from file
        KConfig config(configFile.fileName(), KConfig::SimpleConfig);
        for (Shell *shell : std::as_const(shells)) {
            shell->savePropertiesInternal(&config, ++numWindows);
            // Windows aren't necessarily closed on shutdown, but we'll use
            // this as a way to trigger the destructor code, which is normally
            // connected to the aboutToQuit signal
            shell->close();
        }
    }

    // Wait for shells to delete themselves. QTest::qWait doesn't do deferred
    // deletions so we'll set up a full event loop to do that.
    QEventLoop eventLoop;
    QTimer::singleShot(100, &eventLoop, &QEventLoop::quit);
    eventLoop.exec(QEventLoop::AllEvents);
    // Sometimes the event loop is not enough, so try a bit more to get deferred delete happen
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    shells = getShells();
    QCOMPARE(shells.size(), 0);

    Okular::Settings::self()->setShellOpenFileInTabs(useTabsRestore);

    // Simulate session restore. We can't call KMainWindow::restore() directly
    // because it asks for info from the session manager, which doesn't know
    // about our temporary config. But the logic here mostly mirrors restore().
    KConfig config(configFile.fileName(), KConfig::SimpleConfig);
    for (int i = 1; i <= numWindows; ++i) {
        Shell *shell = new Shell;
        shell->readPropertiesInternal(&config, i);
        shell->show();
    }

    // Verify that the restore state is reasonable
    shells = getShells();
    QVERIFY(!shells.isEmpty());
    numDocs = 0;
    for (Shell *shell : std::as_const(shells)) {
        QVERIFY(QTest::qWaitForWindowExposed(shell));
        numDocs += shell->m_tabs.size();
    }

    QCOMPARE(numDocs, paths.size());
    QCOMPARE(shells.size(), useTabsRestore ? numWindows : paths.size());
}

void MainShellTest::testOpenInvalidFiles_data()
{
    QTest::addColumn<QList<QUrl>>("files");
    QTest::addColumn<QString>("options");

    QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
    QUrl validFile1 = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/file1.pdf"), ShellUtils::qfileExistFunc(), QString());
    QUrl validFile2 = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/file2.pdf"), ShellUtils::qfileExistFunc(), QString());
    QUrl invalidFile = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/non-existing-doc.pdf"), ShellUtils::qfileExistFunc(), QString());

    QList<QUrl> firstCase {invalidFile, validFile1, validFile2};
    QList<QUrl> secondCase {validFile1, validFile2, invalidFile};

    QTest::newRow("opening the invalid file first") << firstCase << options;
    QTest::newRow("opening the valids file first") << secondCase << options;
}

void MainShellTest::testOpenInvalidFiles()
{
    QFETCH(QList<QUrl>, files);
    QFETCH(QString, options);

    /*
     *  The purpose of this test is to verify that when we open an invalid file, no tab is created in the
     * shell.
     *
     */

    Okular::Settings::self()->setShellOpenFileInTabs(true);
    Okular::Status status = Okular::main(QStringList(), options);
    QCOMPARE(status, Okular::Success);

    Shell *shell = findShell();
    QVERIFY(shell);

    /*
     *  We need to make sure that the KrecentFilesAction is empty before starting, because we will also test that
     * the file gets removed from the recent documents
     *
     */
    shell->m_recent->clear();

    QScopedPointer<TestingUtils::CloseDialogHelper> closeDialogHelper {new TestingUtils::CloseDialogHelper(QDialogButtonBox::StandardButton::Ok)};

    for (const QUrl &file : files) {
        shell->openUrl(file);
    }

    QList<QUrl> recentFiles = shell->m_recent->urls();

    QVERIFY(shell->m_tabs.size() == 2);
    QVERIFY(shell->m_tabWidget->tabBar()->isVisible());

    QVERIFY(!shell->m_tabWidget->tabIcon(0).isNull());
    QVERIFY(!shell->m_tabWidget->tabIcon(1).isNull());

    QVERIFY(recentFiles.size() == 2);
}

void MainShellTest::testOpenTheSameFileSeveralTimes()
{
    QString options = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());

    Okular::Settings::self()->setShellOpenFileInTabs(true);
    Okular::Status status = Okular::main(QStringList(), options);
    QCOMPARE(status, Okular::Success);

    Shell *shell = findShell();
    QVERIFY(shell);

    QUrl file1 = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/file1.pdf"), ShellUtils::qfileExistFunc(), QString());
    QUrl file2 = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/file2.pdf"), ShellUtils::qfileExistFunc(), QString());
    QUrl file3 = ShellUtils::urlFromArg(QStringLiteral(KDESRCDIR "data/formattest.pdf"), ShellUtils::qfileExistFunc(), QString());

    shell->openUrl(file1);
    shell->openUrl(file2);
    shell->openUrl(file2);

    QVERIFY(shell->m_tabs.size() == 2);

    QVERIFY(shell->m_tabWidget->currentIndex() == 1);

    Okular::Settings::self()->setSwitchToTabIfOpen(false);

    shell->openUrl(file2);

    QVERIFY(shell->m_tabs.size() == 3);

    shell->openUrl(file3);
    QVERIFY(shell->m_tabWidget->currentIndex() == 3);

    QVERIFY(shell->m_tabs.size() == 4);

    Okular::Settings::self()->setSwitchToTabIfOpen(true);
}

void MainShellTest::testMiddleButtonCloseUndo()
{
    const QStringList paths = {QStringLiteral(KDESRCDIR "data/file1.pdf"), QStringLiteral(KDESRCDIR "data/file2.pdf")};
    QString serializedOptions;
    serializedOptions = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());

    Okular::Settings::self()->setShellOpenFileInTabs(true);
    Okular::Status status = Okular::main(paths, serializedOptions);
    QCOMPARE(status, Okular::Success);
    Shell *s = findShell();
    QVERIFY(s);

    QCOMPARE(s->m_tabWidget->count(), paths.size());
    // Close a tab using middle key
    QWidget *firstTab = s->m_tabWidget->tabBar()->tabButton(0, QTabBar::RightSide);
    QVERIFY(firstTab);
    QTest::mouseClick(firstTab, Qt::MiddleButton);
    QCOMPARE(s->m_tabWidget->count(), paths.size() - 1);
    // Undo tab close
    s->undoCloseTab();
    QCOMPARE(s->m_tabWidget->count(), paths.size());
}

QTEST_MAIN(MainShellTest)
#include "mainshelltest.moc"
