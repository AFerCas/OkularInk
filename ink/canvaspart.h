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

#include "inkbrush.h"

#include <KParts/ReadWritePart>

#include <QList>
#include <QPointer>
#include <QPointF>
#include <QTimer>
#include <QUrl>

class CanvasDocument;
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

Q_SIGNALS:
    void enableCloseAction(bool enable);
    void urlsDropped(const QList<QUrl> &urls);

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
    void slotZoomIn();
    void slotZoomOut();
    void slotActualSize();
    void slotMenu(QPoint globalPos, QPointF pos);

private:
    void setupActions();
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
    void rebuildWidthMenu();
    void updateColorIcon();
    void updateCaption();
    bool write(const QString &path, bool overwrite);
    bool saveWithDialog();
    /** Only over the version this note was read from or written to. False if it is still unsaved. */
    bool autosave();

    CanvasDocument *m_document;
    CanvasView *m_view;
    QPointer<QWidget> m_side;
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
    QTimer m_autosaveTimer;
    bool m_autosaveBlocked = false; ///< the file was changed elsewhere, only a person can decide
    QActionGroup *m_widthGroup = nullptr;
    QActionGroup *m_backgroundGroup = nullptr;
    QActionGroup *m_paperGroup = nullptr;
};

#endif
