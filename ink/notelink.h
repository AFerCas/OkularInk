/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_NOTELINK_H
#define OKULARINK_NOTELINK_H

#include <QString>

/**
 * A handwritten note that belongs to a place in a document.
 *
 * In the document it is an ordinary note annotation. The last line of its text is the path of the note
 * file when it was made, relative to the folder of the document and with forward slashes.
 */
namespace NoteLink
{
enum class Status { Ok, NotALink, Unsafe, Missing };

/** Whether the text of an annotation names a note. Says nothing about whether the path may be followed. */
bool isLink(const QString &contents);
QString contents(const QString &label, const QString &relativePath);

/**
 * Where the link leads. Documents come from anywhere, so only files in the folder of the document or below
 * are accepted, also after following symbolic links. @p file is set for Ok and Missing.
 */
Status resolve(const QString &documentPath, const QString &contents, QString *file);

/**
 * Creates an empty note in the folder "<document> notes" beside the document, never over an existing file.
 * Returns the relative path, or an empty string and the reason in @p error.
 */
QString create(const QString &documentPath, QString *error);

/** The name of a note as people see it: the file name without ".okink.json". */
QString title(const QString &path);

/**
 * The note in @p folder that was called @p fileName before OkularInk renamed it, or an empty string. Every note
 * keeps its earlier file names ("formerNames"), so symbols in documents still find it.
 */
QString renamed(const QString &folder, const QString &fileName);
}

#endif
