/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "canvaspart.h"

#include "canvasdocument.h"
#include "canvaspartfactory.h"
#include "canvasview.h"

#include <KActionCollection>
#include <KActionMenu>
#include <KConfigGroup>
#include <KGuiItem>
#include <KLocalizedString>
#include <KMessageBox>
#include <KParts/GUIActivateEvent>
#include <KSharedConfig>
#include <KStandardAction>
#include <KStandardGuiItem>

#include <QAction>
#include <QActionGroup>
#include <QColorDialog>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QStandardPaths>
#include <QToolButton>
#include <QUndoStack>

#include <algorithm>
#include <functional>

namespace
{
constexpr int AutosaveDelay = 4000; // milliseconds after the last change
constexpr const char *PenKeys[] = {"Ballpoint", "Fountain", "Pencil", "Marker", "Highlighter"}; // by Ink::Tool

/** A round patch of colour, visible on light and dark toolbars. */
QIcon colorIcon(const QColor &color)
{
    QPixmap pixmap(64, 64);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(0x90, 0x90, 0x90), 3));
    painter.setBrush(color);
    painter.drawEllipse(QRectF(9, 9, 46, 46));
    return QIcon(pixmap);
}

/** A wavy line of a given width and colour, with a rim so that it shows on every toolbar. */
QIcon lineIcon(double width, const QColor &color)
{
    QPixmap pixmap(64, 64);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath path(QPointF(11, 40));
    path.cubicTo(QPointF(26, 4), QPointF(38, 60), QPointF(53, 24));
    painter.setPen(QPen(QColor(0x90, 0x90, 0x90), width + 3, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(path);
    painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(path);
    return QIcon(pixmap);
}

QIcon themeIcon(const char *name, const char *fallback)
{
    return QIcon::fromTheme(QString::fromLatin1(name), QIcon::fromTheme(QString::fromLatin1(fallback)));
}

QString noteFilter()
{
    return i18n("OkularInk notes (*.okink.json)");
}

/** Appends @p suffix if missing and asks before that leads onto an existing file. Empty if the user says no. */
QString withSuffix(QWidget *parent, QString path, const QString &suffix)
{
    if (path.isEmpty() || path.endsWith(suffix, Qt::CaseInsensitive)) {
        return path; // the file dialog has already asked about overwriting
    }
    if (suffix == QLatin1String(".okink.json") && path.endsWith(QLatin1String(".json"), Qt::CaseInsensitive)) {
        path.chop(5);
    }
    path += suffix;
    if (QFileInfo::exists(path)
        && KMessageBox::warningContinueCancel(parent, i18n("\"%1\" already exists. Overwrite it?", QFileInfo(path).fileName()), i18n("Overwrite File?"), KGuiItem(i18n("Overwrite")))
            != KMessageBox::Continue) {
        return QString();
    }
    return path;
}
}

KParts::ReadWritePart *createCanvasPart(QObject *parent)
{
    return new CanvasPart(parent);
}

CanvasPart::CanvasPart(QObject *parent)
    : KParts::ReadWritePart(parent)
    , m_document(new CanvasDocument(this))
    , m_view(new CanvasView(m_document))
{
    setComponentName(QStringLiteral("okularinkcanvas"), i18n("OkularInk Notes"));
    setWidget(m_view);

    QLabel *side = new QLabel(i18n("Handwritten note\n\n"
                                   "Move: two fingers, wheel, middle button or Space and drag.\n\n"
                                   "Zoom: pinch or Ctrl and wheel.\n\n"
                                   "Shapes: keep the pen still at the end of a stroke.\n\n"
                                   "Select: draw around something with the lasso or tap it. Right click for more.\n\n"
                                   "Text: tap with the text tool. Tap a text to change it."));
    side->setWordWrap(true);
    side->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    side->setMargin(8);
    m_side = side;

    for (const Ink::Tool tool : {Ink::Tool::Ballpoint, Ink::Tool::Fountain, Ink::Tool::Pencil, Ink::Tool::Marker, Ink::Tool::Highlighter}) {
        m_brushes.append(Ink::defaultBrush(tool));
    }

    setupActions();

    connect(m_view, &CanvasView::urlsDropped, this, &CanvasPart::urlsDropped);
    m_view->setSelectionBar(createSelectionBar());
    connect(m_view, &CanvasView::selectionChanged, this, &CanvasPart::updateTools);
    connect(m_view, &CanvasView::contextMenuRequested, this, &CanvasPart::slotMenu);
    connect(m_view, &CanvasView::modeChanged, this, [this](CanvasView::Mode mode) {
        actionCollection()->action(mode == CanvasView::Mode::Text ? QStringLiteral("canvas_text") : QStringLiteral("canvas_lasso"))->setChecked(true);
        updateTools();
    });
    connect(m_view, &CanvasView::zoomChanged, this, [this](int percent) { m_zoomAction->setText(i18nc("zoom level", "%1 %", percent)); });

    m_autosaveTimer.setSingleShot(true);
    m_autosaveTimer.setInterval(AutosaveDelay);
    connect(&m_autosaveTimer, &QTimer::timeout, this, &CanvasPart::slotAutosave);
    connect(m_document->undoStack(), &QUndoStack::indexChanged, &m_autosaveTimer, qOverload<>(&QTimer::start));
    connect(m_document->undoStack(), &QUndoStack::cleanChanged, this, [this](bool clean) {
        setModified(!clean);
        if (!clean) {
            Q_EMIT enableCloseAction(true);
        }
        updateCaption();
    });
    connect(m_document, &CanvasDocument::changed, this, [this]() {
        const QList<QAction *> actions = m_backgroundGroup->actions();
        for (QAction *action : actions) {
            action->setChecked(action->data().toString() == m_document->background());
        }
        const QList<QAction *> papers = m_paperGroup->actions();
        for (QAction *action : papers) {
            action->setChecked(action->data().toBool() == m_document->blackPaper());
        }
        updateTools();
    });

    loadSettings();
    selectPen(Ink::Tool::Ballpoint);
}

CanvasPart::~CanvasPart()
{
    // once shown in the shell's sidebar it has a parent and the shell deletes it
    if (m_side && !m_side->parentWidget()) {
        delete m_side.data();
    }
}

void CanvasPart::setupActions()
{
    KActionCollection *ac = actionCollection();

    KStandardAction::save(this, SLOT(slotSave()), ac);
    KStandardAction::saveAs(this, SLOT(slotSaveAs()), ac);
    QAction *undo = KStandardAction::undo(this, SLOT(slotUndo()), ac);
    QAction *redo = KStandardAction::redo(this, SLOT(slotRedo()), ac);
    undo->setEnabled(false);
    redo->setEnabled(false);
    connect(m_document->undoStack(), &QUndoStack::canUndoChanged, undo, &QAction::setEnabled);
    connect(m_document->undoStack(), &QUndoStack::canRedoChanged, redo, &QAction::setEnabled);
    QAction *cut = KStandardAction::cut(m_view, &CanvasView::cutSelection, ac);
    QAction *copy = KStandardAction::copy(m_view, &CanvasView::copySelection, ac);
    KStandardAction::paste(this, SLOT(slotPaste()), ac);
    KStandardAction::selectAll(m_view, &CanvasView::selectAll, ac);
    const auto addSelectionAction = [this, ac](const char *name, const QString &text, const QIcon &icon, const std::function<void()> &run) {
        QAction *action = ac->addAction(QString::fromLatin1(name));
        action->setText(text);
        action->setIcon(icon);
        connect(action, &QAction::triggered, this, run);
        m_selectionActions.append(action);
        return action;
    };
    m_selectionActions = {cut, copy};
    QAction *duplicate = addSelectionAction("canvas_duplicate", i18n("Duplicate"), themeIcon("okularink-duplicate", "edit-duplicate"), [this]() { m_view->duplicateSelection(); });
    ac->setDefaultShortcut(duplicate, QKeySequence(Qt::CTRL | Qt::Key_D));
    addSelectionAction("canvas_delete", i18n("Delete"), QIcon::fromTheme(QStringLiteral("edit-delete")), [this]() { m_view->deleteSelection(); });
    addSelectionAction("canvas_thinner", i18n("Thinner"), themeIcon("okularink-thinner", "format-font-size-less"), [this]() { m_view->thickenSelection(1 / 1.25); });
    addSelectionAction("canvas_thicker", i18n("Thicker"), themeIcon("okularink-thicker", "format-font-size-more"), [this]() { m_view->thickenSelection(1.25); });
    KStandardAction::zoomIn(this, SLOT(slotZoomIn()), ac);
    KStandardAction::zoomOut(this, SLOT(slotZoomOut()), ac);
    QAction *actualSize = KStandardAction::actualSize(this, SLOT(slotActualSize()), ac);
    QAction *fit = ac->addAction(QStringLiteral("canvas_zoom_fit"));
    fit->setText(i18n("Show Everything"));
    fit->setIcon(QIcon::fromTheme(QStringLiteral("zoom-fit-best")));
    ac->setDefaultShortcut(fit, QKeySequence(Qt::CTRL | Qt::Key_9));
    connect(fit, &QAction::triggered, m_view, &CanvasView::zoomToFit);
    m_zoomAction = new KActionMenu(i18nc("zoom level", "%1 %", 100), this);
    m_zoomAction->setPopupMode(QToolButton::InstantPopup);
    m_zoomAction->setToolTip(i18n("Zoom"));
    ac->addAction(QStringLiteral("canvas_zoom"), m_zoomAction);
    m_zoomAction->addAction(fit);
    m_zoomAction->addAction(actualSize);
    m_zoomAction->addSeparator();
    for (const int percent : {50, 75, 150, 200}) {
        QAction *action = new QAction(i18nc("zoom level", "%1 %", percent), this);
        connect(action, &QAction::triggered, this, [this, percent]() { m_view->setZoom(percent / 100.0); });
        m_zoomAction->addAction(action);
    }

    QActionGroup *tools = new QActionGroup(this);
    const auto addTool = [ac, tools](const char *name, const QString &text, const QIcon &icon) {
        QAction *action = ac->addAction(QString::fromLatin1(name));
        action->setText(text);
        action->setIcon(icon);
        action->setCheckable(true);
        action->setPriority(QAction::LowPriority); // only the icon in the toolbar
        tools->addAction(action);
        return action;
    };
    const auto addPen = [this, addTool](const char *name, const QString &text, const QIcon &icon, Ink::Tool tool) {
        QAction *action = addTool(name, text, icon);
        connect(action, &QAction::triggered, this, [this, tool]() { selectPen(tool); });
        return action;
    };
    addPen("canvas_ballpoint", i18n("Ballpoint"), themeIcon("okularink-ballpoint", "draw-freehand"), Ink::Tool::Ballpoint)->setChecked(true);
    addPen("canvas_fountain", i18n("Fountain Pen"), themeIcon("okularink-fountain", "draw-calligraphic"), Ink::Tool::Fountain);
    addPen("canvas_pencil", i18n("Pencil"), themeIcon("okularink-pencil", "draw-freehand"), Ink::Tool::Pencil);
    addPen("canvas_marker", i18n("Marker"), themeIcon("okularink-marker", "draw-brush"), Ink::Tool::Marker);
    addPen("canvas_highlighter", i18n("Highlighter"), themeIcon("okularink-highlighter", "draw-highlight"), Ink::Tool::Highlighter);

    const auto addMode = [this, addTool](const char *name, const QString &text, const QIcon &icon, CanvasView::Mode mode) {
        QAction *action = addTool(name, text, icon);
        connect(action, &QAction::triggered, this, [this, mode]() {
            m_view->setMode(mode);
            updateTools();
        });
    };
    addMode("canvas_text", i18n("Text"), themeIcon("draw-text", "insert-text"), CanvasView::Mode::Text);
    addMode("canvas_lasso", i18n("Lasso"), themeIcon("okularink-lasso", "edit-select"), CanvasView::Mode::Lasso);
    addMode("canvas_space", i18n("Insert Space"), themeIcon("okularink-space", "format-line-spacing-normal"), CanvasView::Mode::Space);

    m_eraserAction = new KActionMenu(themeIcon("okularink-eraser", "draw-eraser"), i18n("Eraser"), this);
    m_eraserAction->setPopupMode(QToolButton::MenuButtonPopup);
    m_eraserAction->setCheckable(true);
    m_eraserAction->setPriority(QAction::LowPriority);
    tools->addAction(m_eraserAction);
    ac->addAction(QStringLiteral("canvas_eraser"), m_eraserAction);
    connect(m_eraserAction, &QAction::triggered, this, [this]() {
        m_view->setMode(CanvasView::Mode::Eraser);
        updateTools();
    });
    m_eraserKindGroup = new QActionGroup(this);
    m_eraserSizeGroup = new QActionGroup(this);
    const auto addEraser = [this](QActionGroup *group, const QString &text, const QVariant &data) {
        QAction *action = group->addAction(text);
        action->setCheckable(true);
        action->setData(data);
        m_eraserAction->addAction(action);
        connect(action, &QAction::triggered, this, [this]() {
            m_eraserSize = m_eraserSizeGroup->checkedAction()->data().toDouble();
            m_eraseWhole = m_eraserKindGroup->checkedAction()->data().toBool();
            applyEraser();
            saveSettings();
            m_eraserAction->trigger(); // choosing one means wanting to use it
            m_eraserAction->setChecked(true);
        });
    };
    addEraser(m_eraserKindGroup, i18n("Erase What It Touches"), false);
    addEraser(m_eraserKindGroup, i18n("Erase Whole Strokes"), true);
    m_eraserAction->addSeparator();
    addEraser(m_eraserSizeGroup, i18n("Small"), 4.0);
    addEraser(m_eraserSizeGroup, i18n("Medium"), 8.0);
    addEraser(m_eraserSizeGroup, i18n("Large"), 18.0);

    m_colorGroup = new QActionGroup(this);
    m_colorGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    const std::pair<QRgb, QString> colors[] = {
        {0x111111, i18n("Black")},
        {0x1a2a6c, i18n("Dark Blue")},
        {0x1e78d6, i18n("Blue")},
        {0xc62828, i18n("Red")},
        {0x2e7d32, i18n("Green")},
        {0xef6c00, i18n("Orange")},
        {0xffe600, i18n("Yellow")},
    };
    int number = 0;
    for (const auto &[rgb, name] : colors) {
        QAction *action = ac->addAction(QStringLiteral("canvas_color_%1").arg(++number));
        action->setText(name);
        action->setCheckable(true);
        action->setPriority(QAction::LowPriority);
        action->setData(QColor(rgb));
        m_colorGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, color = QColor(rgb)]() { applyColor(color); });
    }

    m_colorAction = ac->addAction(QStringLiteral("canvas_color"));
    m_colorAction->setText(i18n("More Colors..."));
    m_colorAction->setPriority(QAction::LowPriority);
    connect(m_colorAction, &QAction::triggered, this, &CanvasPart::slotColor);

    m_widthAction = new KActionMenu(i18n("Width"), this);
    m_widthAction->setPopupMode(QToolButton::InstantPopup);
    m_widthAction->setToolTip(i18n("Width"));
    m_widthAction->setPriority(QAction::LowPriority);
    ac->addAction(QStringLiteral("canvas_width"), m_widthAction);
    m_widthGroup = new QActionGroup(this);

    KActionMenu *background = new KActionMenu(QIcon::fromTheme(QStringLiteral("view-grid")), i18n("Background"), this);
    background->setPopupMode(QToolButton::InstantPopup);
    background->setPriority(QAction::LowPriority);
    ac->addAction(QStringLiteral("canvas_background"), background);
    m_backgroundGroup = new QActionGroup(this);
    const auto addBackground = [this, background](const QString &id, const QString &text) {
        QAction *action = m_backgroundGroup->addAction(text);
        action->setCheckable(true);
        action->setData(id);
        action->setChecked(id == m_document->background());
        connect(action, &QAction::triggered, this, [this, id]() {
            m_view->finishInteraction();
            m_document->setBackground(id);
            savePaper();
        });
        background->addAction(action);
    };
    addBackground(QStringLiteral("plain"), i18n("Plain"));
    addBackground(QStringLiteral("lined"), i18n("Lined"));
    addBackground(QStringLiteral("grid"), i18n("Grid"));
    addBackground(QStringLiteral("dots"), i18n("Dots"));

    background->addSeparator();
    m_paperGroup = new QActionGroup(this);
    for (const bool black : {false, true}) {
        QAction *action = m_paperGroup->addAction(black ? i18n("Black Paper") : i18n("White Paper"));
        action->setCheckable(true);
        action->setData(black);
        action->setChecked(black == m_document->blackPaper());
        connect(action, &QAction::triggered, this, [this, black]() {
            m_view->finishInteraction();
            m_document->setBlackPaper(black);
            savePaper();
        });
        background->addAction(action);
    }

    const auto addCommand = [this, ac](const char *name, const QString &text, const char *icon, void (CanvasPart::*slot)()) {
        QAction *action = ac->addAction(QString::fromLatin1(name));
        action->setText(text);
        action->setIcon(QIcon::fromTheme(QString::fromLatin1(icon)));
        connect(action, &QAction::triggered, this, slot);
    };
    addCommand("canvas_insert_image", i18n("Insert Image..."), "insert-image", &CanvasPart::slotInsertImage);
    addCommand("canvas_insert_pdf", i18n("Insert PDF Page..."), "application-pdf", &CanvasPart::slotInsertPdf);
    addCommand("canvas_export_pdf", i18n("Export as PDF..."), "document-export", &CanvasPart::slotExportPdf);

    KActionMenu *insert = new KActionMenu(QIcon::fromTheme(QStringLiteral("insert-image")), i18n("Insert"), this);
    insert->setPopupMode(QToolButton::InstantPopup);
    insert->setPriority(QAction::LowPriority);
    ac->addAction(QStringLiteral("canvas_insert"), insert);
    insert->addAction(ac->action(QStringLiteral("canvas_insert_image")));
    insert->addAction(ac->action(QStringLiteral("canvas_insert_pdf")));

    for (QAction *action : {undo, redo}) {
        action->setPriority(QAction::LowPriority);
    }

    // the shell connects this one to its sidebar
    QAction *sidebar = ac->addAction(QStringLiteral("show_leftpanel"));
    sidebar->setText(i18n("Show S&idebar"));
    sidebar->setIcon(QIcon::fromTheme(QStringLiteral("view-sidetree")));
    sidebar->setCheckable(true);
    ac->setDefaultShortcut(sidebar, QKeySequence(Qt::Key_F7));

    setXML(QString::fromLatin1(R"(<!DOCTYPE gui SYSTEM "kpartgui.dtd">
<gui name="okularinkcanvas" version="1" translationDomain="okular">
 <MenuBar>
  <Menu name="file">
   <Action name="file_save" group="file_save"/>
   <Action name="file_save_as" group="file_save"/>
   <Action name="canvas_export_pdf" group="file_save"/>
  </Menu>
  <Menu name="edit"><text>&amp;Edit</text>
   <Action name="edit_undo"/>
   <Action name="edit_redo"/>
   <Separator/>
   <Action name="edit_cut"/>
   <Action name="edit_copy"/>
   <Action name="edit_paste"/>
   <Action name="canvas_duplicate"/>
   <Action name="canvas_delete"/>
   <Action name="edit_select_all"/>
   <Separator/>
   <Action name="canvas_insert_image"/>
   <Action name="canvas_insert_pdf"/>
  </Menu>
  <Menu name="view"><text>&amp;View</text>
   <Action name="view_zoom_in"/>
   <Action name="view_zoom_out"/>
   <Action name="view_actual_size"/>
   <Action name="canvas_zoom_fit"/>
   <Separator/>
   <Action name="canvas_background"/>
  </Menu>
  <Menu name="settings"><text>&amp;Settings</text>
   <Action name="show_leftpanel" group="show_merge"/>
  </Menu>
 </MenuBar>
 <ToolBar name="mainToolBar"><text>Main Toolbar</text>
  <Action name="edit_undo"/>
  <Action name="edit_redo"/>
  <Separator/>
  <Action name="canvas_ballpoint"/>
  <Action name="canvas_fountain"/>
  <Action name="canvas_pencil"/>
  <Action name="canvas_marker"/>
  <Action name="canvas_highlighter"/>
  <Action name="canvas_text"/>
  <Action name="canvas_eraser"/>
  <Action name="canvas_lasso"/>
  <Action name="canvas_space"/>
  <Separator/>
  <Action name="canvas_color_1"/>
  <Action name="canvas_color_2"/>
  <Action name="canvas_color_3"/>
  <Action name="canvas_color_4"/>
  <Action name="canvas_color_5"/>
  <Action name="canvas_color_6"/>
  <Action name="canvas_color_7"/>
  <Action name="canvas_color"/>
  <Action name="canvas_width"/>
  <Separator/>
  <Action name="canvas_zoom"/>
  <Action name="canvas_background"/>
  <Action name="canvas_insert"/>
 </ToolBar>
</gui>
)"));
}

