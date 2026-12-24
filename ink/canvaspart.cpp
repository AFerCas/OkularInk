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
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QPixmap>
#include <QStandardPaths>
#include <QToolButton>
#include <QUndoStack>

namespace
{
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

    QLabel *side = new QLabel(i18n("Handwritten note\n\nPan: middle button, Space+drag, wheel or two fingers.\nZoom: Ctrl+wheel or pinch.\nDelete key removes the selection."));
    side->setWordWrap(true);
    side->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    side->setMargin(8);
    m_side = side;

    for (const Ink::Tool tool : {Ink::Tool::Ballpoint, Ink::Tool::Fountain, Ink::Tool::Pencil, Ink::Tool::Marker, Ink::Tool::Highlighter}) {
        m_brushes.append(Ink::defaultBrush(tool));
    }

    setupActions();

    connect(m_view, &CanvasView::urlsDropped, this, &CanvasPart::urlsDropped);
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
        updateColorIcon();
    });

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
    KStandardAction::paste(this, SLOT(slotPaste()), ac);
    KStandardAction::zoomIn(this, SLOT(slotZoomIn()), ac);
    KStandardAction::zoomOut(this, SLOT(slotZoomOut()), ac);
    KStandardAction::actualSize(this, SLOT(slotActualSize()), ac);

    QActionGroup *tools = new QActionGroup(this);
    const auto addTool = [ac, tools](const char *name, const QString &text, const QIcon &icon) {
        QAction *action = ac->addAction(QString::fromLatin1(name));
        action->setText(text);
        action->setIcon(icon);
        action->setCheckable(true);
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
        connect(action, &QAction::triggered, this, [this, mode]() { m_view->setMode(mode); });
    };
    addMode("canvas_eraser", i18n("Eraser"), themeIcon("okularink-eraser", "draw-eraser"), CanvasView::Mode::Eraser);
    addMode("canvas_lasso", i18n("Lasso"), themeIcon("okularink-lasso", "edit-select"), CanvasView::Mode::Lasso);
    addMode("canvas_arrange", i18n("Arrange Items"), QIcon::fromTheme(QStringLiteral("transform-move")), CanvasView::Mode::Arrange);

    m_colorAction = ac->addAction(QStringLiteral("canvas_color"));
    m_colorAction->setText(i18n("Color"));
    connect(m_colorAction, &QAction::triggered, this, &CanvasPart::slotColor);

    m_widthAction = new KActionMenu(QIcon::fromTheme(QStringLiteral("draw-line")), i18n("Width"), this);
    m_widthAction->setPopupMode(QToolButton::InstantPopup);
    ac->addAction(QStringLiteral("canvas_width"), m_widthAction);
    m_widthGroup = new QActionGroup(this);

    KActionMenu *background = new KActionMenu(QIcon::fromTheme(QStringLiteral("view-grid")), i18n("Background"), this);
    background->setPopupMode(QToolButton::InstantPopup);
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
   <Action name="edit_paste"/>
   <Separator/>
   <Action name="canvas_insert_image"/>
   <Action name="canvas_insert_pdf"/>
  </Menu>
  <Menu name="view"><text>&amp;View</text>
   <Action name="view_zoom_in"/>
   <Action name="view_zoom_out"/>
   <Action name="view_actual_size"/>
   <Action name="canvas_background"/>
  </Menu>
  <Menu name="settings"><text>&amp;Settings</text>
   <Action name="show_leftpanel" group="show_merge"/>
  </Menu>
 </MenuBar>
 <ToolBar name="mainToolBar"><text>Main Toolbar</text>
  <Action name="canvas_ballpoint"/>
  <Action name="canvas_fountain"/>
  <Action name="canvas_pencil"/>
  <Action name="canvas_marker"/>
  <Action name="canvas_highlighter"/>
  <Action name="canvas_eraser"/>
  <Action name="canvas_lasso"/>
  <Action name="canvas_arrange"/>
  <Separator/>
  <Action name="canvas_color"/>
  <Action name="canvas_width"/>
  <Action name="canvas_background"/>
  <Separator/>
  <Action name="canvas_insert_image"/>
  <Action name="canvas_insert_pdf"/>
  <Separator/>
  <Action name="edit_undo"/>
  <Action name="edit_redo"/>
  <Separator/>
  <Action name="file_save"/>
  <Action name="file_save_as"/>
  <Action name="canvas_export_pdf"/>
 </ToolBar>
</gui>
)"));
}

void CanvasPart::selectPen(Ink::Tool tool)
{
    m_tool = tool;
    m_view->setBrush(m_brushes.at(static_cast<int>(tool)));
    m_view->setMode(CanvasView::Mode::Pen);
    updateColorIcon();
    rebuildWidthMenu();
}

void CanvasPart::updateColorIcon()
{
    QPixmap swatch(32, 32);
    swatch.fill(m_document->onPaper(m_brushes.at(static_cast<int>(m_tool))).color);
    m_colorAction->setIcon(QIcon(swatch));
}

void CanvasPart::rebuildWidthMenu()
{
    qDeleteAll(m_widthGroup->actions()); // also removes them from the menu
    const QList<double> sizes = Ink::standardSizes(m_tool);
    for (const double size : sizes) {
        QAction *action = m_widthGroup->addAction(i18nc("pen width in points", "%1 pt", size));
        action->setCheckable(true);
        action->setChecked(qFuzzyCompare(size, m_brushes.at(static_cast<int>(m_tool)).size));
        connect(action, &QAction::triggered, this, [this, size]() {
            Ink::Brush &brush = m_brushes[static_cast<int>(m_tool)];
            brush.size = size;
            m_view->setBrush(brush);
        });
        m_widthAction->addAction(action);
    }
}

void CanvasPart::slotColor()
{
    Ink::Brush &brush = m_brushes[static_cast<int>(m_tool)];
    const QColor color = QColorDialog::getColor(brush.color, widget(), i18n("Pen Color"));
    if (color.isValid()) {
        brush.color = color;
        m_view->setBrush(brush);
        updateColorIcon();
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
    m_view->pasteImage();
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
    m_view->resetView();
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
    if (!isReadWrite() || !isModified()) {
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
        updateCaption();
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
