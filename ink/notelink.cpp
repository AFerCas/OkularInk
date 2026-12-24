/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "notelink.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace NoteLink
{
static QString lastLine(const QString &contents)
{
    QString text = contents;
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text.trimmed().section(QLatin1Char('\n'), -1).trimmed();
}

bool isLink(const QString &contents)
{
    return lastLine(contents).endsWith(QLatin1String(".okink.json"), Qt::CaseInsensitive);
}

QString contents(const QString &label, const QString &relativePath)
{
    return label + QLatin1Char('\n') + relativePath;
}

Status resolve(const QString &documentPath, const QString &contents, QString *file)
{
    if (!isLink(contents)) {
        return Status::NotALink;
    }
    const QString path = lastLine(contents);
    // "C:x" is relative to the current folder of drive C
    const bool drive = path.size() > 1 && path.at(1) == QLatin1Char(':');
    if (drive || path.contains(QLatin1Char('\\')) || path.startsWith(QLatin1Char('/')) || QDir::isAbsolutePath(path)) {
        return Status::Unsafe;
    }
#ifdef Q_OS_WIN
    if (path.contains(QLatin1Char(':'))) { // alternate data streams
        return Status::Unsafe;
    }
#endif
    const QString clean = QDir::cleanPath(path);
    if (clean == QLatin1String("..") || clean.startsWith(QLatin1String("../"))) {
        return Status::Unsafe;
    }

    const QDir folder = QFileInfo(documentPath).absoluteDir();
    const QFileInfo target(folder.absoluteFilePath(clean));
    *file = target.absoluteFilePath();
    if (!target.isFile()) {
        return Status::Missing;
    }
    QString root = folder.canonicalPath();
    if (!root.endsWith(QLatin1Char('/'))) {
        root += QLatin1Char('/');
    }
    return target.canonicalFilePath().startsWith(root) ? Status::Ok : Status::Unsafe;
}

QString create(const QString &documentPath, QString *error)
{
    const QFileInfo document(documentPath);
    const QString folderName = document.completeBaseName() + QLatin1String(" notes");
    const QDir folder(document.absoluteDir().absoluteFilePath(folderName));
    if (!QDir().mkpath(folder.absolutePath())) {
        *error = QDir::toNativeSeparators(folder.absolutePath());
        return QString();
    }

    for (int number = 1;; ++number) {
        const QString title = QStringLiteral("Note %1").arg(number);
        const QString name = title + QLatin1String(".okink.json");
        QFile file(folder.absoluteFilePath(name));
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (file.exists()) {
                continue;
            }
            *error = file.errorString();
            return QString();
        }
        QJsonObject root;
        root.insert(QStringLiteral("version"), 1);
        root.insert(QStringLiteral("title"), title);
        root.insert(QStringLiteral("background"), QStringLiteral("plain"));
        root.insert(QStringLiteral("strokes"), QJsonArray());
        root.insert(QStringLiteral("items"), QJsonArray());
        const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
        if (file.write(json) != json.size() || !file.flush()) {
            *error = file.errorString();
            file.remove(); // created just now
            return QString();
        }
        return folderName + QLatin1Char('/') + name;
    }
}
}