QWidget *CanvasPart::createSelectionBar()
{
    QFrame *bar = new QFrame;
    bar->setObjectName(QStringLiteral("selectionBar"));
    bar->setStyleSheet(QStringLiteral("#selectionBar { background: palette(window); border: 1px solid palette(dark); border-radius: 6px; }"));
    QHBoxLayout *layout = new QHBoxLayout(bar);
    layout->setContentsMargins(3, 2, 3, 2);
    layout->setSpacing(0);
    const auto addButton = [bar, layout](QAction *action) {
        QToolButton *button = new QToolButton(bar);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setIconSize(QSize(20, 20));
        layout->addWidget(button);
        return button;
    };
    const QList<QAction *> colors = m_colorGroup->actions();
    for (QAction *action : colors) {
        addButton(action);
    }
    const KActionCollection *ac = actionCollection();
    for (const char *name : {"canvas_thinner", "canvas_thicker", "canvas_duplicate", "canvas_delete"}) {
        addButton(ac->action(QString::fromLatin1(name)));
    }
    QAction *more = new QAction(QIcon::fromTheme(QStringLiteral("overflow-menu")), i18n("More"), bar);
    QToolButton *button = addButton(more);
    connect(more, &QAction::triggered, this, [this, button]() { slotMenu(button->mapToGlobal(QPoint(0, button->height())), QPointF(m_view->width(), m_view->height()) / 2.0); });
    return bar;
}

