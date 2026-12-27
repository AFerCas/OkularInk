/*
    SPDX-FileCopyrightText: 2002 Wilco Greven <greven@kde.org>
    SPDX-FileCopyrightText: 2002 Chris Cheney <ccheney@cheney.cx>
    SPDX-FileCopyrightText: 2003 Benjamin Meyer <benjamin@csh.rit.edu>
    SPDX-FileCopyrightText: 2003-2004 Christophe Devriese <Christophe.Devriese@student.kuleuven.ac.be>
    SPDX-FileCopyrightText: 2003 Laurent Montel <montel@kde.org>
    SPDX-FileCopyrightText: 2003-2004 Albert Astals Cid <aacid@kde.org>
    SPDX-FileCopyrightText: 2003 Luboš Luňák <l.lunak@kde.org>
    SPDX-FileCopyrightText: 2003 Malcolm Hunter <malcolm.hunter@gmx.co.uk>
    SPDX-FileCopyrightText: 2004 Dominique Devriese <devriese@kde.org>
    SPDX-FileCopyrightText: 2004 Dirk Mueller <mueller@kde.org>

    Work sponsored by the LiMux project of the city of Munich:
    SPDX-FileCopyrightText: 2017 Klarälvdalens Datakonsult AB a KDAB Group company <info@kdab.com>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#include "shell.h"

// qt/kde includes
#include <KActionCollection>
#include <KConfigGroup>
#include <KIO/Global>
#include <KLocalizedString>
#include <KMessageBox>
#include <KPluginFactory>
#include <KRecentFilesAction>
#include <KSharedConfig>
#include <KStandardAction>
#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
#include <KStartupInfo>
#include <KWindowInfo>
#endif
#include <KToggleFullScreenAction>
#include <KToolBar>
#include <KUrlMimeData>
#include <KWindowSystem>
#include <KXMLGUIFactory>
#include <QApplication>
#if HAVE_DBUS
#include <QDBusConnection>
#endif // HAVE_DBUS
#include <QDockWidget>
#include <QDragMoveEvent>
#include <QFileDialog>
#include <QJsonArray>
#include <QLineEdit>
#include <QMenuBar>
#include <QMimeData>
#include <QObject>
#include <QPainter>
#include <QPointer>
#include <QScreen>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>

// local includes
#include "../interfaces/viewerinterface.h"
#include "canvaspartfactory.h" // OkularInk
#include "notedraft.h" // OkularInk
#include "notelink.h" // OkularInk
#include "toolbararrow.h" // OkularInk
#include "kdocumentviewer.h"
#include "shellutils.h"

static const char *shouldShowMenuBarComingFromFullScreen = "shouldShowMenuBarComingFromFullScreen";
static const char *shouldShowToolBarComingFromFullScreen = "shouldShowToolBarComingFromFullScreen";

static const char *const SESSION_URL_KEY = "Urls";
static const char *const SESSION_TAB_KEY = "ActiveTab";

static constexpr char SIDEBAR_LOCKED_KEY[] = "LockSidebar";
static constexpr char SIDEBAR_VISIBLE_KEY[] = "ShowSidebar";

static inline QString DesktopEntryGroupKey()
{
    return QStringLiteral("Desktop Entry");
}
static inline QString RecentFilesGroupKey()
{
    return QStringLiteral("Recent Files");
}
static inline QString GeneralGroupKey()
{
    return QStringLiteral("General");
}

// OkularInk
static QIcon noteIcon()
{
    return QIcon::fromTheme(QStringLiteral("okularink-fountain"), QIcon::fromTheme(QStringLiteral("draw-freehand")));
}

// OkularInk: KDE sees notes as plain JSON, so the file name decides
static bool isNoteUrl(const QUrl &url)
{
    return url.fileName().endsWith(QLatin1String(".okink.json"), Qt::CaseInsensitive);
}

class ResizableStackedWidget : public QStackedWidget
{
    Q_OBJECT

public:
    QSize sizeHint() const override
    {
        return currentWidget()->sizeHint();
    }
    QSize minimumSizeHint() const override
    {
        return currentWidget()->minimumSizeHint();
    }
};

/**
 * Groups sidebar containers in a QDockWidget.
 *
 * This control groups all the sidebar containers provided by each tab (the Part object),
 * allowing the user to dock it to the left and right sides of the window,
 * or detach it from the window altogether.
 */
class Sidebar : public QDockWidget
{
    Q_OBJECT

public:
    explicit Sidebar(QWidget *parent = nullptr)
        : QDockWidget(parent)
    {
        setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
        setFeatures(defaultFeatures());

        m_stackedWidget = new QStackedWidget;
        setWidget(m_stackedWidget);
        // It seems that without requesting a specific minimum size, Qt
        // somehow calculates a (0,-1) minimum size, and then Qt gets angry
        // that negative sizes is not possible.
        setMinimumSize(10, 10);
    }

    bool isLocked() const
    {
        return features().testFlag(NoDockWidgetFeatures);
    }

    void setLocked(bool locked)
    {
        setFeatures(locked ? NoDockWidgetFeatures : defaultFeatures());

        // show titlebar only if not locked
        if (locked) {
            if (!m_dumbTitleWidget) {
                m_dumbTitleWidget = new QWidget;
            }
            setTitleBarWidget(m_dumbTitleWidget);
        } else {
            setTitleBarWidget(nullptr);
        }
    }

    int indexOf(QWidget *widget) const
    {
        return m_stackedWidget->indexOf(widget);
    }

    void addWidget(QWidget *widget)
    {
        m_stackedWidget->addWidget(widget);
    }

    void removeWidget(QWidget *widget)
    {
        m_stackedWidget->removeWidget(widget);
    }

    void setCurrentWidget(QWidget *widget)
    {
        m_stackedWidget->setCurrentWidget(widget);
    }

private:
    static DockWidgetFeatures defaultFeatures()
    {
        DockWidgetFeatures dockFeatures = DockWidgetClosable | DockWidgetMovable;
        if (!KWindowSystem::isPlatformWayland()) { // TODO : Remove this check when QTBUG-87332 is fixed
            dockFeatures |= DockWidgetFloatable;
        }

        return dockFeatures;
    }

    QStackedWidget *m_stackedWidget = nullptr;
    QWidget *m_dumbTitleWidget = nullptr;
};

// OkularInk: shows where a dragged tab or file will go
class DropMark : public QWidget
{
    Q_OBJECT

public:
    explicit DropMark(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents); // also makes drag and drop look through it
        hide();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        QColor color = palette().color(QPalette::Highlight);
        painter.setPen(QPen(color, 2));
        color.setAlpha(70);
        painter.setBrush(color);
        painter.drawRect(rect().adjusted(1, 1, -1, -1));
    }
};

// OkularInk: tells which view is touched before the view itself hears of it, so that menus and tools are its own
class PaneWatcher : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TabletPress || event->type() == QEvent::TouchBegin) {
            if (QWidget *widget = qobject_cast<QWidget *>(object)) {
                Q_EMIT pressed(widget);
            }
        }
        return false;
    }

Q_SIGNALS:
    void pressed(QWidget *widget);
};

