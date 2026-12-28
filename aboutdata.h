/*
    SPDX-FileCopyrightText: 2007 Pino Toscano <pino@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later
*/

#ifndef _ABOUTDATA_H_
#define _ABOUTDATA_H_

#include <KAboutData>

#include "core/version.h"

#include <KLocalizedString>

inline KAboutData okularAboutData()
{
    // OkularInk: own visible name and no bug address. The component name stays "okular",
    // XMLGUI files, data folders, settings and translations are looked up with it.
    KAboutData about(QStringLiteral("okular"),
                     QStringLiteral("OkularInk"),
                     QStringLiteral(OKULAR_VERSION_STRING),
                     i18n("OkularInk, a document viewer for handwriting"),
                     KAboutLicense::GPL,
                     i18n("(C) 2002 Wilco Greven, Christophe Devriese\n"
                          "(C) 2004-2005 Enrico Ros\n"
                          "(C) 2005 Piotr Szymanski\n"
                          "(C) 2004-2017 Albert Astals Cid\n"
                          "(C) 2006-2009 Pino Toscano"),
                     i18n("OkularInk is an unofficial fork based on Okular 26.12.0. It is not made or supported by KDE, "
                          "please do not report its bugs to KDE. The original Okular: https://okular.kde.org"),
                     QStringLiteral("https://okular.kde.org"),
                     QString());
    about.setOrganizationDomain(QByteArray("okularink.invalid"));
    about.setDesktopFileName(QStringLiteral("org.okularink.OkularInk"));

    about.addAuthor(i18n("Pino Toscano"), i18n("Former maintainer"), QStringLiteral("pino@kde.org"));
    about.addAuthor(i18n("Tobias Koenig"), i18n("Lots of framework work, FictionBook backend and former ODT backend"), QStringLiteral("tokoe@kde.org"));
    about.addAuthor(i18n("Albert Astals Cid"), i18n("Developer"), QStringLiteral("aacid@kde.org"));
    about.addAuthor(i18n("Piotr Szymanski"), i18n("Created Okular from KPDF codebase"), QStringLiteral("djurban@pld-dc.org"));
    about.addAuthor(i18n("Enrico Ros"), i18n("KPDF developer"), QStringLiteral("eros.kde@email.it"));
    about.addCredit(i18n("Eugene Trounev"), i18n("Annotations artwork"), QStringLiteral("eugene.trounev@gmail.com"));
    about.addCredit(i18n("Jiri Baum - NICTA"), i18n("Table selection tool"), QStringLiteral("jiri@baum.com.au"));
    about.addCredit(i18n("Fabio D'Urso"), i18n("Annotation improvements"), QStringLiteral("fabiodurso@hotmail.it"));

    return about;
}

#endif