void CanvasPart::slotMenu(QPoint globalPos, QPointF pos)
{
    const KActionCollection *ac = actionCollection();
    QMenu menu(widget());
    const bool selected = m_view->hasSelection();
    if (selected) {
        menu.addAction(ac->action(QStringLiteral("edit_cut")));
        menu.addAction(ac->action(QStringLiteral("edit_copy")));
    }
    QAction *paste = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-paste")), i18n("Paste"));
    paste->setEnabled(CanvasView::canPaste());
    if (selected) {
        menu.addAction(ac->action(QStringLiteral("canvas_duplicate")));
        menu.addAction(ac->action(QStringLiteral("canvas_delete")));
        menu.addSeparator();
        menu.addAction(m_colorAction);
        menu.addAction(ac->action(QStringLiteral("canvas_thinner")));
        menu.addAction(ac->action(QStringLiteral("canvas_thicker")));
    }
    menu.addSeparator();
    menu.addAction(ac->action(QStringLiteral("edit_select_all")));
    menu.addAction(ac->action(QStringLiteral("canvas_zoom_fit")));
    if (menu.exec(globalPos) == paste) {
        m_view->paste(&pos);
    }
}

KConfigGroup CanvasPart::settings()
{
    return KSharedConfig::openConfig()->group(QStringLiteral("OkularInk Notes"));
}