Shell::Shell(const QString &serializedOptions)
    : KParts::MainWindow()
    , m_menuBarWasShown(true)
    , m_toolBarWasShown(true)
    , m_isValid(true)
{
    setObjectName(QStringLiteral("okular::Shell#"));
    setContextMenuPolicy(Qt::NoContextMenu);
    // otherwise .rc file won't be found by unit test
    setComponentName(QStringLiteral("okular"), QString());
    // set the shell's ui resource file
    setXMLFile(QStringLiteral("shell.rc"));
    m_fileformatsscanned = false;
    m_showMenuBarAction = nullptr;
    // this routine will find and load our Part.  it finds the Part by
    // name which is a bad idea usually.. but it's alright in this
    // case since our Part is made for this Shell

    const auto result = KPluginFactory::loadFactory(KPluginMetaData(QStringLiteral("kf6/parts/okularpart")));

    if (!result) {
        // if we couldn't find our Part, we exit since the Shell by
        // itself can't do anything useful
        m_isValid = false;
        KMessageBox::error(this, i18n("Unable to find the Okular component: %1", result.errorString));
        return;
    } else {
        m_partFactory = result.plugin;
    }

    // now that the Part plugin is loaded, create the part
    KParts::ReadWritePart *const firstPart = m_partFactory->create<KParts::ReadWritePart>(this);
    if (firstPart) {
        // Setup the central widget
        m_centralStackedWidget = new ResizableStackedWidget();
        setCentralWidget(m_centralStackedWidget);

        // Setup the welcome screen
        m_welcomeScreen = new WelcomeScreen(this);
        connect(m_welcomeScreen, &WelcomeScreen::openClicked, this, &Shell::fileOpen);
        connect(m_welcomeScreen, &WelcomeScreen::closeClicked, this, &Shell::hideWelcomeScreen);
        connect(m_welcomeScreen, &WelcomeScreen::recentItemClicked, this, [this](const QUrl &url) { openUrl(url); });
        connect(m_welcomeScreen, &WelcomeScreen::forgetRecentItem, this, &Shell::forgetRecentItem);
        m_centralStackedWidget->addWidget(m_welcomeScreen);

        m_welcomeScreen->installEventFilter(this);

        // Setup tab bar
        // OkularInk: one or more tab widgets side by side
        m_splitter = new QSplitter(Qt::Horizontal, this);
        m_splitter->setChildrenCollapsible(false);
        m_tabWidget = createPane();
        m_activePane = m_tabWidget;
        m_panes.append(m_tabWidget);
        m_splitter->addWidget(m_tabWidget);
        m_centralStackedWidget->addWidget(m_splitter);
        m_dropMark = new DropMark(m_centralStackedWidget);
        m_paneWatcher = new PaneWatcher(this);
        connect(m_paneWatcher, &PaneWatcher::pressed, this, [this](QWidget *widget) {
            if (m_renameEdit && widget != m_renameEdit && widget->window() == this) {
                endRename(false); // a pen, or a button of the toolbar, does not always take the focus
            }
            for (const QTabWidget *pane : std::as_const(m_panes)) {
                if (pane != m_activePane && pane->isAncestorOf(widget)) {
                    setActiveTab(firstTab(pane) + pane->currentIndex());
                    return;
                }
            }
        });

        m_sidebar = new Sidebar;
        m_sidebar->setObjectName(QStringLiteral("okular_sidebar"));
        m_sidebar->setContextMenuPolicy(Qt::ActionsContextMenu);
        m_sidebar->setWindowTitle(i18n("Sidebar"));
        connect(m_sidebar, &QDockWidget::visibilityChanged, this, [this](bool visible) {
            // sync sidebar visibility with the m_showSidebarAction only if welcome screen is hidden
            if (m_showSidebarAction && m_centralStackedWidget->currentWidget() != m_welcomeScreen) {
                m_showSidebarAction->setChecked(visible);
            }
            if (m_centralStackedWidget->currentWidget() == m_welcomeScreen) {
                // MainWindow tries hard to make its child dockwidgets shown, but during
                // welcome screen we don't want to see the sidebar,
                // so try a bit more to actually hide it.
                m_sidebar->hide();
            }
        });
        addDockWidget(Qt::LeftDockWidgetArea, m_sidebar);

        // then, setup our actions
        setupActions();
        m_annotationToolBarBreak = KSharedConfig::openConfig()->group(GeneralGroupKey()).readEntry("AnnotationToolBarBreak", true); // OkularInk
        connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &QObject::deleteLater);
        // and integrate the part's GUI with the shell's
        setupGUI(Keys | ToolBar | Save);

        // NOTE : apply default sidebar width only after calling setupGUI(...)
        resizeDocks({m_sidebar}, {200}, Qt::Horizontal);

        m_tabs.append(TabState(firstPart));
        m_tabWidget->addTab(firstPart->widget(), QString()); // triggers setActiveTab that calls createGUI( part )

        connectPart(firstPart, false); // OkularInk

        readSettings();

        m_unique = ShellUtils::unique(serializedOptions);
#if HAVE_DBUS
        if (m_unique) {
            m_unique = QDBusConnection::sessionBus().registerService(QStringLiteral("org.okularink.OkularInk")); // OkularInk
            if (!m_unique) {
                KMessageBox::information(this, i18n("There is already a unique OkularInk instance running. This instance won't be the unique one.")); // OkularInk
            }
        } else {
            // OkularInk: own names, as in okular_main.cpp, so that nothing ever attaches to a normal Okular
            const QString instance = ShellUtils::currentProcessDbusName().mid(ShellUtils::kPerProcessDbusPrefix.size());
            QDBusConnection::sessionBus().registerService(QLatin1String("org.okularink.OkularInk.Instance_") + instance);
        }
        if (ShellUtils::noRaise(serializedOptions)) {
            setAttribute(Qt::WA_ShowWithoutActivating);
        }

        {
            const QString editorCmd = ShellUtils::editorCmd(serializedOptions);
            if (!editorCmd.isEmpty()) {
                QMetaObject::invokeMethod(firstPart, "setEditorCmd", Q_ARG(QString, editorCmd));
            }
        }

        QDBusConnection::sessionBus().registerObject(QStringLiteral("/okularshell"), this, QDBusConnection::ExportScriptableSlots);
#endif // HAVE_DBUS

        // Make sure that the welcome scren is visible on startup.
        showWelcomeScreen();
    } else {
        m_isValid = false;
        KMessageBox::error(this, i18n("Unable to find the Okular component."));
    }

    connect(guiFactory(), &KXMLGUIFactory::shortcutsSaved, this, &Shell::reloadAllXML);
}

void Shell::reloadAllXML()
{
    for (const TabState &tab : std::as_const(m_tabs)) {
        tab.part->reloadXML();
    }
}

void Shell::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && window()->isFullScreen()) {
        setFullScreen(false);
    }
}

bool Shell::eventFilter(QObject *obj, QEvent *event)
{
    // OkularInk
    if (m_renameEdit && obj == m_renameEdit) {
        if (event->type() == QEvent::FocusOut) {
            const Qt::FocusReason reason = static_cast<QFocusEvent *>(event)->reason();
            if (reason != Qt::ActiveWindowFocusReason && reason != Qt::PopupFocusReason) {
                endRename(false);
            }
        } else if ((event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                m_renameEdit->setText(QString()); // empty: keep the name
                endRename(true);
            }
            return true;
        }
        return false;
    }

    // OkularInk: at the left or right edge of a view, files get a view of their own
    const auto zoneOf = [this, obj](const QDropEvent *drop) {
        return obj == m_welcomeScreen ? DropZone() : dropZoneAt(static_cast<QWidget *>(obj)->mapToGlobal(drop->position().toPoint()), nullptr);
    };
    if (event->type() == QEvent::DragLeave) {
        m_dropMark->hide();
    }

    QDragMoveEvent *dmEvent = dynamic_cast<QDragMoveEvent *>(event);
    if (dmEvent) {
        bool accept = dmEvent->mimeData()->hasUrls();
        event->setAccepted(accept);
        if (accept) {
            showDropZone(zoneOf(dmEvent)); // OkularInk
        }
        return accept;
    }

    QDropEvent *dEvent = dynamic_cast<QDropEvent *>(event);
    if (dEvent) {
        const QList<QUrl> list = KUrlMimeData::urlsFromMimeData(dEvent->mimeData());
        const DropZone zone = zoneOf(dEvent); // OkularInk
        m_dropMark->hide();
        dropUrls(list, zone);
        dEvent->setAccepted(true);
        return true;
    }

    for (QTabWidget *pane : std::as_const(m_panes)) { // OkularInk
        if (obj == pane->tabBar()) {
            if (tabBarEvent(pane, event)) {
                return true;
            }
            break;
        }
    }
    return KParts::MainWindow::eventFilter(obj, event);
}

bool Shell::isValid() const
{
    return m_isValid;
}

void Shell::showOpenRecentMenu()
{
    m_recent->menu()->popup(QCursor::pos());
}

Shell::~Shell()
{
    if (!m_tabs.empty()) {
        writeSettings();
        for (const TabState &tab : std::as_const(m_tabs)) {
            tab.part->closeUrl(false);
        }
        m_tabs.clear();
    }
#if HAVE_DBUS
    if (m_unique) {
        QDBusConnection::sessionBus().unregisterService(QStringLiteral("org.okularink.OkularInk")); // OkularInk
    }
#endif // HAVE_DBUS

    // OkularInk: no more events from the views
    m_changingPanes = true;
    for (QTabWidget *pane : std::as_const(m_panes)) {
        pane->removeEventFilter(this);
        pane->tabBar()->removeEventFilter(this);
    }
    m_panes.clear();
    delete m_splitter;
}

// Open a new document if we have space for it
// This can hang if called on a unique instance and openUrl pops a messageBox
bool Shell::openDocument(const QUrl &url, const QString &serializedOptions)
{
    if (m_tabs.size() <= 0) {
        return false;
    }

    hideWelcomeScreen();

    const int activeTab = this->activeTab(); // OkularInk

    // Return false if we can't open new tabs and the only part is occupied
    if (!opensNewFilesInTabs(activeTab) && !isPlaceholder(activeTab) && !ShellUtils::unique(serializedOptions)) {
        return false;
    }

    openUrl(url, serializedOptions);

    return true;
}

bool Shell::openDocument(const QString &urlString, const QString &serializedOptions)
{
    return openDocument(QUrl(urlString), serializedOptions);
}

void Shell::openNewlySignedFile(const QString &path, int pageNumber)
{
    // for now, this function just applies the "replace current document"
    // strategy for opening.
    // Given signing is slightly closer to annotating and saving, the over
    // all user experience should not be that different
    // The fact that we get a different file out of saving is a bit of a
    // implementation  detail that shouldn't leak that much onto the users
    QUrl url = QUrl::fromLocalFile(path);
    url.setFragment(QStringLiteral("page=%1").arg(pageNumber));

    const int activeTab = this->activeTab();
    KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
    activePart->closeUrl(false);
    activePart->openUrl(url);
}

bool Shell::canOpenDocs(int numDocs, int desktop)
{
    if (m_tabs.size() <= 0 || numDocs <= 0 || m_unique) {
        return false;
    }

    const int activeTab = this->activeTab(); // OkularInk
    const bool allowTabs = opensNewFilesInTabs(activeTab);

    if (!allowTabs && (numDocs > 1 || !isPlaceholder(activeTab))) {
        return false;
    }

#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
    const KWindowInfo winfo(window()->effectiveWinId(), NET::WMDesktop);
    if (winfo.desktop() != desktop) {
        return false;
    }
#else
    Q_UNUSED(desktop);
#endif

    return true;
}

