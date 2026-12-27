/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2003 Benjamin Meyer <benjamin@csh.rit.edu>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003 Luboš Luňák <l.lunak@kde.org>
    SPDX-FileCopyrightText: 2004 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2004 Albert Astals Cid <aacid@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef _OKULAR_SHELL_H_
#define _OKULAR_SHELL_H_

#include "config-okular.h"
#include <QAction>
#include <QList>
#include <QMimeDatabase>
#include <QMimeType>
#include <QPointer>
#include <kparts/mainwindow.h>
#include <kparts/readwritepart.h>

#if HAVE_DBUS
#include <QDBusAbstractAdaptor> // for Q_NOREPLY
#else
#define Q_NOREPLY
#endif
#include <QStackedWidget>

#include "welcomescreen.h"

class Sidebar;
class KRecentFilesAction;
class KToggleAction;
class QLineEdit;
class QSplitter;
class QTabWidget;
class QToolBar;
class PaneWatcher;
class KPluginFactory;

/**
 * This is the application "Shell".  It has a menubar and a toolbar
 * but relies on the "Part" to do all the real work.
 *
 * @short Application Shell
 * @author Wilco Greven <greven@kde.org>
 * @version 0.1
 */
class Shell : public KParts::MainWindow
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.okular")

    friend class MainShellTest;
    friend class AnnotationToolBarTest;

public:
    /**
     * Constructor
     */
    explicit Shell(const QString &serializedOptions = QString());

    /**
     * Default Destructor
     */
    ~Shell() override;

    QSize sizeHint() const override;

    /**
     * Returns false if Okular component wasn't found
     **/
    bool isValid() const;

    bool openDocument(const QUrl &url, const QString &serializedOptions);
    void offerNoteDrafts(); ///< OkularInk: after a crash

public Q_SLOTS:
    Q_SCRIPTABLE Q_NOREPLY void tryRaise(const QString &startupId);
    Q_SCRIPTABLE bool openDocument(const QString &urlString, const QString &serializedOptions = QString());
    Q_SCRIPTABLE bool canOpenDocs(int numDocs, int desktop);

protected:
    /**
     * This method is called when it is time for the app to save its
     * properties for session management purposes.
     */
    void saveProperties(KConfigGroup &) override;

    /**
     * This method is called when this app is restored.  The KConfig
     * object points to the session management config file that was saved
     * with @ref saveProperties
     */
    void readProperties(const KConfigGroup &) override;

    void readSettings();
    void writeSettings();
    void setFullScreen(bool);

    using KParts::MainWindow::setCaption;
    void setCaption(const QString &caption) override;

    bool queryClose() override;

    void showEvent(QShowEvent *event) override;
    void keyPressEvent(QKeyEvent *) override;

private Q_SLOTS:
    void fileOpen();
    void newNote(); // OkularInk
    void slotNoteSaveState(const QString &problem); // OkularInk

    void slotUpdateFullScreen();
    void slotShowMenubar();

    void openUrl(const QUrl &url, const QString &serializedOptions = QString());
    void showOpenRecentMenu();
    void closeUrl();
    void print();
    void setPrintEnabled(bool enabled);
    void setCloseEnabled(bool enabled);
    void setTabIcon(const QMimeType &mimeType);
    void handleDroppedUrls(const QList<QUrl> &urls);
    void triggerUpdateRecentItems(const int maxItems);

    /**
     * Opens of a newly signed file
     *
     * This is separated out from the "normal" open url
     * to be allowed to have different rules for this
     * (rules could be open in tab, open in new window, replace
     * current document)
     *
     * \param filePath path to signed file
     * \param pageNumber page to show (1-indexed)
     */
    void openNewlySignedFile(const QString &path, int pageNumber);

    // Tab event handlers
    void setActiveTab(int tab);
    void closeTab(int tab);
    void activateNextTab();
    void activatePrevTab();
    void undoCloseTab();
    void moveTabData(int from, int to);

    void slotFitWindowToPage(const QSize pageViewSize, const QSize pageSize);

    void hideWelcomeScreen();
    void showWelcomeScreen();
    void refreshRecentsOnWelcomeScreen();

    void forgetRecentItem(QUrl const &url);

Q_SIGNALS:
    void moveSplitter(int sideWidgetSize);