void CanvasPart::loadSettings()
{
    const KConfigGroup group = settings();
    for (Ink::Brush &brush : m_brushes) {
        const QString key = QString::fromLatin1(PenKeys[static_cast<int>(brush.tool)]);
        brush.color = group.readEntry(key + QLatin1String(" Color"), brush.color);
        brush.size = std::clamp(group.readEntry(key + QLatin1String(" Width"), brush.size), 0.3, 100.0);
    }
    m_textColor = group.readEntry("Text Color", m_textColor);
    m_textSize = std::clamp(group.readEntry("Text Size", m_textSize), 4.0, 400.0);
    m_eraserSize = group.readEntry("Eraser Size", m_eraserSize);
    m_eraseWhole = group.readEntry("Erase Whole Strokes", m_eraseWhole);
    m_document->setDefaultPaper(group.readEntry("Background", QStringLiteral("plain")), group.readEntry("Black Paper", false));
    m_view->setBrush(m_brushes.at(static_cast<int>(m_tool)));
    m_view->setTextStyle(m_textSize, m_textColor);
    applyEraser();
    updateTools();
}

void CanvasPart::saveSettings()
{
    KConfigGroup group = settings();
    for (const Ink::Brush &brush : std::as_const(m_brushes)) {
        const QString key = QString::fromLatin1(PenKeys[static_cast<int>(brush.tool)]);
        group.writeEntry(key + QLatin1String(" Color"), brush.color);
        group.writeEntry(key + QLatin1String(" Width"), brush.size);
    }
    group.writeEntry("Text Color", m_textColor);
    group.writeEntry("Text Size", m_textSize);
    group.writeEntry("Eraser Size", m_eraserSize);
    group.writeEntry("Erase Whole Strokes", m_eraseWhole);
    group.sync();
}