void Shell::openUrl(const QUrl &url, const QString &serializedOptions)
{
    hideWelcomeScreen();

    // OkularInk: never open one note twice
    const bool isNote = isNoteUrl(url);
    if (isNote) {
        const int openTab = findTabIndex(url);
        if (openTab >= 0) {
            setActiveTab(openTab);
            m_recent->addUrl(url);
            saveRecents();
            return;
        }
    }

    int activeTab = this->activeTab();
    if (!isPlaceholder(activeTab)) {
        KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
        if (m_unique) {
            if (m_tabs[activeTab].isNote == isNote) {
                applyOptionsToPart(activePart, serializedOptions);
                activePart->openUrl(url);
                return;
            }
            if (!activePart->closeUrl()) {
                return;
            }
            // the tab is empty now and gets the other kind of part below
        } else {
            if (opensNewFilesInTabs(activeTab)) {
                openNewTab(url, serializedOptions);
            } else {
                Shell *newShell = new Shell(serializedOptions);
                newShell->show();
                newShell->openUrl(url, serializedOptions);
            }
            return;
        }
    }

    if (m_tabs[activeTab].isNote != isNote) {
        activeTab = replaceTabPart(activeTab, isNote);
    }
    KParts::ReadWritePart *const part = m_tabs[activeTab].part;

    paneOf(activeTab)->setTabText(tabInPane(activeTab), url.fileName());
    paneOf(activeTab)->setTabToolTip(tabInPane(activeTab), url.fileName());

    applyOptionsToPart(part, serializedOptions);
    bool openOk = part->openUrl(url);
    const bool isstdin = url.fileName() == QLatin1String("-") || url.scheme() == QLatin1String("fd");
    if (!isstdin) {
        if (openOk) {
            m_recent->addUrl(url);
            saveRecents();
        } else {
            m_recent->removeUrl(url);
            closeTab(activeTab);
        }
    }
}

// OkularInk
void Shell::newNote()
{
    addNote();
}

KParts::ReadWritePart *Shell::addNote()
{
    const bool wasWelcome = m_centralStackedWidget->currentWidget() == m_welcomeScreen;
    hideWelcomeScreen();

    int tab = activeTab();
    if (isPlaceholder(tab) && (wasWelcome || !m_tabs[tab].isNote)) {
        tab = replaceTabPart(tab, true);
    } else if (opensNewFilesInTabs(tab)) {
        tab = appendTab(true, i18n("New Note"));
        setActiveTab(tab);
    } else {
        Shell *newShell = new Shell();
        newShell->show();
        return newShell->addNote();
    }
    paneOf(tab)->setTabText(tabInPane(tab), i18n("New Note"));
    m_tabs[tab].part->widget()->setFocus();
    return m_tabs[tab].part;
}

void Shell::offerNoteDrafts()
{
    const QStringList drafts = NoteDraft::abandoned();
    if (drafts.isEmpty()) {
        return;
    }
    const int result = KMessageBox::questionTwoActionsCancel(this,
                                                             i18np("OkularInk ended unexpectedly while a new note was not saved yet. Open it again?",
                                                                   "OkularInk ended unexpectedly while %1 new notes were not saved yet. Open them again?",
                                                                   drafts.size()),
                                                             i18n("Unsaved Notes"),
                                                             KGuiItem(i18n("Open")),
                                                             KStandardGuiItem::del(),
                                                             KGuiItem(i18n("Ask Later")));
    for (const QString &path : drafts) {
        if (result == KMessageBox::PrimaryAction) {
            QMetaObject::invokeMethod(addNote(), "openDraft", Q_ARG(QString, path));
        } else if (result == KMessageBox::SecondaryAction) {
            NoteDraft::discard(path);
        }
    }
}

// Also for tabs that are not in front
void Shell::slotNoteSaveState(const QString &problem)
{
    const int tab = findTabIndex(sender());
    if (tab < 0) {
        return;
    }
    const KParts::ReadWritePart *const part = m_tabs[tab].part;
    const QString name = part->url().isEmpty() ? i18n("New Note") : part->url().fileName();
    paneOf(tab)->setTabText(tabInPane(tab), part->isModified() ? name + QLatin1String(" *") : name);
    paneOf(tab)->setTabToolTip(tabInPane(tab), problem.isEmpty() ? name : problem);
    paneOf(tab)->setTabIcon(tabInPane(tab), problem.isEmpty() ? noteIcon() : QIcon::fromTheme(QStringLiteral("dialog-warning")));
}

// An empty tab whose part may be reused or thrown away
bool Shell::isPlaceholder(int tab) const
{
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    if (m_tabs[tab].isNote && part->url().isEmpty()) {
        QMetaObject::invokeMethod(part, "saveOpenWork"); // a text or stroke that is not finished counts too
    }
    return part->url().isEmpty() && !part->isModified();
}

bool Shell::opensNewFilesInTabs(int tab) const
{
    return qobject_cast<Okular::ViewerInterface *>(m_tabs[tab].part)->openNewFilesInTabs();
}

int Shell::appendTab(bool isNote, const QString &title, QTabWidget *pane)
{
    if (!pane) {
        pane = m_activePane;
    }
    TabState state(isNote ? createCanvasPart(this) : m_partFactory->create<KParts::ReadWritePart>(this));
    state.isNote = isNote;
    state.closeEnabled = isNote; // the Okular part reports this itself
    const int index = firstTab(pane) + pane->count();
    m_tabs.insert(index, state);
    connectPart(state.part, isNote);
    if (isNote) {
        state.part->widget()->installEventFilter(this); // it accepts files itself, but does not know the views
    }
    pane->addTab(state.part->widget(), title);
    if (isNote) {
        paneOf(index)->setTabIcon(tabInPane(index), noteIcon());
    }
    updateTabBar();
    return index;
}

// Gives an empty tab the other kind of part; returns where the tab is afterwards
int Shell::replaceTabPart(int tab, bool isNote)
{
    const int added = appendTab(isNote, QString());
    setActiveTab(added); // before the old part and its actions go away
    removeTab(tab);
    const int index = added - 1;
    setActiveTab(index);
    return index;
}

void Shell::removeTab(int tab)
{
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    if (part->factory()) {
        part->factory()->removeClient(part);
    }
    part->disconnect(this);

    Okular::ViewerInterface *iPart = qobject_cast<Okular::ViewerInterface *>(part);
    Q_ASSERT(iPart);
    QWidget *sideContainer = iPart->getSideContainer();
    if (sideContainer) { // OkularInk: notes have none
        m_sidebar->removeWidget(sideContainer);
        connect(part, &QObject::destroyed, sideContainer, &QObject::deleteLater);
    }

    part->deleteLater();
    QTabWidget *const pane = paneOf(tab);
    const int index = tabInPane(tab);
    m_tabs.removeAt(tab);
    pane->removeTab(index);
    if (pane->count() == 0 && m_panes.size() > 1) {
        removePane(pane);
        setActiveTab(activeTab());
    }
    updateTabBar();
}

// Tabs are hidden when there's only one
void Shell::updateTabBar()
{
    const bool several = m_tabs.size() > 1;
    for (const QTabWidget *pane : std::as_const(m_panes)) {
        pane->tabBar()->setVisible(several);
        // the tabs of the views that menus and tools do not belong to are paler
        QPalette palette;
        if (pane != m_activePane) {
            for (const QPalette::ColorRole role : {QPalette::WindowText, QPalette::ButtonText, QPalette::Text}) {
                palette.setColor(role, palette.color(QPalette::Disabled, role));
            }
        }
        pane->tabBar()->setPalette(palette);
    }
    m_nextTabAction->setEnabled(several);
    m_prevTabAction->setEnabled(several);
}

// The formats of the Okular part, even if all tabs are notes
QStringList Shell::documentMimeTypes()
{
    if (!m_fileformatsscanned) {
        KParts::ReadWritePart *temporary = nullptr;
        const KDocumentViewer *viewer = nullptr;
        for (const TabState &tab : std::as_const(m_tabs)) {
            if (!tab.isNote) {
                viewer = qobject_cast<KDocumentViewer *>(tab.part);
                break;
            }
        }
        if (!viewer) {
            temporary = m_partFactory->create<KParts::ReadWritePart>(this);
            viewer = qobject_cast<KDocumentViewer *>(temporary);
        }
        Q_ASSERT(viewer);
        m_fileformats = viewer->supportedMimeTypes();
        m_fileformatsscanned = true;
        delete temporary;
    }
    return m_fileformats;
}

void Shell::closeUrl()
{
    closeTab(activeTab());

    // When closing the current tab two things can happen:
    //  * the focus was on the tab
    //  * the focus was somewhere in the toolbar
    // we don't have other places that accept focus
    //  * If it was on the tab, logic says it should go back to the next current tab
    //  * If it was on the toolbar, we could leave it there, but since we redo the menus/toolbars for the new tab, it gets kind of lost
    //    so it's easier to set it to the next current tab which also makes sense as consistency
    if (!m_tabs.isEmpty()) {
        KParts::ReadWritePart *const newPart = m_tabs[activeTab()].part;
        newPart->widget()->setFocus();
    }
}

void Shell::readSettings()
{
    readRecentFilesSettings();

    const KConfigGroup group = KSharedConfig::openConfig()->group(DesktopEntryGroupKey());
    bool fullScreen = group.readEntry("FullScreen", false);
    setFullScreen(fullScreen);

    if (fullScreen) {
        m_menuBarWasShown = group.readEntry(shouldShowMenuBarComingFromFullScreen, true);
        m_toolBarWasShown = group.readEntry(shouldShowToolBarComingFromFullScreen, true);
    }

    const KConfigGroup sidebarGroup = KSharedConfig::openConfig()->group(GeneralGroupKey());
    m_sidebar->setVisible(sidebarGroup.readEntry(SIDEBAR_VISIBLE_KEY, true));
    m_sidebar->setLocked(sidebarGroup.readEntry(SIDEBAR_LOCKED_KEY, true));

    m_showSidebarAction->setChecked(m_sidebar->isVisibleTo(this));
    m_lockSidebarAction->setChecked(m_sidebar->isLocked());
}

