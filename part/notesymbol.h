/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_NOTESYMBOL_H
#define OKULARINK_NOTESYMBOL_H

#include <QString>

namespace Okular
{
class Annotation;
class NormalizedPoint;
class Page;
class StampAnnotation;
}

/**
 * The symbol of a handwritten note on a page: a small stamp. Note annotations (AText) always come out
 * 24 points large, whatever their rectangle says, so they are only used in documents of the first version.
 */
namespace NoteSymbol
{
bool isSymbol(const Okular::Annotation *annotation);
/** Whether it is one of the large symbols of the first version. */
bool isLarge(const Okular::Annotation *annotation);
/** Its name now, even if the document still has an earlier one. @p documentPath is empty if it is not a local file. */
QString toolTip(const Okular::Annotation *annotation, const QString &documentPath);
/** @p topLeft is on the page as displayed; the symbol is kept completely on the page. */
Okular::StampAnnotation *create(const Okular::Page *page, const Okular::NormalizedPoint &topLeft, const QString &contents);
}

#endif