void CanvasPart::savePaper()
{
    KConfigGroup group = settings();
    group.writeEntry("Background", m_document->background());
    group.writeEntry("Black Paper", m_document->blackPaper());
    group.sync();
}

void CanvasPart::selectPen(Ink::Tool tool)
{
    m_tool = tool;
    m_view->setBrush(m_brushes.at(static_cast<int>(tool)));
    m_view->setMode(CanvasView::Mode::Pen);
    static constexpr const char *names[] = {"canvas_ballpoint", "canvas_fountain", "canvas_pencil", "canvas_marker", "canvas_highlighter"};
    actionCollection()->action(QString::fromLatin1(names[static_cast<int>(tool)]))->setChecked(true);
    updateTools();
}

void CanvasPart::applyColor(const QColor &color)
{
    if (m_view->hasSelection()) {
        m_view->recolorSelection(color);
        return;
    }
    if (m_view->mode() == CanvasView::Mode::Text) {
        m_textColor = color;
        m_view->setTextStyle(m_textSize, m_textColor);
        updateTools();
    } else {
        m_brushes[static_cast<int>(m_tool)].color = color;
        selectPen(m_tool); // from the eraser or lasso back to writing
    }
    saveSettings();
}

void CanvasPart::applyEraser()
{
    const auto check = [](const QActionGroup *group, const auto &matches) {
        const QList<QAction *> actions = group->actions();
        for (QAction *action : actions) {
            action->setChecked(matches(action->data()));
        }
    };
    if (m_eraserSize != 4.0 && m_eraserSize != 18.0) {
        m_eraserSize = 8.0;
    }
    check(m_eraserSizeGroup, [this](const QVariant &data) { return data.toDouble() == m_eraserSize; });
    check(m_eraserKindGroup, [this](const QVariant &data) { return data.toBool() == m_eraseWhole; });
    m_view->setEraser(m_eraserSize, m_eraseWhole);
}