void Shell::writeSettings()
{
    saveRecents();

    KConfigGroup sidebarGroup = KSharedConfig::openConfig()->group(GeneralGroupKey());
    sidebarGroup.writeEntry(SIDEBAR_LOCKED_KEY, m_sidebar->isLocked());
    // NOTE : Consider whether the m_showSidebarAction is checked, because
    // the sidebar can be forcibly hidden if the welcome screen is displayed
    sidebarGroup.writeEntry(SIDEBAR_VISIBLE_KEY, m_noteActive ? m_sidebarWanted : m_sidebar->isVisibleTo(this) || m_showSidebarAction->isChecked()); // OkularInk

    KConfigGroup group = KSharedConfig::openConfig()->group(DesktopEntryGroupKey());
    group.writeEntry("FullScreen", m_fullScreenAction->isChecked());
    if (m_fullScreenAction->isChecked()) {
        group.writeEntry(shouldShowMenuBarComingFromFullScreen, m_menuBarWasShown);
        group.writeEntry(shouldShowToolBarComingFromFullScreen, m_toolBarWasShown);
    }
    // OkularInk
    if (QToolBar *bar = findChild<QToolBar *>(QStringLiteral("annotationToolBar"), Qt::FindDirectChildrenOnly)) {
        m_annotationToolBarBreak = toolBarBreak(bar);
    }
    KSharedConfig::openConfig()->group(GeneralGroupKey()).writeEntry("AnnotationToolBarBreak", m_annotationToolBarBreak);
    KSharedConfig::openConfig()->sync();
}

void Shell::saveRecents()
{
    m_recent->saveEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
    KSharedConfig::openConfig()->sync();
}

void Shell::setupActions()
{
    KStandardAction::open(this, SLOT(fileOpen()), actionCollection());
    // OkularInk: Ctrl+N
    QAction *newNoteAction = KStandardAction::openNew(this, SLOT(newNote()), actionCollection());
    newNoteAction->setText(i18n("New &Handwritten Note"));
    connect(m_welcomeScreen, &WelcomeScreen::newNoteClicked, this, &Shell::newNote);
    m_recent = KStandardAction::openRecent(this, SLOT(openUrl(QUrl)), actionCollection());
    m_recent->setToolBarMode(KRecentFilesAction::MenuMode);
    connect(m_recent, &QAction::triggered, this, &Shell::showOpenRecentMenu);
    connect(m_recent, &KRecentFilesAction::recentListCleared, this, &Shell::refreshRecentsOnWelcomeScreen);
    connect(m_welcomeScreen, &WelcomeScreen::forgetAllRecents, m_recent, &KRecentFilesAction::clear);
    m_recent->setToolTip(i18n("Click to open a file\nClick and hold to open a recent file"));
    m_recent->setWhatsThis(i18n("<b>Click</b> to open a file or <b>Click and hold</b> to select a recent file"));
    m_printAction = KStandardAction::print(this, SLOT(print()), actionCollection());
    m_printAction->setEnabled(false);
    m_closeAction = KStandardAction::close(this, SLOT(closeUrl()), actionCollection());
    m_closeAction->setEnabled(false);
    KStandardAction::quit(this, SLOT(close()), actionCollection());

    setStandardToolBarMenuEnabled(true);

    m_showMenuBarAction = KStandardAction::showMenubar(this, SLOT(slotShowMenubar()), actionCollection());
    m_fullScreenAction = KStandardAction::fullScreen(this, SLOT(slotUpdateFullScreen()), this, actionCollection());

    actionCollection()->setDefaultShortcuts(m_fullScreenAction, KStandardShortcut::fullScreen() + QList {QKeySequence(Qt::Key_F11)});

    m_nextTabAction = actionCollection()->addAction(QStringLiteral("tab-next"));
    m_nextTabAction->setText(i18n("Next Tab"));
    actionCollection()->setDefaultShortcuts(m_nextTabAction, KStandardShortcut::tabNext());
    m_nextTabAction->setEnabled(false);
    connect(m_nextTabAction, &QAction::triggered, this, &Shell::activateNextTab);

    m_prevTabAction = actionCollection()->addAction(QStringLiteral("tab-previous"));
    m_prevTabAction->setText(i18n("Previous Tab"));
    actionCollection()->setDefaultShortcuts(m_prevTabAction, KStandardShortcut::tabPrev());
    m_prevTabAction->setEnabled(false);
    connect(m_prevTabAction, &QAction::triggered, this, &Shell::activatePrevTab);

    // add shortcuts for Shift+Alt+1 to Shift+Alt+9 to switch tabs(browser logic- Shift+Alt+9 is always going to be last tab)
    for (int i = 1; i <= 9; ++i) {
        QAction *action = actionCollection()->addAction(QStringLiteral("tab-switch-%1").arg(i));
        action->setText(i18n("Switch to Tab %1", i));

        // static cast to Qt::Key satisfies Qt 6 strict type checking for QKeySequence
        actionCollection()->setDefaultShortcut(action, QKeySequence(Qt::SHIFT | Qt::ALT | static_cast<Qt::Key>(Qt::Key_0 + i)));
        connect(action, &QAction::triggered, this, [this, i]() {
            if (m_tabs.isEmpty()) {
                return;
            }
            int index = (i == 9) ? m_tabs.size() - 1 : i - 1;
            if (index >= 0 && index < m_tabs.size()) {
                setActiveTab(index);
            }
        });
    }

    m_undoCloseTab = actionCollection()->addAction(QStringLiteral("undo-close-tab"));
    m_undoCloseTab->setText(i18n("Undo close tab"));
    actionCollection()->setDefaultShortcut(m_undoCloseTab, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    m_undoCloseTab->setIcon(QIcon::fromTheme(QStringLiteral("edit-undo")));
    m_undoCloseTab->setEnabled(false);
    connect(m_undoCloseTab, &QAction::triggered, this, &Shell::undoCloseTab);

    // OkularInk
    m_showTwiceAction = actionCollection()->addAction(QStringLiteral("show-file-twice"));
    m_showTwiceAction->setText(i18n("Show This File Twice"));
    m_showTwiceAction->setIcon(QIcon::fromTheme(QStringLiteral("view-split-left-right")));
    m_showTwiceAction->setEnabled(false);
    connect(m_showTwiceAction, &QAction::triggered, this, [this]() { showTwice(activeTab(), 1); });

    m_renameAction = actionCollection()->addAction(QStringLiteral("rename-note"));
    m_renameAction->setText(i18n("Rename Note"));
    m_renameAction->setIcon(QIcon::fromTheme(QStringLiteral("edit-rename")));
    m_renameAction->setEnabled(false);
    actionCollection()->setDefaultShortcut(m_renameAction, QKeySequence(Qt::Key_F2));
    connect(m_renameAction, &QAction::triggered, this, [this]() { startRename(activeTab()); });

    m_lockSidebarAction = actionCollection()->addAction(QStringLiteral("okular_lock_sidebar"));
    m_lockSidebarAction->setCheckable(true);
    m_lockSidebarAction->setIcon(QIcon::fromTheme(QStringLiteral("lock")));
    m_lockSidebarAction->setText(i18n("Lock Sidebar"));
    connect(m_lockSidebarAction, &QAction::triggered, m_sidebar, &Sidebar::setLocked);
    m_sidebar->addAction(m_lockSidebarAction);
}

void Shell::saveProperties(KConfigGroup &group)
{
    if (!m_isValid) { // part couldn't be loaded, nothing to save
        return;
    }

    // Gather lists of settings to preserve
    QStringList urls;
    for (const TabState &tab : std::as_const(m_tabs)) {
        urls.append(tab.part->url().url());
    }
    group.writePathEntry(SESSION_URL_KEY, urls);
    group.writeEntry(SESSION_TAB_KEY, activeTab());
}

void Shell::readProperties(const KConfigGroup &group)
{
    // Reopen documents based on saved settings
    QStringList urls = group.readPathEntry(SESSION_URL_KEY, QStringList());
    int desiredTab = group.readEntry<int>(SESSION_TAB_KEY, 0);

    while (!urls.isEmpty()) {
        const QString url = urls.takeFirst();
        if (!url.isEmpty()) { // OkularInk: unsaved notes and empty tabs
            openUrl(QUrl(url));
        }
    }

    if (desiredTab < m_tabs.size()) {
        setActiveTab(desiredTab);
    }
}

void Shell::fileOpen()
{
    // this slot is called whenever the File->Open menu is selected,
    // the Open shortcut is pressed (usually CTRL+O) or the Open toolbar
    // button is clicked
    const int activeTab = this->activeTab();
    const QStringList formats = documentMimeTypes(); // OkularInk

    QUrl startDir;
    const KParts::ReadWritePart *const curPart = m_tabs[activeTab].part;
    if (curPart->url().isLocalFile()) {
        startDir = KIO::upUrl(curPart->url());
    }
    if (startDir.isEmpty() || (startDir == QUrl::fromLocalFile(QDir::rootPath()))) {
        startDir = QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    }

    QPointer<QFileDialog> dlg(new QFileDialog(this));
    dlg->setDirectoryUrl(startDir);
    dlg->setAcceptMode(QFileDialog::AcceptOpen);
    dlg->setOption(QFileDialog::HideNameFilterDetails, true);
    dlg->setFileMode(QFileDialog::ExistingFiles); // Allow selection of more than one file

    QMimeDatabase mimeDatabase;
    // Unfortunately non Plasma file dialogs don't support the "All supported files" when using
    // setMimeTypeFilters instead of setNameFilters, so for those use setNameFilters which is a bit
    // worse because doesn't show you pdf files named bla.blo when you say "show me the pdf files", but
    // that's solvable by choosing "All Files" and it's not that common while it's more convenient to
    // only get shown the files that the application can open by default instead of all of them
    const bool useMimeTypeFilters = qgetenv("XDG_CURRENT_DESKTOP").toLower() == "kde";
    if (useMimeTypeFilters) {
        QStringList mimetypes;
        for (const QString &mimeName : formats) {
            QMimeType mimeType = mimeDatabase.mimeTypeForName(mimeName);
            mimetypes << mimeType.name();
        }
        mimetypes << QStringLiteral("application/json"); // OkularInk: notes
        mimetypes.prepend(QStringLiteral("application/octet-stream"));
        dlg->setMimeTypeFilters(mimetypes);
    } else {
        QSet<QString> globPatterns;
        QMap<QString, QStringList> namedGlobs;
        for (const QString &mimeName : formats) {
            QMimeType mimeType = mimeDatabase.mimeTypeForName(mimeName);
            const QStringList globs(mimeType.globPatterns());
            if (globs.isEmpty()) {
                continue;
            }

            globPatterns.unite(QSet<QString>(globs.begin(), globs.end()));

            namedGlobs[mimeType.comment()].append(globs);
        }
        QStringList namePatterns;
        for (auto it = namedGlobs.cbegin(); it != namedGlobs.cend(); ++it) {
            namePatterns.append(it.key() + QLatin1String(" (") + it.value().join(QLatin1Char(' ')) + QLatin1Char(')'));
        }

        // OkularInk: notes
        globPatterns.insert(QStringLiteral("*.okink.json"));
        namePatterns.append(i18n("OkularInk notes (*.okink.json)"));

        const QStringList allGlobPatterns = globPatterns.values();
        namePatterns.prepend(i18n("All files (*)"));
        namePatterns.prepend(i18n("All supported files (%1)", allGlobPatterns.join(QLatin1Char(' '))));
        dlg->setNameFilters(namePatterns);
    }

    dlg->setWindowTitle(i18n("Open Document")); /* cppcheck-suppress nullPointerRedundantCheck ; QPointer things here is not understood*/
    if (dlg->exec() && dlg) {                   /* cppcheck-suppress nullPointerRedundantCheck ; QPointer things here is not understood*/
        const QList<QUrl> urlList = dlg->selectedUrls();
        for (const QUrl &url : urlList) {
            openUrl(url);
        }
    }

    if (dlg) {
        delete dlg.data();
    }
}

void Shell::tryRaise(const QString &startupId)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_OSX) && !defined(Q_OS_HAIKU)
    if (KWindowSystem::isPlatformWayland()) {
        KWindowSystem::setCurrentXdgActivationToken(startupId);
    } else if (KWindowSystem::isPlatformX11()) {
        KStartupInfo::setNewStartupId(window()->windowHandle(), startupId.toUtf8());
    }
