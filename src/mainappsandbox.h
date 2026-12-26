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

#ifndef MAINAPPSANDBOX_H
#define MAINAPPSANDBOX_H

#include <QtGlobal>

#ifdef Q_OS_LINUX
#include <QCoreApplication>
#include <QString>
#include <QStringList>

class QCommandLineParser;
class QWidget;

/**
 *  - Sandbox for the main Qt app process.
 *    - (The sandbox for LZH extractor is in `extractorsandbox.cpp`)
 *  - This is currently for Linux only, use seccomp and Landlock.
 *
 * # seccomp (`mainappsandboxseccomp.cpp`)
 *
 *   ====> always on.
 *
 *   - Blocks the system calls that a GUI app never needs, but exploits often use (e.g. io_uring, namespaces, bpf, ptrace).
 *   - Blocks `TIOCSTI` and `TIOCLINUX` (typing text into the terminal that started QKiSS).
 *   - Unlike `ExtractorSandbox`: allows any file, and the sockets of a GUI app (local, IPv4 / IPv6, netlink).
 *   - `--deny-network`: also blocks IPv4 / IPv6 sockets. (X11 over TCP, e.g. `ssh -X`, stops working too.)
 *   - Also sets `no_new_privs` (required by seccomp): no child process can gain privileges (e.g. via setuid).
 *
 * # Landlock (`mainappsandboxlandlock.cpp`)
 *
 *   ====> Enable only when `--enable-filesystem-sandbox`.
 *
 *   - Read: `--allow-path-ro`
 *   - Read & write: `--allow-path-rw`
 *   - Execute: for extractors like `lha` (Because Landlock use whitelist. The paths extractors need also needed to be allowed by main app)
 *   - /proc: only /proc/self.
 *
 * - All threads and child processes inherit both layers, and the layers can never be removed.
 *   - So open files & URLs via `ZDesktopServices`, or the opened app inherits the layers too.
 *
 * Usage in `main()`:
 * 1. Before `QApplication`: `parseOptionsFromArgv()`, then `apply()`.
 * 2. Before `QCommandLineParser::process()`: `addOptionsToCommandLineParser()`.
 * 3. After `QCommandLineParser::process()`: quit if `validateParsedOptionsWithCommandLineParser()` or `showErrorIfFailed()` says so.
 * 4. After showing the main window: `showWarnings()`.
 */
class MainAppSandbox {
    Q_DECLARE_TR_FUNCTIONS(MainAppSandbox)
public:
    /// The sandbox options of the command line, and the file to open (Landlock allows it).
    struct Options {
        bool denyNetwork = false;
        bool enableFilesystemSandbox = false;
        QStringList readOnlyPaths;
        QStringList readWritePaths;
        /// The first positional argument, or a null string.
        QString file;
        /// The whole `argv` (with Qt's own options), for the error message of `validateParsedOptionsWithCommandLineParser()`.
        QStringList rawArguments;
    };

    /// What the seccomp layer did.
    enum class SeccompStatus {
        /// The seccomp filter is on.
        Applied,
        /// Built with AddressSanitizer / LeakSanitizer (they need `ptrace()` at exit). No filter, only a log line.
        SkippedForSanitizer,
        /// No filter for this CPU architecture yet: only x86_64 and aarch64, little-endian.
        UnsupportedArchitecture,
        /// The kernel refused the filter (e.g. no seccomp, qemu-user, or a container that forbids seccomp).
        Failed,
        /// The filter is on, but the extra filter of `--deny-network` failed. (IPv4 / IPv6 sockets still work.)
        DenyNetworkFailed,
    };

    struct SeccompResult {
        SeccompStatus status = SeccompStatus::Failed;
        /// For `Failed` and `DenyNetworkFailed`: the step that failed, e.g. "no_new_privs".
        const char *failedStep = nullptr;
        /// For `Failed` and `DenyNetworkFailed`: the errno of that step (or 0).
        int error = 0;
    };

    /// What the Landlock layer did.
    enum class LandlockStatus {
        /// `--enable-filesystem-sandbox` was not given.
        NotRequested,
        /// Landlock is on.
        Applied,
        /// This kernel has no Landlock: not built in, or disabled at boot.
        Unavailable,
        /// A step failed, e.g. a path of `--allow-path-ro` does not exist.
        Failed,
    };

    struct LandlockResult {
        LandlockStatus status = LandlockStatus::NotRequested;
        /// For `Applied`: the Landlock ABI version of this kernel.
        int abiVersion = 0;
        /// For `Failed`: the step that failed, and its path (or empty).
        QString failedStep = QString();
        QString path = QString();
        /// For `Failed`: the errno of that step (or 0).
        int error = 0;
    };

    struct Result {
        SeccompResult seccomp;
        LandlockResult landlock;
    };

    /// Reads the sandbox options from `argv` with `QCommandLineParser::parse()`, **BEFORE** `QApplication` exists.
    /// - Doesn't use `QCommandLineParser::process()`: it needs `QApplication`, which is too late for the sandbox.
    /// - Qt's own options (e.g. `-style fusion`) are still in `argv`, so they are declared too. (otherwise, `fusion` wiill be wrongly interpreted as file name.)
    /// - Later, `validateParsedOptionsWithCommandLineParser()` checks that the `QCommandLineParser` of `main()` reads the same options.
    static Options parseOptionsFromArgv(int argc, char **argv);

    /// Turns on seccomp, then Landlock (if `options.enableFilesystemSandbox`).
    /// - Call before `QApplication`: Landlock restricts only the calling thread, so no other thread may exist yet.
    /// - On an older Landlock ABI: applies what the kernel supports (see `showWarnings()`).
    /// - Never quits: show the result with `showErrorIfFailed()` and `showWarnings()`.
    /// - If Landlock fails, seccomp stays on until QKiSS shows the error and quits.
    static Result apply(const Options &options);

    /// Adds the sandbox options to `parser`, for `--help`, `parseOptionsFromArgv()` and `validateParsedOptionsWithCommandLineParser()`.
    static void addOptionsToCommandLineParser(QCommandLineParser &parser);

    /// Shows an error dialog and returns false (then the caller must quit) when:
    /// - `--allow-path-ro` / `--allow-path-rw` is given without `--enable-filesystem-sandbox`.
    /// - `parser` reads the sandbox options differently from `parseOptionsFromArgv()`. (The sandbox may not match the command line.)
    /// Call after `parser.process()`.
    static bool validateParsedOptionsWithCommandLineParser(const Options &options, const QCommandLineParser &parser);

    /// Shows an error dialog and returns true (then the caller must quit) when Landlock is `Unavailable` or `Failed`.
    /// - The user asked for the sandbox, so QKiSS must not run without it.
    /// @return true if success. false if failed.
    static bool showErrorIfFailed(const Result &result);

    /// Shows a warning dialog when:
    /// - seccomp is `UnsupportedArchitecture`, `Failed` or `DenyNetworkFailed`.
    ///   (Not for `SkippedForSanitizer`: a developer build, only the log says it.)
    /// - Landlock is on, but its ABI < 3 (cannot block `truncate()`).
    /// Call after showing the main window, as `parent`.
    static void showWarnings(const Result &result, QWidget *parent);

private:
    /// The seccomp layer (`mainappsandboxseccomp.cpp`).
    static SeccompResult applySeccomp(bool denyNetwork);
    /// The Landlock layer (`mainappsandboxlandlock.cpp`).
    static LandlockResult applyLandlock(const Options &options);
};
#endif   // Q_OS_LINUX

#endif // MAINAPPSANDBOX_H