/** Colours, widths and what can be done with the selection. */
void CanvasPart::updateTools()
{
    const bool selected = m_view->hasSelection();
    for (QAction *action : std::as_const(m_selectionActions)) {
        action->setEnabled(selected);
    }
    const bool text = m_view->mode() == CanvasView::Mode::Text;
    const QColor current = text ? m_textColor : m_brushes.at(static_cast<int>(m_tool)).color;
    const QList<QAction *> colors = m_colorGroup->actions();
    for (QAction *action : colors) {
        const QColor color = action->data().value<QColor>();
        action->setIcon(colorIcon(m_document->onPaper(color)));
        action->setChecked(!selected && color.rgb() == current.rgb());
    }
    m_colorAction->setIcon(QIcon::fromTheme(QStringLiteral("color-picker"), QIcon::fromTheme(QStringLiteral("color-management"))));
    rebuildWidthMenu();
}

void CanvasPart::rebuildWidthMenu()
{
    qDeleteAll(m_widthGroup->actions()); // also removes them from the menu
    const bool text = m_view->mode() == CanvasView::Mode::Text;
    const double current = text ? m_textSize : m_brushes.at(static_cast<int>(m_tool)).size;
    const QList<double> sizes = text ? QList<double> {9, 11, 14, 18, 24, 36, 48} : Ink::standardSizes(m_tool);
    m_widthAction->setText(i18nc("pen width or font size in points", "%1 pt", current));
    m_widthAction->setToolTip(text ? i18n("Font Size: %1 pt", current) : i18n("Pen Width: %1 pt", current));
    const QColor color = m_document->onPaper(m_brushes.at(static_cast<int>(m_tool)).color);
    m_widthAction->setIcon(text ? QIcon::fromTheme(QStringLiteral("format-font-size-more")) : lineIcon(std::clamp(4 * current, 3.0, 26.0), color));
    for (const double size : sizes) {
        QAction *action = m_widthGroup->addAction(i18nc("pen width or font size in points", "%1 pt", size));
        action->setCheckable(true);
        action->setChecked(qFuzzyCompare(size, current));
        // the menu is rebuilt, so not from within its own action
        connect(action, &QAction::triggered, this, [this, size, text]() {
            QTimer::singleShot(0, this, [this, size, text]() {
                if (text) {
                    m_textSize = size;
                    m_view->setTextStyle(m_textSize, m_textColor);
                    updateTools();
                } else {
                    m_brushes[static_cast<int>(m_tool)].size = size;
                    selectPen(m_tool);
                }
                saveSettings();
            });
        });
        m_widthAction->addAction(action);
    }
}

void CanvasPart::slotColor()
{
    const bool text = m_view->mode() == CanvasView::Mode::Text;
    const QColor color = QColorDialog::getColor(text ? m_textColor : m_brushes.at(static_cast<int>(m_tool)).color, widget(), i18n("Color"));
    if (color.isValid()) {
        applyColor(color);
    }
}

void CanvasPart::slotUndo()
{
    m_view->finishInteraction();
    m_document->undoStack()->undo();
}

void CanvasPart::slotRedo()
{
    m_view->finishInteraction();
    m_document->undoStack()->redo();
}

void CanvasPart::slotPaste()
{
    m_view->paste();
}