#else
    Q_UNUSED(startupId);
#endif

    KWindowSystem::activateWindow(window()->windowHandle());
}

// only called when starting the program
void Shell::setFullScreen(bool useFullScreen)
{
    if (useFullScreen) {
        setWindowState(windowState() | Qt::WindowFullScreen); // set
    } else {
        setWindowState(windowState() & ~Qt::WindowFullScreen); // reset
    }
}

void Shell::setCaption(const QString &caption)
{
    bool modified = false;

    const int activeTab = this->activeTab();
    if (activeTab != -1) {
        KParts::ReadWritePart *const activePart = m_tabs[activeTab].part;
        QString tabCaption = activePart->url().fileName();
        if (tabCaption.isEmpty() && m_tabs[activeTab].isNote) { // OkularInk
            tabCaption = i18n("New Note");
        }
        if (activePart->isModified()) {
            modified = true;
            if (!tabCaption.isEmpty()) {
                tabCaption.append(QStringLiteral(" *"));
            }
        }

        paneOf(activeTab)->setTabText(tabInPane(activeTab), tabCaption);
    }

    setCaption(caption, modified);
}

void Shell::showEvent(QShowEvent *e)
{
    if (!menuBar()->isNativeMenuBar() && m_showMenuBarAction) {
        m_showMenuBarAction->setChecked(menuBar()->isVisible());
    }

    KParts::MainWindow::showEvent(e);
}

void Shell::slotUpdateFullScreen()
{
    if (m_fullScreenAction->isChecked()) {
        m_menuBarWasShown = !menuBar()->isHidden();
        menuBar()->hide();

        m_toolBarWasShown = !toolBar()->isHidden();
        toolBar()->hide();

        KToggleFullScreenAction::setFullScreen(this, true);
    } else {
        if (m_menuBarWasShown) {
            menuBar()->show();
        }
        if (m_toolBarWasShown) {
            toolBar()->show();
        }
        KToggleFullScreenAction::setFullScreen(this, false);
    }
}

void Shell::slotShowMenubar()
{
    if (menuBar()->isHidden()) {
        menuBar()->show();
    } else {
        menuBar()->hide();
    }
}

QSize Shell::sizeHint() const
{
    const QSize baseSize = QApplication::primaryScreen()->availableSize() * 0.6;
    // Set an arbitrary yet sensible sane minimum size for very small screens;
    // for example we don't want people using 1366x768 screens to get a tiny
    // default window size of 820 x 460 which will elide most of the toolbar buttons.
    return baseSize.expandedTo(QSize(1000, 700));
}

bool Shell::queryClose()
{
    endRename(false); // OkularInk
    // OkularInk: whatever is answered below, and even if nobody answers, notes are safe
    for (const TabState &tab : std::as_const(m_tabs)) {
        if (tab.isNote) {
            QMetaObject::invokeMethod(tab.part, "saveOpenWork");
        }
    }
    if (m_tabs.count() > 1) {
        const QString dontAskAgainName = QStringLiteral("ShowTabWarning");
        KMessageBox::ButtonCode dummy = KMessageBox::PrimaryAction;
        if (KMessageBox::shouldBeShownTwoActions(dontAskAgainName, dummy)) {
            QDialog *dialog = new QDialog(this);
            dialog->setWindowTitle(i18n("Confirm Close"));

            QDialogButtonBox *buttonBox = new QDialogButtonBox(dialog);
            buttonBox->setStandardButtons(QDialogButtonBox::Yes | QDialogButtonBox::No);
            KGuiItem::assign(buttonBox->button(QDialogButtonBox::Yes), KGuiItem(i18n("Close Tabs"), QStringLiteral("tab-close")));
            KGuiItem::assign(buttonBox->button(QDialogButtonBox::No), KStandardGuiItem::cancel());

            bool checkboxResult = true;
            const int result = KMessageBox::createKMessageBox(dialog,
                                                              buttonBox,
                                                              QMessageBox::Question,
                                                              i18n("You are about to close %1 tabs. Are you sure you want to continue?", m_tabs.count()),
                                                              QStringList(),
                                                              i18n("Warn me when I attempt to close multiple tabs"),
                                                              &checkboxResult,
                                                              KMessageBox::Notify);

            if (!checkboxResult) {
                KMessageBox::saveDontShowAgainTwoActions(dontAskAgainName, dummy);
            }

            if (result != QDialogButtonBox::Yes) {
                return false;
            }
        }
    }

    for (int i = 0; i < m_tabs.size(); ++i) {
        KParts::ReadWritePart *const part = m_tabs[i].part;

        // To resolve confusion about multiple modified docs, switch to relevant tab
        if (part->isModified()) {
            setActiveTab(i);
        }

        if (!part->queryClose()) {
            return false;
        }
    }
    return true;
}

