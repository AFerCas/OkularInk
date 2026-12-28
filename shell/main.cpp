/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2003 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003-2007 Albert Astals Cid <aacid@kde.org>
    SPDX-FileCopyrightText: 2004 Andy Goossens <andygoossens@telenet.be>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "shell.h"

#include "aboutdata.h"
#include "okular_main.h"
#include "shellutils.h"
#include <KAboutData>
#include <KIconTheme>
#include <KLocalizedString>
#include <KMessageBox>
#include <KWindowSystem>
#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFileOpenEvent>
#include <QIcon> // OkularInk
#include <QObject>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QUrl> // OkularInk
#include <QtGlobal>

#include <utility> // OkularInk

#define HAVE_STYLE_MANAGER __has_include(<KStyleManager>)
#if HAVE_STYLE_MANAGER
#include <KStyleManager>
#endif

// OkularInk
#ifdef Q_OS_WIN
#include <windows.h>

#include <shobjidl.h>
#endif

/**
 * Event handler for macOS file opening via QFileOpenEvent.
 * Should not do anything on Windows/Linux as QFileOpenEvent is never fired there.
 */

class FileOpenEventHandler : public QObject
{
    Q_OBJECT
public:
    // OkularInk: the file the program was started with arrives before the window is ready, it waits here until then
    void openWaiting()
    {
        m_ready = true;
        const QList<QUrl> urls = std::exchange(m_waiting, {});
        for (const QUrl &url : urls) {
            open(url);
        }
    }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override
    {
        if (event->type() == QEvent::FileOpen) {
            auto *foe = static_cast<QFileOpenEvent *>(event);
            // OkularInk
            if (!m_ready) {
                m_waiting.append(foe->url());
                return true;
            }
            return open(foe->url());
        }
        return QObject::eventFilter(obj, event);
    }

private:
    bool open(const QUrl &url)
    {
        // Find existing Shell window
        const auto widgets = QApplication::topLevelWidgets();
        for (QWidget *widget : widgets) {
            if (Shell *shell = qobject_cast<Shell *>(widget)) {
                QString serializedOptions = ShellUtils::serializeOptions(false, false, false, false, false, QString(), QString(), QString());
                shell->openDocument(url, serializedOptions);
                shell->raise();
                shell->activateWindow();
                return true;
            }
        }
        return false;
    }

    bool m_ready = false; // OkularInk
    QList<QUrl> m_waiting; // OkularInk
};

int main(int argc, char **argv)
{
    /**
     * trigger initialisation of proper icon theme
     */
#if KICONTHEMES_VERSION >= QT_VERSION_CHECK(6, 3, 0)
    KIconTheme::initTheme();
#endif

    // OkularInk: AA_CompressTabletEvents is not set, fast handwriting needs every pen point

#ifdef Q_OS_WIN
    // OkularInk: own taskbar group and icon, separate from an installed Okular
    SetCurrentProcessExplicitAppUserModelID(L"OkularInk.OkularInk");
#endif

    QApplication app(argc, argv);

    // OkularInk: the pen icons are built in (see icons/okularink.qrc)
    QIcon::setFallbackSearchPaths(QIcon::fallbackSearchPaths() << QStringLiteral(":/icons/hicolor/scalable/actions"));
#ifdef Q_OS_WIN
    QIcon::setThemeSearchPaths(QIcon::themeSearchPaths() << QCoreApplication::applicationDirPath() + QStringLiteral("/data/icons"));
#endif

    /**
     * Install event filter to handle macOS file opening.
     * This enables double-click and "Open With" on macOS.
     */
    FileOpenEventHandler eventHandler;
    app.installEventFilter(&eventHandler);
    KLocalizedString::setApplicationDomain("okular");

#if HAVE_STYLE_MANAGER
    /**
     * trigger initialisation of proper application style
     */
    KStyleManager::initStyle();
#else
    /**
     * For Windows and macOS: use Breeze if available
     * Of all tested styles that works the best for us
     */
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QApplication::setStyle(QStringLiteral("breeze"));
#endif
#endif

    KAboutData aboutData = okularAboutData();
    KAboutData::setApplicationData(aboutData);
    // set icon for shells which do not use desktop file metadata
    // OkularInk: built in, so it does not depend on the icon theme
    QIcon windowIcon;
    for (const int size : {16, 22, 32, 48, 64, 128, 256}) {
        windowIcon.addFile(QStringLiteral(":/okularink/%1-apps-okularink.png").arg(size), QSize(size, size));
    }
    QApplication::setWindowIcon(windowIcon);

    // OkularInk: no KCrash::initialize(), crash reports of this fork must not reach KDE

    QCommandLineParser parser;
    // The KDE4 version accepted flags such as -unique with a single dash -> preserve compatibility
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
    aboutData.setupCommandLine(&parser);

    parser.addOption(QCommandLineOption({QStringLiteral("p"), QStringLiteral("page")}, i18n("Page of the document to be shown"), QStringLiteral("number")));
    parser.addOption(QCommandLineOption({QStringLiteral("presentation")}, i18n("Start the document in presentation mode")));
    parser.addOption(QCommandLineOption({QStringLiteral("print")}, i18n("Start with print dialog")));
    parser.addOption(QCommandLineOption({QStringLiteral("print-and-exit")}, i18n("Start with print dialog and exit after printing")));
    parser.addOption(QCommandLineOption({QStringLiteral("unique")}, i18n("\"Unique instance\" control")));
    parser.addOption(QCommandLineOption({QStringLiteral("noraise")}, i18n("Not raise window")));
    parser.addOption(QCommandLineOption({QStringLiteral("find")}, i18n("Find a string on the text"), QStringLiteral("string")));
    parser.addOption(QCommandLineOption({QStringLiteral("editor-cmd")}, i18n("Sets the external editor command"), QStringLiteral("string")));
    parser.addPositionalArgument(QStringLiteral("urls"), i18n("Documents to open. Specify '-' to read from stdin."));

    parser.process(app);
    aboutData.processCommandLine(&parser);

    // see if we are starting with session management
    if (app.isSessionRestored()) {
        kRestoreMainWindows<Shell>();
    } else {
        // no session.. just start up normally
        QStringList paths;
        for (int i = 0; i < parser.positionalArguments().count(); ++i) {
            paths << parser.positionalArguments().at(i);
        }
        Okular::Status status = Okular::main(paths, ShellUtils::serializeOptions(parser));
        switch (status) {
        case Okular::Error:
            return -1;
        case Okular::AttachedOtherProcess:
            return 0;
        case Okular::Success:
            // Do nothing
            break;
        }
    }

    // OkularInk: new notes an earlier run could not save
    QTimer::singleShot(0, &app, []() {
        const QWidgetList windows = QApplication::topLevelWidgets();
        for (QWidget *window : windows) {
            if (Shell *shell = qobject_cast<Shell *>(window)) {
                shell->offerNoteDrafts();
                break;
            }
        }
    });

    // OkularInk: once the event loop runs, the window is complete
    QTimer::singleShot(0, &eventHandler, &FileOpenEventHandler::openWaiting);

    return app.exec();
}
#include "main.moc"