void CanvasPart::slotZoomIn()
{
    m_view->zoomBy(1.1);
}

void CanvasPart::slotZoomOut()
{
    m_view->zoomBy(1 / 1.1);
}

void CanvasPart::slotActualSize()
{
    m_view->setZoom(1);
}

void CanvasPart::slotInsertImage()
{
    const QString path = QFileDialog::getOpenFileName(widget(), i18n("Insert Image"), QString(), i18n("Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.svg)"));
    if (path.isEmpty()) {
        return;
    }
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        KMessageBox::error(widget(), i18n("Could not read the image: %1", reader.errorString()));
        return;
    }
    m_view->finishInteraction();
    m_document->addImage(image, m_view->insertRect(QSizeF(image.size()) * (72.0 / 96.0)));
}

void CanvasPart::slotInsertPdf()
{
    const QString path = QFileDialog::getOpenFileName(widget(), i18n("Insert PDF Page"), QString(), i18n("PDF documents (*.pdf)"));
    if (path.isEmpty()) {
        return;
    }
    const int count = CanvasDocument::pdfPageCount(path);
    if (count <= 0) {
        KMessageBox::error(widget(), i18n("Could not read the PDF. It may be damaged or protected, or this build has no PDF support."));
        return;
    }
    int page = 1;
    if (count > 1) {
        bool ok = false;
        page = QInputDialog::getInt(widget(), i18n("Insert PDF Page"), i18n("Page (1 to %1):", count), 1, 1, count, 1, &ok);
        if (!ok) {
            return;
        }
    }
    const QSizeF size = CanvasDocument::pdfPageSize(path, page - 1);
    m_view->finishInteraction();
    m_document->addPdfPage(path, page - 1, m_view->insertRect(size)); // stored 0-based
}