void Shell::setActiveTab(int tab)
{
    if (m_showSidebarAction) {
        m_showSidebarAction->disconnect(m_sidebar);
    }

    // OkularInk
    if (m_tabs[tab].part != m_renamedPart) {
        endRename(false);
    }
    QTabWidget *const pane = paneOf(tab);
    if (m_activePane != pane) {
        m_activePane = pane;
        updateTabBar();
    }
    pane->setCurrentIndex(tabInPane(tab));
    if (const QWidget *focus = focusWidget(); focus && m_splitter->isAncestorOf(focus) && !pane->isAncestorOf(focus)) {
        m_tabs[tab].part->widget()->setFocus();
    }

    // NOTE : createGUI(...) breaks the visibility of the sidebar, so we need
    // to save and restore it
    bool isSidebarVisible = m_sidebar->isVisible();
    // OkularInk: a note has no sidebar, the other tabs get it back as it was.
    // Beside a document it stays there with that document, so that nothing moves when the pen changes sides.
    const int documentTab = visibleDocument();
    const int sidebarTab = documentTab >= 0 ? documentTab : tab;
    const bool isNote = documentTab < 0;
    const bool isWelcome = m_centralStackedWidget->currentWidget() == m_welcomeScreen;
    if (isNote && !m_noteActive) {
        m_sidebarWanted = isWelcome ? m_showSidebarAction->isChecked() : m_sidebar->isVisibleTo(this);
    }
    const bool leavesNote = !isNote && m_noteActive;
    m_noteActive = isNote;
    if (isNote) {
        isSidebarVisible = false;
    } else if (leavesNote) {
        isSidebarVisible = m_sidebarWanted && !isWelcome;
    }
    // OkularInk: a note has no annotation toolbar, and when it comes back it forgets its row
    const auto annotationToolBar = [this]() { return findChild<QToolBar *>(QStringLiteral("annotationToolBar"), Qt::FindDirectChildrenOnly); };
    if (QToolBar *bar = annotationToolBar()) {
        m_annotationToolBarBreak = toolBarBreak(bar);
        m_annotationToolBarArea = toolBarArea(bar);
        if (bar->isHidden()) {
            m_annotationToolBarHeight = 0;
        } else if (bar->isVisible()) {
            m_annotationToolBarHeight = bar->height();
        }
    }
    // OkularInk: createGUI() puts back the window layout of the last start, without the row kept below.
    // Side by side the pages would change their size twice at every switch, so there it finds no layout.
    const QString layoutGroup = stateConfigGroup().name();
    if (m_panes.size() > 1) {
        setStateConfigGroup(QStringLiteral("OkularInk no layout"));
    }
    createGUI(m_tabs[tab].part);
    setStateConfigGroup(layoutGroup);
    if (QToolBar *bar = annotationToolBar(); bar && m_panes.size() > 1 && toolBarArea(bar) != m_annotationToolBarArea && m_annotationToolBarArea != Qt::NoToolBarArea) {
        addToolBar(m_annotationToolBarArea, bar);
    }
    Ink::showToolBarArrows(this); // OkularInk
    if (QToolBar *bar = annotationToolBar(); bar && m_annotationToolBarBreak && !toolBarBreak(bar)) {
        insertToolBarBreak(bar);
    }
    keepToolBarRow(m_tabs[tab].isNote && documentTab >= 0);
    m_sidebar->setVisible(isSidebarVisible);

    // dock KPart's sidebar if new and make it current
    Okular::ViewerInterface *iPart = qobject_cast<Okular::ViewerInterface *>(m_tabs[sidebarTab].part);
    Q_ASSERT(iPart);
    QWidget *sideContainer = iPart->getSideContainer();
    if (sideContainer && m_sidebar->indexOf(sideContainer) == -1) { // OkularInk: notes have none
        m_sidebar->addWidget(sideContainer);
        if (m_sidebar->maximumWidth() > sideContainer->maximumWidth()) {
            m_sidebar->setMaximumWidth(sideContainer->maximumWidth());
        }
    }
    if (sideContainer) { // OkularInk
        m_sidebar->setCurrentWidget(sideContainer);
    }

    m_showSidebarAction = m_tabs[sidebarTab].part->actionCollection()->action(QStringLiteral("show_leftpanel"));
    Q_ASSERT(m_showSidebarAction);
    m_showSidebarAction->disconnect(m_sidebar);
    m_showSidebarAction->setChecked(leavesNote ? m_sidebarWanted : m_sidebar->isVisibleTo(this)); // OkularInk
    if (!isNote) { // OkularInk
        connect(m_showSidebarAction, &QAction::triggered, m_sidebar, &Sidebar::setVisible);
    }

    m_printAction->setEnabled(m_tabs[tab].printEnabled);
    m_closeAction->setEnabled(m_tabs[tab].closeEnabled);
    m_showTwiceAction->setEnabled(m_tabs[tab].closeEnabled && !m_tabs[tab].isNote); // OkularInk
    m_renameAction->setEnabled(m_tabs[tab].isNote); // OkularInk
}

void Shell::closeTab(int tab)
{
    endRename(false); // OkularInk
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    QUrl url = part->url();
    bool closeSuccess = part->closeUrl();
    if (closeSuccess && m_tabs.count() > 1) {
        removeTab(tab); // OkularInk
        if (!url.isEmpty()) {
            m_undoCloseTab->setEnabled(true);
            m_closedTabUrls.append(url);
        }
    } else if (closeSuccess && m_tabs.count() == 1) {
        // Show welcome screen when the last tab is closed.

        showWelcomeScreen();
    }
}

void Shell::openNewTab(const QUrl &url, const QString &serializedOptions)
{
    const int previousActiveTab = activeTab();
    KParts::ReadWritePart *const activePart = m_tabs[previousActiveTab].part;

    hideWelcomeScreen();

    bool activateTabIfAlreadyOpen = false;
    QMetaObject::invokeMethod(activePart, "activateTabIfAlreadyOpenFile", Q_RETURN_ARG(bool, activateTabIfAlreadyOpen));

    if (activateTabIfAlreadyOpen) {
        const int tabIndex = findTabIndex(url);

        if (tabIndex >= 0) {
            setActiveTab(tabIndex);
            m_recent->addUrl(url);
            saveRecents();
            return;
        }
    }

    // OkularInk: either kind of part
    const int newIndex = appendTab(isNoteUrl(url), url.fileName());
    paneOf(newIndex)->setTabToolTip(tabInPane(newIndex), url.fileName());

    KParts::ReadWritePart *const part = m_tabs[newIndex].part;
    applyOptionsToPart(part, serializedOptions);

    setActiveTab(newIndex);

    if (part->openUrl(url)) {
        m_recent->addUrl(url);
        saveRecents();
    } else {
        setActiveTab(previousActiveTab);
        closeTab(newIndex); // OkularInk
        m_recent->removeUrl(url);
    }
}

void Shell::applyOptionsToPart(QObject *part, const QString &serializedOptions)
{
    if (part->inherits("CanvasPart")) { // OkularInk: no presentation, printing or search in notes
        return;
    }
    KDocumentViewer *const doc = qobject_cast<KDocumentViewer *>(part);
    const QString find = ShellUtils::find(serializedOptions);
    if (ShellUtils::startInPresentation(serializedOptions)) {
        doc->startPresentation();
    }
    if (ShellUtils::showPrintDialog(serializedOptions)) {
        QMetaObject::invokeMethod(part, "enableStartWithPrint");
    }
    if (ShellUtils::showPrintDialogAndExit(serializedOptions)) {
        QMetaObject::invokeMethod(part, "enableExitAfterPrint");
    }
    if (!find.isEmpty()) {
        QMetaObject::invokeMethod(part, "enableStartWithFind", Q_ARG(QString, find));
    }
}

void Shell::connectPart(const KParts::ReadWritePart *part, bool isNote)
{
    // NOLINTBEGIN(clazy-old-style-connect);
    // OkularInk: a note canvas has only these
    if (isNote) {
        connect(part, SIGNAL(enableCloseAction(bool)), this, SLOT(setCloseEnabled(bool)));
        connect(part, SIGNAL(urlsDropped(QList<QUrl>)), this, SLOT(handleDroppedUrls(QList<QUrl>)));
        connect(part, SIGNAL(saveStateChanged(QString)), this, SLOT(slotNoteSaveState(QString)));
        return;
    }
    // We're abusing the fact we know the part is our part here
    connect(this, SIGNAL(moveSplitter(int)), part, SLOT(moveSplitter(int)));
    connect(part, SIGNAL(enablePrintAction(bool)), this, SLOT(setPrintEnabled(bool)));
    connect(part, SIGNAL(enableCloseAction(bool)), this, SLOT(setCloseEnabled(bool)));
    connect(part, SIGNAL(mimeTypeChanged(QMimeType)), this, SLOT(setTabIcon(QMimeType)));
    connect(part, SIGNAL(urlsDropped(QList<QUrl>)), this, SLOT(handleDroppedUrls(QList<QUrl>)));
    connect(part, SIGNAL(maxRecentItemsChanged(int)), this, SLOT(triggerUpdateRecentItems(int)));

    // clang-format off
    // Formatting disabled to keep signature normalized
    connect(part, SIGNAL(requestOpenNewlySignedFile(QString,int)), this, SLOT(openNewlySignedFile(QString,int)));
    connect(part, SIGNAL(fitWindowToPage(QSize,QSize)), this, SLOT(slotFitWindowToPage(QSize,QSize)));
    // clang-format on
    // NOLINTEND(clazy-old-style-connect);
}

void Shell::print()
{
    QMetaObject::invokeMethod(m_tabs[activeTab()].part, "slotPrint");
}

void Shell::setPrintEnabled(bool enabled)
{
    int i = findTabIndex(sender());
    if (i != -1) {
        m_tabs[i].printEnabled = enabled;
        if (i == activeTab()) {
            m_printAction->setEnabled(enabled);
        }
    }
}

void Shell::setCloseEnabled(bool enabled)
{
    int i = findTabIndex(sender());
    if (i != -1) {
        m_tabs[i].closeEnabled = enabled;
        if (i == activeTab()) {
            m_closeAction->setEnabled(enabled);
            m_showTwiceAction->setEnabled(enabled && !m_tabs[i].isNote); // OkularInk
        }
    }
}

void Shell::activateNextTab()
{
    if (m_tabs.size() < 2) {
        return;
    }

    const int activeTab = this->activeTab();
    const int nextTab = (activeTab == m_tabs.size() - 1) ? 0 : activeTab + 1;

    setActiveTab(nextTab);
}

void Shell::activatePrevTab()
{
    if (m_tabs.size() < 2) {
        return;
    }

    const int activeTab = this->activeTab();
    const int prevTab = (activeTab == 0) ? m_tabs.size() - 1 : activeTab - 1;

    setActiveTab(prevTab);
}

void Shell::undoCloseTab()
{
    if (m_closedTabUrls.isEmpty()) {
        return;
    }

    const QUrl lastTabUrl = m_closedTabUrls.takeLast();

    if (m_closedTabUrls.isEmpty()) {
        m_undoCloseTab->setEnabled(false);
    }

    openUrl(lastTabUrl);
}

void Shell::setTabIcon(const QMimeType &mimeType)
{
    int i = findTabIndex(sender());
    if (i != -1) {
        paneOf(i)->setTabIcon(tabInPane(i), QIcon::fromTheme(mimeType.iconName()));
    }
}

int Shell::findTabIndex(QObject *sender) const
{
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i].part == sender) {
            return i;
        }
    }
    return -1;
}

int Shell::findTabIndex(const QUrl &url) const
{
    auto it = std::find_if(m_tabs.begin(), m_tabs.end(), [&url](const TabState state) { return state.part->url() == url; });
    return (it != m_tabs.end()) ? std::distance(m_tabs.begin(), it) : -1;
}

void Shell::handleDroppedUrls(const QList<QUrl> &urls)
{
    for (const QUrl &url : urls) {
        openUrl(url);
    }
}

