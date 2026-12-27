/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "notesymbol.h"

#include "core/annotations.h"
#include "core/page.h"
#include "notelink.h"
#include "settings.h"

#include <KLocalizedString>

#include <QDateTime>
#include <QRectF>
#include <QUuid>

namespace NoteSymbol
{
constexpr double Side = 12.0; // points, about one line of text

bool isSymbol(const Okular::Annotation *annotation)
{
    return annotation && (annotation->subType() == Okular::Annotation::AStamp || annotation->subType() == Okular::Annotation::AText) && NoteLink::isLink(annotation->contents());
}

bool isLarge(const Okular::Annotation *annotation)
{
    return isSymbol(annotation) && annotation->subType() == Okular::Annotation::AText;
}

QString toolTip(const Okular::Annotation *annotation, const QString &documentPath)
{
    QString file;
    const NoteLink::Status status = NoteLink::resolve(documentPath, annotation->contents(), &file);
    // a name for people even if the note is not there
    const QString name = NoteLink::title(status == NoteLink::Status::Ok ? file : annotation->contents().trimmed().section(QLatin1Char('\n'), -1).trimmed());
    QString text = QStringLiteral("<qt><b>") + name.toHtmlEscaped() + QStringLiteral("</b><div style=\"font-size: 4px;\"><hr /></div>") + i18n("Handwritten note").toHtmlEscaped();
    if (!annotation->author().isEmpty()) {
        text += QStringLiteral("<br>") + i18n("Author: %1", annotation->author().toHtmlEscaped());
    }
    if (status == NoteLink::Status::Missing) {
        text += QStringLiteral("<br>") + i18n("The note was not found.");
    }
    return text + QStringLiteral("</qt>");
}

Okular::StampAnnotation *create(const Okular::Page *page, const Okular::NormalizedPoint &topLeft, const QString &contents)
{
    const QSizeF size = page->sizeInPoints();
    const double width = qMin(1.0, Side / size.width());
    const double height = qMin(1.0, Side / size.height());
    const double left = qBound(0.0, topLeft.x, 1.0 - width);
    const double top = qBound(0.0, topLeft.y, 1.0 - height);
    // annotations are stored for the page as it is without rotation
    const auto stored = [page](double x, double y) {
        switch (page->rotation()) {
        case Okular::Rotation90:
            return QPointF(y, 1 - x);
        case Okular::Rotation180:
            return QPointF(1 - x, 1 - y);
        case Okular::Rotation270:
            return QPointF(1 - y, x);
        default:
            return QPointF(x, y);
        }
    };
    const QRectF rect = QRectF(stored(left, top), stored(left + width, top + height)).normalized();

    Okular::StampAnnotation *annotation = new Okular::StampAnnotation();
    annotation->setUniqueName(QStringLiteral("okularink-") + QUuid::createUuid().toString(QUuid::WithoutBraces));
    annotation->setStampIconName(QStringLiteral("okularink-note"));
    annotation->setBoundingRectangle(Okular::NormalizedRect(rect.left(), rect.top(), rect.right(), rect.bottom()));
    annotation->setContents(contents);
    annotation->window().setSummary(i18n("Handwritten note"));
    annotation->style().setColor(QColor(0xff, 0xd5, 0x4f));
    annotation->setAuthor(Okular::Settings::identityAuthor());
    annotation->setCreationDate(QDateTime::currentDateTime());
    annotation->setModificationDate(QDateTime::currentDateTime());
    return annotation;
}
}
