/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_TOOLBARARROW_H
#define OKULARINK_TOOLBARARROW_H

class QWidget;

namespace Ink
{
/** The button for what does not fit into a toolbar gets an arrow in the colour of the text; the built-in one is black. */
void showToolBarArrows(QWidget *window);
}

#endif