void Shell::moveTabData(int from, int to)
{
    m_tabs.move(from, to);
}

// OkularInk: views side by side. m_tabs holds the tabs of all views from left to right.

QTabWidget *Shell::createPane()
{
    QTabWidget *pane = new QTabWidget;
    pane->setTabsClosable(true);
    pane->setElideMode(Qt::ElideRight);
    pane->tabBar()->hide();
    pane->setDocumentMode(true);
    pane->setMovable(true);

    pane->setAcceptDrops(true);
    pane->installEventFilter(this);
    pane->tabBar()->installEventFilter(this);

    connect(pane, &QTabWidget::currentChanged, this, [this, pane](int index) {
        if (index >= 0 && !m_changingPanes) {
            setActiveTab(firstTab(pane) + index);
        }
    });
    connect(pane, &QTabWidget::tabCloseRequested, this, [this, pane](int index) { closeTab(firstTab(pane) + index); });
    connect(pane->tabBar(), &QTabBar::tabMoved, this, [this, pane](int from, int to) { moveTabData(firstTab(pane) + from, firstTab(pane) + to); });
    return pane;
}

int Shell::firstTab(const QTabWidget *pane) const
{
    int first = 0;
    for (const QTabWidget *other : m_panes) {
        if (other == pane) {
            break;
        }
        first += other->count();
    }
    return first;
}

QTabWidget *Shell::paneOf(int tab) const
{
    for (QTabWidget *pane : m_panes) {
        if (tab < pane->count()) {
            return pane;
        }
        tab -= pane->count();
    }
    return m_panes.last();
}

int Shell::tabInPane(int tab) const
{
    return tab - firstTab(paneOf(tab));
}

int Shell::activeTab() const
{
    const int index = m_activePane->currentIndex();
    return index < 0 ? -1 : firstTab(m_activePane) + index;
}

// The document the sidebar belongs to: the active one, else the one used last of those beside the active note
int Shell::visibleDocument()
{
    int found = -1;
    const int active = activeTab();
    if (!m_tabs[active].isNote) {
        found = active;
    } else {
        for (const QTabWidget *pane : std::as_const(m_panes)) {
            const int tab = firstTab(pane) + pane->currentIndex();
            if (pane->count() > 0 && !m_tabs[tab].isNote && (found < 0 || m_tabs[tab].part == m_lastDocument)) {
                found = tab;
            }
        }
    }
    if (found >= 0) {
        m_lastDocument = m_tabs[found].part;
    }
    return found;
}

// An empty row instead of the annotation toolbar, which notes do not have: without it the pages would jump
void Shell::keepToolBarRow(bool keep)
{
    if (m_emptyToolBar) {
        removeToolBarBreak(m_emptyToolBar);
        removeToolBar(m_emptyToolBar);
        delete m_emptyToolBar;
        m_emptyToolBar = nullptr;
    }
    const bool horizontal = m_annotationToolBarArea == Qt::TopToolBarArea || m_annotationToolBarArea == Qt::BottomToolBarArea;
    if (keep && horizontal && m_annotationToolBarBreak && m_annotationToolBarHeight > 0) {
        m_emptyToolBar = new QToolBar;
        m_emptyToolBar->setObjectName(QStringLiteral("okularinkEmptyToolBar"));
        m_emptyToolBar->setMovable(false);
        m_emptyToolBar->setFixedHeight(m_annotationToolBarHeight);
        addToolBarBreak(m_annotationToolBarArea);
        addToolBar(m_annotationToolBarArea, m_emptyToolBar);
        m_emptyToolBar->show();
    }
}

QTabWidget *Shell::addPane(QTabWidget *neighbour, int side)
{
    const int index = m_panes.indexOf(neighbour) + (side > 0 ? 1 : 0);
    QTabWidget *pane = createPane();
    m_panes.insert(index, pane);
    m_tabWidget = m_panes.first();
    m_splitter->insertWidget(index, pane);
    pane->show();
    panesChanged();
    return pane;
}

void Shell::removePane(QTabWidget *pane)
{
    const int index = m_panes.indexOf(pane);
    m_panes.removeAt(index);
    m_tabWidget = m_panes.first();
    if (m_activePane == pane) {
        m_activePane = m_panes[std::max(0, index - 1)];
    }
    pane->hide();
    pane->setParent(nullptr);
    pane->deleteLater(); // this may be called by one of its own signals
    panesChanged();
}

// Every view gets the same share of the window
void Shell::panesChanged()
{
    m_splitter->setSizes(QList<int>(m_panes.size(), std::max(1, m_splitter->width() / static_cast<int>(m_panes.size()))));
    watchPresses();
}

void Shell::watchPresses()
{
    if (m_panes.size() > 1 || m_renameEdit) {
        qApp->installEventFilter(m_paneWatcher);
    } else {
        qApp->removeEventFilter(m_paneWatcher);
    }
}

void Shell::moveTab(int tab, QTabWidget *target)
{
    endRename(false);
    QTabWidget *const source = paneOf(tab);
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    if (source != target) {
        const int index = tabInPane(tab);
        const QString text = source->tabText(index);
        const QString toolTip = source->tabToolTip(index);
        const QIcon icon = source->tabIcon(index);

        m_changingPanes = true;
        source->removeTab(index);
        const TabState state = m_tabs.takeAt(tab);
        m_tabs.insert(firstTab(target) + target->count(), state);
        const int added = target->addTab(part->widget(), icon, text);
        target->setTabToolTip(added, toolTip);
        target->setCurrentIndex(added);
        m_changingPanes = false;

        if (source->count() == 0) {
            removePane(source);
        }
        updateTabBar();
    }
    setActiveTab(findTabIndex(part));
    part->widget()->setFocus();
}

void Shell::showTwice(int tab, int side)
{
    const KParts::ReadWritePart *const part = m_tabs[tab].part;
    if (m_tabs[tab].isNote || part->url().isEmpty()) {
        return;
    }
    QUrl url = part->url();
    uint page = 0;
    QMetaObject::invokeMethod(m_tabs[tab].part, "currentPage", Q_RETURN_ARG(uint, page));
    if (page > 0) {
        url.setFragment(QStringLiteral("page=%1").arg(page));
    }
    openInNewPane(url, paneOf(tab), side);
}

// Also opens a document that is already open, but never a note
void Shell::openInNewPane(const QUrl &url, QTabWidget *neighbour, int side)
{
    const bool isNote = isNoteUrl(url);
    const int openNote = isNote ? findTabIndex(url) : -1;
    if (openNote >= 0) {
        if (paneOf(openNote) == neighbour && neighbour->count() == 1) {
            setActiveTab(openNote);
        } else {
            moveTab(openNote, addPane(neighbour, side));
        }
        return;
    }
    const int previousTab = activeTab();
    if (m_unique || (m_tabs.size() == 1 && isPlaceholder(previousTab))) {
        openUrl(url);
        return;
    }

    const KParts::ReadWritePart *const previousPart = m_tabs[previousTab].part;
    const int tab = appendTab(isNote, url.fileName(), addPane(neighbour, side));
    KParts::ReadWritePart *const part = m_tabs[tab].part;
    paneOf(tab)->setTabToolTip(tabInPane(tab), url.fileName());
    setActiveTab(tab);
    const QUrl plainUrl = url.adjusted(QUrl::RemoveFragment);
    if (part->openUrl(url)) {
        m_recent->addUrl(plainUrl);
        part->widget()->setFocus();
    } else {
        for (int i = 0; i < m_tabs.size(); ++i) {
            if (m_tabs[i].part == previousPart) {
                setActiveTab(i);
                break;
            }
        }
        closeTab(findTabIndex(part));
        m_recent->removeUrl(plainUrl);
    }
    saveRecents();
}

void Shell::dropUrls(const QList<QUrl> &urls, const DropZone &zone)
{
    if (!zone.pane || zone.side == 0) {
        if (zone.pane && zone.pane != m_activePane) {
            setActiveTab(firstTab(zone.pane) + zone.pane->currentIndex());
        }
        handleDroppedUrls(urls);
        return;
    }
    // every file gets its own view, in the order they were dropped
    QPointer<QTabWidget> neighbour = zone.pane;
    int side = zone.side;
    for (const QUrl &url : urls) {
        const qsizetype before = m_tabs.size();
        openInNewPane(url, neighbour ? neighbour.data() : m_activePane, side);
        if (m_tabs.size() > before || findTabIndex(url) == activeTab()) {
            neighbour = m_activePane;
            side = 1;
        }
    }
}

// Without a source these are files: at the edges a new view, in the middle a tab.
// A tab over its own view can only get a new view, so there both halves count.
Shell::DropZone Shell::dropZoneAt(QPoint globalPos, const QTabWidget *source) const
{
    DropZone zone;
    for (QTabWidget *pane : m_panes) {
        const QPoint pos = pane->mapFromGlobal(globalPos);
        if (!pane->rect().contains(pos)) {
            continue;
        }
        const bool onTabs = pane->tabBar()->isVisible() && pos.y() <= pane->tabBar()->geometry().bottom();
        if (pane == source) {
            if (onTabs) {
                return zone;
            }
            zone.side = pos.x() < pane->width() / 2 ? -1 : 1;
        } else if (!onTabs) {
            zone.side = pos.x() < pane->width() / 3 ? -1 : pos.x() > pane->width() * 2 / 3 ? 1 : 0;
        }
        zone.pane = pane;
        break;
    }
    return zone;
}

