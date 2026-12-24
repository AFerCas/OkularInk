/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_CANVASPARTFACTORY_H
#define OKULARINK_CANVASPARTFACTORY_H

class QObject;
namespace KParts
{
class ReadWritePart;
}

/** A new, empty CanvasPart. This keeps the part's interface headers out of the shell. */
KParts::ReadWritePart *createCanvasPart(QObject *parent);

#endif
