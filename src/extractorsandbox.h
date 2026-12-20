/**************************************************************************
* QKiSS - A modern implementation of KiSS (Kisekae) viewer in Qt 6.
*
* Copyright (C) 2026 ono ono (kuanyui) <azazabc123@gmail.com>
*
* This program is free software: you can redistribute it and/or modify
* it under the terms of the GNU General Public License as published by
* the Free Software Foundation, either version 3 of the License, or
* (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
* GNU General Public License for more details.
*
* You should have received a copy of the GNU General Public License
* along with this program.  If not, see <http://www.gnu.org/licenses/>.
**************************************************************************/

#ifndef EXTRACTORSANDBOX_H
#define EXTRACTORSANDBOX_H

#include <QString>
#include <QCoreApplication>

class QProcess;

class ExtractorSandbox {
    Q_DECLARE_TR_FUNCTIONS(ExtractorSandbox)
public:
    /**
     * Sandbox for the external LZH extractors (lha, unar), which parse untrusted archives.
     *
     * Call this function **before** each `process->start(programPath, ...)`.
     *
     * @param process
     * @param programPath
     *
     * On Linux, the programPath that `process` starts runs under Landlock and seccomp. The program confined by this sandbox:
     * - Can read the system folders (`/usr`, `/etc`...) and `archiveFilePath`, but nothing else: nothing in the home folder.
     *   A helper program of the AppImage can also read its own folder in `ExtractorSandbox::appImageHelpersDirPath()`, which has its libraries.
     * - Can write the files only beneath `writableDirPath`, when it is given.
     * - Can run only programs from the system folders, and `programPath` itself.
     * - Cannot create sockets or namespaces, use io_uring, read other processes' memory, or send them signals.
     * - Cannot type text into the terminal that started QKiSS. (avoid TTY injection via `ioctl()` + `TIOCSTI`/`TIOCLINUX`)
     *
     * @param archiveFilePath
     *
     * - `archiveFilePath` can be empty, when running the program for only testing (e.g. `lha` with no arguments).
     * - Each limit applies only when the kernel supports it. On other platforms, this does nothing.
     * - If the sandbox cannot be set up, the program does not start: `process` emits `errorOccurred(QProcess::FailedToStart)` and no `finished`.
     *   Its `errorString()` names the failed step, e.g. "Child process modifier reported error: LZH extractor sandbox: Landlock: Permission denied".
     *   Connect `errorOccurred` before `start()`: other start failures (e.g. fork() fails) emit it inside `start()`.
     *
     */
    static void setupSandbox(QProcess *process, const QString &programPath, const QString &archiveFilePath = QString(), const QString &writableDirPath = QString());
#ifdef Q_OS_LINUX
    /**
     * - This is used by AppImage only.
     * - The term `helper` is borrowed from MacOS' `*.app/Contents/Helpers/`, the concept is "The bundled programs which may be executed by the main application"
     * - This function is for Landlock, to allow the path of helpers.
     * - The folder of the helper programs that come with the AppImage: `usr/lib/qkiss/helpers/`, next to `usr/bin/qkiss`.
     * Each program has a folder of its own: `lha/lha`, and `unar/bin/unar` with its libraries in `unar/lib/`.
     * - A distro package has no such folder.
     */
    static QString appImageHelpersDirPath();
#endif  // Q_OS_LINUX
};


#endif // EXTRACTORSANDBOX_H