private:
    void saveRecents();
    void setupAccel();
    void setupActions();
    void openNewTab(const QUrl &url, const QString &serializedOptions);
    void applyOptionsToPart(QObject *part, const QString &serializedOptions);
    void connectPart(const KParts::ReadWritePart *part, bool isNote);
    // OkularInk: tabs hold either the Okular part or a note canvas
    KParts::ReadWritePart *addNote();
    int appendTab(bool isNote, const QString &title, QTabWidget *pane = nullptr); ///< without a pane: the active one
    int replaceTabPart(int tab, bool isNote);
    void removeTab(int tab);
    void updateTabBar();
    bool isPlaceholder(int tab) const;
    bool opensNewFilesInTabs(int tab) const;
    QStringList documentMimeTypes();
    int findTabIndex(QObject *sender) const;
    int findTabIndex(const QUrl &url) const;
    void readRecentFilesSettings();

    // OkularInk: tabs side by side
    struct DropZone {
        QPointer<QTabWidget> pane;
        int side = 0; ///< -1 a new view on its left, 1 on its right, 0 a tab in it
    };
    QTabWidget *createPane();
    QTabWidget *addPane(QTabWidget *neighbour, int side);
    void removePane(QTabWidget *pane);
    void panesChanged();
    int firstTab(const QTabWidget *pane) const;
    QTabWidget *paneOf(int tab) const;
    int tabInPane(int tab) const;
    int activeTab() const;
    int visibleDocument();
    void keepToolBarRow(bool keep);
    void moveTab(int tab, QTabWidget *target);
    void showTwice(int tab, int side);
    void openInNewPane(const QUrl &url, QTabWidget *neighbour, int side);
    void dropUrls(const QList<QUrl> &urls, const DropZone &zone);
    void dropTab(KParts::ReadWritePart *part, const DropZone &zone);
    DropZone dropZoneAt(QPoint globalPos, const QTabWidget *source) const;
    void showDropZone(const DropZone &zone);
    bool tabBarEvent(QTabWidget *pane, QEvent *event);
    void startRename(int tab);
    void endRename(bool byEnter);
    void watchPresses();

private:
    void reloadAllXML();
    bool eventFilter(QObject *obj, QEvent *event) override;

    KPluginFactory *m_partFactory;
    KRecentFilesAction *m_recent;
    QStringList m_fileformats;
    bool m_fileformatsscanned;
    QAction *m_printAction;
    QAction *m_closeAction;
    KToggleAction *m_fullScreenAction;
    KToggleAction *m_showMenuBarAction;
    bool m_menuBarWasShown, m_toolBarWasShown;
    bool m_annotationToolBarBreak = true; // OkularInk: whether it has a row of its own
    bool m_unique;
    QTabWidget *m_tabWidget; ///< OkularInk: always the first of m_panes
    QList<QTabWidget *> m_panes; ///< OkularInk: from left to right, only empty while something is moved
    QTabWidget *m_activePane = nullptr;
    QSplitter *m_splitter = nullptr;
    QWidget *m_dropMark = nullptr;
    PaneWatcher *m_paneWatcher = nullptr;
    QPointer<KParts::ReadWritePart> m_pressedTab;
    QPointer<KParts::ReadWritePart> m_lastDocument;
    bool m_draggingTab = false;
    bool m_endingTabMove = false;
    bool m_changingPanes = false;
    QToolBar *m_emptyToolBar = nullptr;
    Qt::ToolBarArea m_annotationToolBarArea = Qt::TopToolBarArea;
    int m_annotationToolBarHeight = 0;
    QAction *m_showTwiceAction = nullptr;
    QAction *m_renameAction = nullptr;
    QPointer<QLineEdit> m_renameEdit; ///< over the tab of the note that gets another name
    QPointer<KParts::ReadWritePart> m_renamedPart;
    KToggleAction *m_openInTab;
    WelcomeScreen *m_welcomeScreen;
    QStackedWidget *m_centralStackedWidget;
    Sidebar *m_sidebar = nullptr;
    // OkularInk: notes alone have no sidebar; this is what the other tabs get back
    bool m_noteActive = false;
    bool m_sidebarWanted = true;

    struct TabState {
        explicit TabState(KParts::ReadWritePart *p)
            : part(p)
            , printEnabled(false)
            , closeEnabled(false)
        {
        }
        KParts::ReadWritePart *part;
        bool isNote = false; // OkularInk
        bool printEnabled;
        bool closeEnabled;
    };
    QList<TabState> m_tabs;
    QList<QUrl> m_closedTabUrls;
    QAction *m_nextTabAction;
    QAction *m_prevTabAction;
    QAction *m_undoCloseTab;
    QAction *m_showSidebarAction = nullptr;
    QAction *m_lockSidebarAction = nullptr;

    bool m_isValid;
};

#endif

// vim:ts=2:sw=2:tw=78:et
