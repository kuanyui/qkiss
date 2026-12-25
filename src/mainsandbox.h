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

#ifndef MAINSANDBOX_H
#define MAINSANDBOX_H

#include <QtGlobal>

#ifdef Q_OS_LINUX
class QWidget;

/// What `sandboxMainProcess()` did.
enum class MainSandboxStatus {
    /// The seccomp filter is on.
    Applied,
    /// Built with AddressSanitizer or LeakSanitizer, which need ptrace() at exit: no filter, only a log line.
    SkippedForSanitizer,
    /// No filter for this CPU architecture yet: only x86_64 and aarch64, little-endian.
    UnsupportedArchitecture,
    /// The kernel refused it: e.g. it has no seccomp, or it runs under qemu-user or in a container that forbids it.
    Failed,
    /// The filter is on, but the extra filter of `denyNetwork` failed: new IPv4 / IPv6 sockets still work.
    DenyNetworkFailed,
};

struct MainSandboxResult {
    MainSandboxStatus status;
    /// For `Failed`: the step that failed, e.g. "no_new_privs".
    const char *failedStep;
    /// For `Failed`: the errno of that step, or 0 when it has none.
    int error;
};

/**
 * Sandbox for the main process of a GUI app (Linux only): a seccomp filter that turns off the system calls that a GUI app
 * never needs, but that kernel exploits often use (io_uring, namespaces, bpf, ptrace...).
 * It also turns off TIOCSTI and TIOCLINUX, which type text into the terminal that started the program.
 *
 * Unlike a sandbox for helper programs that only parse files (e.g. extractorsandbox.h), it limits no files, and allows the
 * sockets that a GUI app uses (local ones, the network and netlink): a GUI app needs X11 / Wayland, D-Bus, audio and the GPU,
 * and opens files from anywhere.
 * With `denyNetwork` (the option `--deny-network`), it also blocks new IPv4 / IPv6 sockets, so the program cannot connect to the
 * network. Local sockets still work, but X11 over TCP does not, e.g. `ssh -X`.
 * It also sets no_new_privs, which seccomp needs (without root): no child process can gain privileges, e.g. via setuid.
 * Every thread and every child process inherits both, and they can never be removed.
 * So open files and links through `ZDesktopServices` (its `install()` makes `QDesktopServices::openUrl()` go there):
 * the app that opens them must not inherit them.
 *
 * Call it at the start of `main()`, before creating the `QApplication`, i.e. before any other thread exists.
 * It never ends the program: show its result with `warnIfMainProcessIsNotSandboxed()`.
 */
MainSandboxResult sandboxMainProcess(bool denyNetwork);

/**
 * Shows a warning dialog when `result` is `UnsupportedArchitecture`, `Failed` or `DenyNetworkFailed`.
 * Nothing for `Applied`, nor for `SkippedForSanitizer` (a developer build: the log says it).
 * Call it after creating the `QApplication`, e.g. after showing the main window, as `parent`.
 */
void warnIfMainProcessIsNotSandboxed(const MainSandboxResult &result, QWidget *parent);
#endif

#endif // MAINSANDBOX_H
