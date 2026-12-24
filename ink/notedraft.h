/*
    SPDX-FileCopyrightText: 2026 OkularInk contributors
    SPDX-License-Identifier: GPL-2.0-or-later
*/
#ifndef OKULARINK_NOTEDRAFT_H
#define OKULARINK_NOTEDRAFT_H

#include <QString>
#include <QStringList>

#include <memory>

class QLockFile;

/**
 * The copy of a note that has no file yet, in the data folder of the program. A lock next to it tells
 * whether the program that writes it is still running, so that several windows and programs do not mix.
 */
class NoteDraft
{
public:
    NoteDraft();
    /** Gives up the lock but leaves the file. */
    ~NoteDraft();

    static QString folder();
    /** Files left behind by programs that no longer run. */
    static QStringList abandoned();
    static void discard(const QString &path);

    /** Where to write; a new name the first time. Empty if there can be no draft. */
    QString path();
    /** Continues an abandoned draft. False if somebody else has it. */
    bool adopt(const QString &path);
    /** Leaves the file for the next start. */
    void release();
    /** The note was saved or is not wanted. */
    void remove();

private:
    QString m_path;
    std::unique_ptr<QLockFile> m_lock;
};

#endif