void Shell::showDropZone(const DropZone &zone)
{
    if (!zone.pane) {
        m_dropMark->hide();
        return;
    }
    QRect rect = zone.pane->rect();
    if (zone.pane->tabBar()->isVisible()) {
        rect.setTop(zone.pane->tabBar()->geometry().bottom() + 1);
    }
    if (zone.side < 0) {
        rect.setRight(rect.center().x());
    } else if (zone.side > 0) {
        rect.setLeft(rect.center().x());
    }
    m_dropMark->setGeometry(QRect(zone.pane->mapTo(m_centralStackedWidget, rect.topLeft()), rect.size()));
    m_dropMark->raise();
    m_dropMark->show();
}

// Not QDrag: this way a pen and a finger can drag tabs exactly like the mouse
bool Shell::tabBarEvent(QTabWidget *pane, QEvent *event)
{
    QTabBar *const bar = pane->tabBar();
    const auto stop = [this, bar]() {
        if (m_draggingTab) {
            m_draggingTab = false;
            bar->releaseKeyboard();
            QApplication::restoreOverrideCursor();
            m_dropMark->hide();
        }
        m_pressedTab = nullptr;
    };
    const auto zoneAt = [this, pane](const QMouseEvent *mouse) {
        const int tab = findTabIndex(m_pressedTab.data());
        const DropZone zone = tab < 0 ? DropZone() : dropZoneAt(mouse->globalPosition().toPoint(), pane);
        const bool lonelyNote = tab >= 0 && m_tabs[tab].isNote && pane->count() == 1;
        return zone.pane == pane && lonelyNote ? DropZone() : zone;
    };

    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
        const int index = bar->tabAt(mouse->position().toPoint());
        m_pressedTab = mouse->button() == Qt::LeftButton && index >= 0 ? m_tabs[firstTab(pane) + index].part : nullptr;
        return false;
    }
    case QEvent::MouseButtonDblClick: {
        const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
        const int index = bar->tabAt(mouse->position().toPoint());
        m_pressedTab = nullptr;
        if (mouse->button() != Qt::LeftButton || index < 0 || !m_tabs[firstTab(pane) + index].isNote) {
            return false;
        }
        startRename(firstTab(pane) + index);
        return true;
    }
    case QEvent::MouseMove: {
        const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
        if (!m_pressedTab || m_endingTabMove) {
            return false;
        }
        if (!(mouse->buttons() & Qt::LeftButton)) {
            stop();
            return false;
        }
        if (!m_draggingTab) {
            const int margin = QApplication::startDragDistance();
            const double y = mouse->position().y();
            if (y >= -margin && y <= bar->height() + margin) {
                return false; // the tab bar changes the order of its tabs itself
            }
            m_draggingTab = true;
            // for the tab bar the tab is let go here
            QMouseEvent release(QEvent::MouseButtonRelease, mouse->position(), mouse->globalPosition(), Qt::LeftButton, Qt::NoButton, mouse->modifiers());
            m_endingTabMove = true;
            QCoreApplication::sendEvent(bar, &release);
            m_endingTabMove = false;
            QApplication::setOverrideCursor(Qt::ClosedHandCursor);
            bar->grabKeyboard(); // for Escape
        }
        showDropZone(zoneAt(mouse));
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
        if (m_endingTabMove) {
            return false;
        }
        if (m_draggingTab) {
            const DropZone zone = zoneAt(mouse);
            const QPointer<KParts::ReadWritePart> part = m_pressedTab;
            stop();
            if (zone.pane) {
                // after this event, because the tab bar may go away
                QTimer::singleShot(0, this, [this, part, zone]() { dropTab(part, zone); });
            }
            return true;
        }
        m_pressedTab = nullptr;
        // Handle middle button click events on the tab bar
        if (mouse->button() == Qt::MiddleButton) {
            const int index = bar->tabAt(mouse->position().toPoint());
            if (index != -1) {
                closeTab(firstTab(pane) + index);
                return true;
            }
        }
        return false;
    }
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
        if (m_draggingTab) {
            event->accept();
            if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
                stop();
            }
            return true;
        }
        return false;
    case QEvent::Hide:
        stop();
        return false;
    default:
        return false;
    }
}

// The name is typed right on the tab
void Shell::startRename(int tab)
{
    if (!m_tabs[tab].isNote || m_centralStackedWidget->currentWidget() == m_welcomeScreen) {
        return;
    }
    endRename(false); // another one
    setActiveTab(tab);
    QTabWidget *const pane = paneOf(tab);
    const QTabBar *const bar = pane->tabBar();
    m_renamedPart = m_tabs[tab].part;
    m_renameEdit = new QLineEdit(NoteLink::title(m_renamedPart->url().fileName()), pane);
    m_renameEdit->setPlaceholderText(i18n("Name of the note"));
    QRect place(0, 0, 300, 0);
    if (bar->isVisible()) {
        const QRect rect = bar->tabRect(tabInPane(tab));
        place = QRect(bar->mapTo(pane, rect.topLeft()), QSize(std::max(rect.width(), 240), rect.height()));
    }
    place.setHeight(std::max(place.height(), m_renameEdit->sizeHint().height()));
    place.setWidth(std::min(place.width(), pane->width()));
    place.moveLeft(std::clamp(place.left(), 0, pane->width() - place.width()));
    m_renameEdit->setGeometry(place);
    m_renameEdit->selectAll();
    m_renameEdit->show();
    m_renameEdit->raise();
    m_renameEdit->setFocus();
    m_renameEdit->installEventFilter(this);
    watchPresses();
    connect(m_renameEdit, &QLineEdit::returnPressed, this, [this]() { endRename(true); });
}

void Shell::endRename(bool byEnter)
{
    QLineEdit *const edit = m_renameEdit;
    if (!edit) {
        return;
    }
    m_renameEdit = nullptr; // hiding it and messages take the focus away as well
    watchPresses();
    const QString name = edit->text().trimmed();
    KParts::ReadWritePart *const part = m_renamedPart;
    const bool open = part && findTabIndex(part) >= 0;
    QString error;
    if (open && !name.isEmpty()) {
        const QUrl before = part->url();
        QMetaObject::invokeMethod(part, "renameNote", Q_RETURN_ARG(QString, error), Q_ARG(QString, name));
        if (error.isEmpty() && part->url() != before) {
            if (!before.isEmpty()) {
                m_recent->removeUrl(before);
            }
            m_recent->addUrl(part->url());
            saveRecents();
        }
    }
    if (!error.isEmpty() && byEnter) {
        const QPointer<QLineEdit> guard = edit;
        KMessageBox::error(this, error);
        if (guard) { // type another one
            m_renameEdit = guard;
            watchPresses();
            guard->setFocus();
            guard->selectAll();
        }
        return;
    }
    edit->hide();
    edit->deleteLater();
    if (byEnter && open) {
        part->widget()->setFocus();
    }
    if (!error.isEmpty()) {
        QTimer::singleShot(0, this, [this, error]() { KMessageBox::error(this, error); }); // the pen is already somewhere else
    }
}

void Shell::dropTab(KParts::ReadWritePart *part, const DropZone &zone)
{
    const int tab = findTabIndex(part);
    if (tab < 0 || !zone.pane) {
        return;
    }
    if (zone.side == 0) {
        moveTab(tab, zone.pane);
    } else if (paneOf(tab) == zone.pane && zone.pane->count() == 1) {
        showTwice(tab, zone.side);
    } else {
        moveTab(tab, addPane(zone.pane, zone.side));
    }
}

void Shell::slotFitWindowToPage(const QSize pageViewSize, const QSize pageSize)
{
    const int xOffset = pageViewSize.width() - pageSize.width();
    const int yOffset = pageViewSize.height() - pageSize.height();
    showNormal();
    resize(width() - xOffset, height() - yOffset);
    Q_EMIT moveSplitter(pageSize.width());
}

void Shell::hideWelcomeScreen()
{
    m_centralStackedWidget->setCurrentWidget(m_splitter);
    m_sidebar->setVisible(m_showSidebarAction->isChecked());
    m_showSidebarAction->setEnabled(true);
}

void Shell::showWelcomeScreen()
{
    m_showSidebarAction->setEnabled(false);
    m_centralStackedWidget->setCurrentWidget(m_welcomeScreen);
    m_sidebar->setVisible(false);

    refreshRecentsOnWelcomeScreen();
}

void Shell::refreshRecentsOnWelcomeScreen()
{
    saveRecents();
    m_welcomeScreen->loadRecents();
}

void Shell::forgetRecentItem(QUrl const &url)
{
    if (m_recent != nullptr) {
        m_recent->removeUrl(url);
        saveRecents();
        refreshRecentsOnWelcomeScreen();
    }
}

void Shell::triggerUpdateRecentItems(const int maxItems)
{
    m_recent->setMaxItems(maxItems);
    m_welcomeScreen->setMaxRecentItems(m_recent->maxItems());
    // saveRecents() dumps the recent files in correct order to KConfigGroup, respecting the allowed no. of recent items, discarding older items if needed
    refreshRecentsOnWelcomeScreen();
    m_recent->loadEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
}

void Shell::readRecentFilesSettings()
{
    // Read no. of max. recent items from okularpartrc, populate File->Open Recent menu-item as well as recentsListView on welcome screen
    QString configFilePath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1Char('/') + QLatin1String("okularpartrc");
    const KConfigGroup confgrp = KSharedConfig::openConfig(configFilePath).data()->group(QStringLiteral("General"));
    const int defaultMaxRecentItems = 10;
    int maxRecentItems = confgrp.readEntry<int>("MaxRecentItems", defaultMaxRecentItems);
    m_recent->setMaxItems(maxRecentItems);
    m_welcomeScreen->setMaxRecentItems(m_recent->maxItems());
    m_welcomeScreen->loadRecents();
    m_recent->loadEntries(KSharedConfig::openConfig()->group(RecentFilesGroupKey()));
}

#include "moc_shell.cpp"
#include "shell.moc"