void CanvasPart::slotExportPdf()
{
    m_view->finishInteraction();
    QString suggestion = localFilePath();
    if (suggestion.endsWith(QLatin1String(".okink.json"), Qt::CaseInsensitive)) {
        suggestion.chop(11);
        suggestion += QLatin1String(".pdf");
    } else {
        suggestion = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1String("/note.pdf");
    }
    const QString chosen = QFileDialog::getSaveFileName(widget(), i18n("Export as PDF"), suggestion, i18n("PDF documents (*.pdf)"));
    const QString path = withSuffix(widget(), chosen, QStringLiteral(".pdf"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!m_document->exportPdf(path, &error)) {
        KMessageBox::error(widget(), i18n("Could not export to %1: %2", path, error));
    }
}

bool CanvasPart::openUrl(const QUrl &url)
{
    if (!url.isLocalFile()) {
        KMessageBox::error(widget(), i18n("Notes can only be opened from local files."));
        return false;
    }
    if (!closeUrl()) {
        return false;
    }
    setUrl(url);
    setLocalFilePath(url.toLocalFile());
    if (!openFile()) {
        setUrl(QUrl());
        setLocalFilePath(QString());
        return false;
    }
    Q_EMIT enableCloseAction(true);
    updateCaption();
    return true;
}

bool CanvasPart::openFile()
{
    QString error;
    if (!m_document->load(localFilePath(), &error)) {
        KMessageBox::error(widget(), i18n("Could not open %1. Reason: %2", localFilePath(), error));
        return false;
    }
    m_view->resetView();
    return true;
}

bool CanvasPart::closeUrl()
{
    return closeUrl(true);
}

bool CanvasPart::closeUrl(bool promptToSave)
{
    if (promptToSave && !queryClose()) {
        return false;
    }
    m_autosaveBlocked = false;
    m_view->setNotice(QString());
    // no interaction is finished here: after "discard" nothing may be added
    m_document->clear();
    m_view->resetView();
    setModified(false);
    setUrl(QUrl());
    setLocalFilePath(QString());
    Q_EMIT enableCloseAction(false);
    updateCaption();
    return true;
}

bool CanvasPart::queryClose()
{
    m_view->finishInteraction();
    if (!isReadWrite() || !isModified() || autosave()) {
        return true;
    }
    const QString name = url().isEmpty() ? i18n("New Note") : url().fileName();
    const int result = KMessageBox::warningTwoActionsCancel(widget(), i18n("Do you want to save your changes to \"%1\" or discard them?", name), i18n("Close Document"), KStandardGuiItem::save(), KStandardGuiItem::discard());
    switch (result) {
    case KMessageBox::PrimaryAction:
        return save() && !isModified();
    case KMessageBox::SecondaryAction:
        return true;
    default:
        return false;
    }
}

bool CanvasPart::write(const QString &path, bool overwrite)
{
    QString error;
    switch (m_document->save(path, overwrite, &error)) {
    case CanvasDocument::SaveResult::Ok:
        setUrl(QUrl::fromLocalFile(path));
        setLocalFilePath(path);
        setModified(false);
        m_autosaveBlocked = false;
        m_view->setNotice(QString());
        updateCaption();
        return true;
    case CanvasDocument::SaveResult::Error:
        KMessageBox::error(widget(), i18n("Could not save %1: %2", path, error));
        return false;
    case CanvasDocument::SaveResult::Conflict:
        break;
    }
    // "Save As" is the first button so that Enter does not destroy the other version
    const int result = KMessageBox::warningTwoActionsCancel(widget(),
                                                            i18n("\"%1\" was changed by another program since you opened it.", QFileInfo(path).fileName()),
                                                            i18n("File Changed"),
                                                            KGuiItem(i18n("Save As...")),
                                                            KGuiItem(i18n("Overwrite")));
    switch (result) {
    case KMessageBox::PrimaryAction:
        return saveWithDialog();
    case KMessageBox::SecondaryAction:
        return write(path, true);
    default:
        return false;
    }
}

bool CanvasPart::autosave()
{
    if (localFilePath().isEmpty() || !isModified() || m_autosaveBlocked) {
        return !isModified();
    }
    QString error;
    switch (m_document->save(localFilePath(), false, &error)) {
    case CanvasDocument::SaveResult::Ok:
        setModified(false);
        m_view->setNotice(QString());
        updateCaption();
        return true;
    case CanvasDocument::SaveResult::Conflict:
        m_autosaveBlocked = true;
        m_view->setNotice(i18n("Not saved: another program changed this file. Press Ctrl+S to decide which version to keep."));
        break;
    case CanvasDocument::SaveResult::Error:
        m_view->setNotice(i18n("Could not save automatically: %1", error)); // the next change tries again
        break;
    }
    return false;
}

void CanvasPart::slotAutosave()
{
    if (m_view->isBusy()) {
        m_autosaveTimer.start(); // not in the middle of a stroke or a word
    } else {
        autosave();
    }
}

bool CanvasPart::saveWithDialog()
{
    QString suggestion = localFilePath();
    if (suggestion.isEmpty()) {
        const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1String("/OkularInk");
        QDir().mkpath(folder);
        const QString stem = folder + QLatin1String("/Note ") + QDate::currentDate().toString(Qt::ISODate);
        suggestion = stem + QLatin1String(".okink.json");
        for (int number = 2; QFileInfo::exists(suggestion); ++number) {
            suggestion = stem + QStringLiteral(" (%1).okink.json").arg(number);
        }
    }
    const QString chosen = QFileDialog::getSaveFileName(widget(), i18n("Save Note As"), suggestion, noteFilter());
    const QString path = withSuffix(widget(), chosen, QStringLiteral(".okink.json"));
    if (path.isEmpty()) {
        return false;
    }
    return write(path, true); // overwriting was confirmed in the dialog
}

bool CanvasPart::save()
{
    m_view->finishInteraction();
    if (localFilePath().isEmpty()) {
        return saveWithDialog();
    }
    return saveFile();
}

bool CanvasPart::saveFile()
{
    return write(localFilePath(), false);
}

bool CanvasPart::saveAs(const QUrl &url)
{
    m_view->finishInteraction();
    return url.isLocalFile() && write(url.toLocalFile(), true);
}

void CanvasPart::slotSave()
{
    save();
}

void CanvasPart::slotSaveAs()
{
    m_view->finishInteraction();
    saveWithDialog();
}

void CanvasPart::updateCaption()
{
    Q_EMIT setWindowCaption(url().isEmpty() ? i18n("New Note") : url().fileName());
}

void CanvasPart::guiActivateEvent(KParts::GUIActivateEvent *event)
{
    KParts::ReadWritePart::guiActivateEvent(event);
    if (event->activated()) {
        loadSettings(); // another note may have changed them
        updateCaption();
    } else if (widget()) {
        m_view->finishInteraction();
        autosave();
    }
}

bool CanvasPart::openDocument(const QUrl &url, uint page)
{
    Q_UNUSED(page);
    return openUrl(url);
}

void CanvasPart::goToPage(uint page)
{
    Q_UNUSED(page);
}

void CanvasPart::startPresentation()
{
}

QStringList CanvasPart::supportedMimeTypes() const
{
    return {QStringLiteral("application/json")};
}

void CanvasPart::showSourceLocation(const QString &fileName, int line, int column, bool showGraphically)
{
    Q_UNUSED(fileName);
    Q_UNUSED(line);
    Q_UNUSED(column);
    Q_UNUSED(showGraphically);
}

void CanvasPart::clearLastShownSourceLocation()
{
}

bool CanvasPart::areSourceLocationsShownGraphically() const
{
    return false;
}

void CanvasPart::setShowSourceLocationsGraphically(bool show)
{
    Q_UNUSED(show);
}

bool CanvasPart::isWatchFileModeEnabled() const
{
    return false;
}

void CanvasPart::setWatchFileModeEnabled(bool enable)
{
    Q_UNUSED(enable);
}

bool CanvasPart::openNewFilesInTabs() const
{
    // the same setting the Okular part uses
    const QString configFile = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QLatin1String("/okularpartrc");
    const KSharedConfig::Ptr config = KSharedConfig::openConfig(configFile);
    config->reparseConfiguration();
    return config->group(QStringLiteral("General")).readEntry("ShellOpenFileInTabs", true);
}

QWidget *CanvasPart::getSideContainer() const
{
    return m_side;
}

bool CanvasPart::activateTabIfAlreadyOpenFile() const
{
    return true; // two tabs editing one note would only produce conflicts
}

#include "moc_canvaspart.cpp"
