/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_CANVASPART_H
#define OKULARINK_CANVASPART_H

// The canvas is linked statically into the executable: KDocumentViewer must not be imported from okularpart.
#ifndef OKULARPART_STATIC_DEFINE
#define OKULARPART_STATIC_DEFINE
#endif
#include "interfaces/viewerinterface.h"
#include "kdocumentviewer.h"

#include "canvasdocument.h"
#include "inkbrush.h"
#include "notedraft.h"

#include <KParts/ReadWritePart>

#include <QElapsedTimer>
#include <QList>
#include <QPointF>
#include <QTimer>
#include <QUrl>

class CanvasView;
class KActionMenu;
class QAction;
class QActionGroup;
class QMimeType;
class KConfigGroup;

/** The part behind a handwritten note tab. */
class CanvasPart : public KParts::ReadWritePart, public KDocumentViewer, public Okular::ViewerInterface
{
    Q_OBJECT
    Q_INTERFACES(KDocumentViewer)
    Q_INTERFACES(Okular::ViewerInterface)

public:
    explicit CanvasPart(QObject *parent = nullptr);
    ~CanvasPart() override;

    bool openUrl(const QUrl &url) override;
    bool closeUrl() override;
    bool closeUrl(bool promptToSave) override;
    bool queryClose() override;
    bool save() override;
    bool saveAs(const QUrl &url) override;

    bool openDocument(const QUrl &url, uint page) override;
    void goToPage(uint page) override;
    void startPresentation() override;
    QStringList supportedMimeTypes() const override;

    void showSourceLocation(const QString &fileName, int line, int column, bool showGraphically = true) override;
    void clearLastShownSourceLocation() override;
    bool areSourceLocationsShownGraphically() const override;
    void setShowSourceLocationsGraphically(bool show) override;
    bool isWatchFileModeEnabled() const override;
    void setWatchFileModeEnabled(bool enable) override;
    bool openNewFilesInTabs() const override;
    QWidget *getSideContainer() const override;

    Q_INVOKABLE bool activateTabIfAlreadyOpenFile() const;
    /** Ends what the pen or keyboard is doing and saves without asking; a note without a file into its draft. */
    Q_INVOKABLE void saveOpenWork();
    /** Continues a note that an earlier run left in @p path (see NoteDraft). */
    Q_INVOKABLE bool openDraft(const QString &path);
    /** Another name for the file, or a first one in the notes folder. Returns why not, or an empty string. */
    Q_INVOKABLE QString renameNote(const QString &name);
    /** For tests; milliseconds. */
    Q_INVOKABLE void setAutosaveTimes(int delay, int maximum);

Q_SIGNALS:
    void enableCloseAction(bool enable);
    void urlsDropped(const QList<QUrl> &urls);
    /** After every try to save by itself; empty if it worked. */
    void saveStateChanged(const QString &problem);

protected:
    bool openFile() override;
    bool saveFile() override;
    void guiActivateEvent(KParts::GUIActivateEvent *event) override;

private Q_SLOTS:
    void slotSave();
    void slotSaveAs();
    void slotExportPdf();
    void slotInsertImage();
    void slotInsertPdf();
    void slotColor();
    void slotUndo();
    void slotRedo();
    void slotPaste();
    void slotAutosave();
    void slotHelp();
    void slotZoomIn();
    void slotZoomOut();
    void slotActualSize();
    void slotMenu(QPoint globalPos, QPointF pos);

private:
    void setupActions();
    void updatePaperMenu();
    QWidget *createSelectionBar();
    static KConfigGroup settings();
    void loadSettings();
    void saveSettings();
    void savePaper(); ///< only when chosen, not from an old note that happens to be open
    void selectPen(Ink::Tool tool);
    /** For the selection if there is one, else for the text tool or the pen. */
    void applyColor(const QColor &color);
    void applyEraser();
    void updateTools();
    void updateMarkdown();
    void rebuildWidthMenu();
    void updateColorIcon();
    void applyBold(bool bold);
    void updateCaption();
    void updateModified();
    void noteChanged();
    void scheduleAutosave();
    bool wantsSaving() const;
    bool autosaved(CanvasDocument::SaveResult result, const QString &error);
    void setProblem(const QString &problem);
    bool write(const QString &path, bool overwrite);
    void savedAs(const QString &path);
    bool saveWithDialog();
    /** Only over the version this note was read from or written to. False if it is still unsaved. */
    bool autosave();

    CanvasDocument *m_document;
    CanvasView *m_view;
    QList<Ink::Brush> m_brushes; ///< indexed by Ink::Tool
    Ink::Tool m_tool = Ink::Tool::Ballpoint;
    QAction *m_colorAction = nullptr;
    KActionMenu *m_widthAction = nullptr;
    KActionMenu *m_eraserAction = nullptr;
    KActionMenu *m_zoomAction = nullptr;
    QActionGroup *m_colorGroup = nullptr;
    QActionGroup *m_eraserSizeGroup = nullptr;
    QActionGroup *m_eraserKindGroup = nullptr;
    QList<QAction *> m_selectionActions;
    double m_textSize = 14;
    QColor m_textColor = QColor(0x11, 0x11, 0x11);
    double m_eraserSize = 8;
    bool m_eraseWhole = false;
    bool m_textBold = false;
    QAction *m_boldAction = nullptr;
    QAction *m_markdownAction = nullptr;
    QAction *m_codeAction = nullptr;
    QTimer m_autosaveTimer;
    int m_autosaveDelay = 4000; ///< after the last change
    int m_autosaveMaximum = 30000; ///< after the first one, if there is no pause
    QElapsedTimer m_unsavedSince;
    int m_failures = 0;
    bool m_discarded = false; ///< somebody said that this note is not wanted
    NoteDraft m_draft;
    bool m_autosaveBlocked = false; ///< the file was changed elsewhere, only a person can decide
    QActionGroup *m_widthGroup = nullptr;
    QActionGroup *m_backgroundGroup = nullptr;
    QActionGroup *m_paperGroup = nullptr;
};

#endif
