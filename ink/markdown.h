/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_MARKDOWN_H
#define OKULARINK_MARKDOWN_H

#include <QColor>
#include <QPointF>
#include <QString>

class QPainter;

/**
 * The subset of Markdown that typed texts of a note understand: headings, lists, bold, italic, struck out, code,
 * links (as text) and code blocks. Unlike in full Markdown every line break stays, because a note is not an
 * article. HTML is ordinary text and pictures are only their description, so nothing is ever loaded.
 */
namespace Markdown
{
/** Whether a line opens a code block, so that the text needs layout() even if it is not Markdown. */
bool hasCodeBlock(const QString &text);
/** Whether line number @p line of @p text is in a code block, the ``` lines included. */
bool isInCodeBlock(const QString &text, int line);
/** Puts the text between ``` lines, or takes them away if it is exactly one code block. */
QString toggledCodeBlock(const QString &text);

/**
 * Lays out text of @p pixels size in a box of @p width pixels and returns the height; paints it with the pen of
 * @p painter if there is one. Without @p rich only code blocks are special.
 */
double layout(const QString &text, int pixels, double width, bool bold, bool rich, QPainter *painter, const QColor &paper);
}

#endif
