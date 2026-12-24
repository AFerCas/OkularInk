/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#include "notedraft.h"

#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QStandardPaths>
#include <QUuid>

namespace
{
std::unique_ptr<QLockFile> lock(const QString &path)
{
    auto file = std::make_unique<QLockFile>(path + QLatin1String(".lock"));
    file->setStaleLockTime(0); // however old, it counts as long as its program runs
    if (!file->tryLock(0)) {
        file.reset();
    }
    return file;
}
}

NoteDraft::NoteDraft() = default;
NoteDraft::~NoteDraft() = default;

QString NoteDraft::folder()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QLatin1String("/unsaved-notes");
}

QStringList NoteDraft::abandoned()
{
    QStringList paths;
    const QDir dir(folder());
    const QStringList names = dir.entryList({QStringLiteral("*.okink.json")}, QDir::Files, QDir::Time | QDir::Reversed);
    for (const QString &name : names) {
        const QString path = dir.filePath(name);
        if (lock(path)) {
            paths.append(path);
        }
    }
    return paths;
}

void NoteDraft::discard(const QString &path)
{
    NoteDraft draft;
    if (draft.adopt(path)) {
        draft.remove();
    }
}

QString NoteDraft::path()
{
    if (m_path.isEmpty() && QDir().mkpath(folder())) {
        adopt(folder() + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces) + QLatin1String(".okink.json"));
    }
    return m_path;
}

bool NoteDraft::adopt(const QString &path)
{
    std::unique_ptr<QLockFile> file = lock(path);
    if (!file) {
        return false;
    }
    m_lock = std::move(file);
    m_path = path;
    return true;
}

void NoteDraft::release()
{
    m_lock.reset();
    m_path.clear();
}

void NoteDraft::remove()
{
    if (!m_path.isEmpty()) {
        QFile::remove(m_path);
        release();
    }
}
