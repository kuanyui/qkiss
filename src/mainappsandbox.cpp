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

#include "mainappsandbox.h"

#ifdef Q_OS_LINUX
#include "logging.h"

#include <QCommandLineParser>
#include <QFile>
#include <QMessageBox>
#include <QSysInfo>

#include <cstring>

using namespace Qt::StringLiterals;

MainAppSandbox::Options MainAppSandbox::parseOptionsFromArgv(int argc, char **argv)
{
    // Dirty workaround: Recognize Qt app's built-in key-value options.
    // - From `QGuiApplication`, `QApplication`, and the xcb plugin.
    // - Qt also accepts them with `--` (What the fuck?).
    // - If one is missing here, `validateParsedOptionsWithCommandLineParser()` just refuses the command line.
    static const QStringList QT_OPTIONS_WITH_VALUE = {
        u"platform"_s, u"platformpluginpath"_s, u"platformtheme"_s, u"plugin"_s, u"qwindowgeometry"_s, u"qwindowtitle"_s,
        u"qwindowicon"_s, u"geometry"_s, u"title"_s, u"icon"_s, u"display"_s, u"name"_s, u"visual"_s, u"session"_s,
        u"style"_s, u"stylesheet"_s, u"qmljsdebugger"_s,
    };
    QStringList arguments;
    for (int i = 0; i < argc; i++) { arguments << QFile::decodeName(argv[i]); }
    QCommandLineParser parser;
    parser.setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);   // Qt's own options are single-dash words, e.g. `-style`.
    for (const QString &name : QT_OPTIONS_WITH_VALUE) { parser.addOption(QCommandLineOption(name, QString(), u"value"_s)); }
    addOptionsToCommandLineParser(parser);
    parser.parse(arguments);   // Unknown options (e.g. Qt's `-reverse`) only make `parse()` return false.
    Options options;
    options.denyNetwork = parser.isSet(u"deny-network"_s);
    options.enableFilesystemSandbox = parser.isSet(u"enable-filesystem-sandbox"_s);
    options.readOnlyPaths = parser.values(u"allow-path-ro"_s);
    options.readWritePaths = parser.values(u"allow-path-rw"_s);
    options.file = parser.positionalArguments().value(0);
    options.rawArguments = arguments;
    return options;
}

MainAppSandbox::Result MainAppSandbox::apply(const Options &options)
{
    Result result;
    result.seccomp = applySeccomp(options.denyNetwork);
    if (options.enableFilesystemSandbox) { result.landlock = applyLandlock(options); }
    return result;
}

void MainAppSandbox::addOptionsToCommandLineParser(QCommandLineParser &parser)
{
    parser.addOption(QCommandLineOption(u"deny-network"_s, tr("Add further constraints to the original seccomp restrictions on the main application (QKiSS) to block IPv4 / IPv6 sockets, so that the main application cannot access network. X11 over TCP (e.g. ssh -X) stops working too. \n\n"
                                                              "Note 1: This seccomp filter adopts a blacklist-based approach, allowing all system calls except for explicitly prohibited ones.\n\n"
                                                              "Note 2: The seccomp filter for LZH extractor is always enabled and more strict than the main application itself."
                                                              )));
    parser.addOption(QCommandLineOption(u"enable-filesystem-sandbox"_s, tr("Enable Landlock to limit the main application itself (QKiSS) can only access the path of --allow-path-ro and --allow-path-rw.\n\n"
                                                                           "Note 1: Landlock adopts a whitelist-based approach, so that only the explicitly allowed paths are accessible. (The file or folder to open, and the necessary files which the main application itself needs are always automatically added to whitelist.)\n\n"
                                                                           "Note 2: By default, Landlock is not enabled on the main application.\n\n"
                                                                           "Note 3: Landlock is always enabled on LZH extractors, and has more strict rules than the main application itself.\n\n"
                                                                           )));
    parser.addOption(QCommandLineOption(u"allow-path-ro"_s, tr("A file or folder (with its subfolders) that this program may read, under --enable-filesystem-sandbox. Can be given more than once."), u"path"_s));
    parser.addOption(QCommandLineOption(u"allow-path-rw"_s, tr("A file or folder (with its subfolders) that this program may read and write, under --enable-filesystem-sandbox. Can be given more than once."), u"path"_s));
}

bool MainAppSandbox::validateParsedOptionsWithCommandLineParser(const Options &options, const QCommandLineParser &parser)
{
    QString text;
    if ((parser.isSet(u"allow-path-ro"_s) || parser.isSet(u"allow-path-rw"_s)) && !parser.isSet(u"enable-filesystem-sandbox"_s)) {
        text = tr("--allow-path-ro and --allow-path-rw work only with --enable-filesystem-sandbox, so this program will now quit.");
    } else if (options.denyNetwork != parser.isSet(u"deny-network"_s)
               || options.enableFilesystemSandbox != parser.isSet(u"enable-filesystem-sandbox"_s)
               || options.readOnlyPaths != parser.values(u"allow-path-ro"_s)
               || options.readWritePaths != parser.values(u"allow-path-rw"_s)
               || options.file != parser.positionalArguments().value(0)) {
        text = tr("The sandbox options of the command line could not be read reliably, so this program will now quit. This is a bug, which means QKiSS needs to update its CLI parser to fit this Qt version (%1). Please copy this log and contact the author of QKiSS.\n\nCommand line: %2")
                   .arg(QLatin1StringView(qVersion()), u'"' + options.rawArguments.join("\" \""_L1) + u'"');
    }
    if (text.isEmpty()) { return true; }
    qkCritical.noquote() << text;
    QMessageBox box(QMessageBox::Critical, tr("Wrong Command Line"), text, QMessageBox::Ok);
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);   // So the user can copy the command line, whatever the style.
    box.exec();
    return false;
}

bool MainAppSandbox::showErrorIfFailed(const Result &result)
{
    QString text;
    switch (result.landlock.status) {
    case LandlockStatus::NotRequested:
    case LandlockStatus::Applied:
        return true;
    case LandlockStatus::Unavailable:
        text = tr("The filesystem sandbox needs Landlock, but this system does not support it (not built into this kernel, or disabled at boot), so this program will now quit.");
        break;
    case LandlockStatus::Failed: {
        QStringList reason { result.landlock.failedStep };
        if (!result.landlock.path.isEmpty()) { reason << result.landlock.path; }
        if (result.landlock.error != 0) { reason << QString::fromLocal8Bit(strerror(result.landlock.error)); }
        text = tr("The filesystem sandbox could not be turned on (%1), so this program will now quit.")
                   .arg(reason.join(": "_L1));
        break;
    }
    }
    QMessageBox::critical(nullptr, tr("No Filesystem Sandbox"), text);
    return false;
}

void MainAppSandbox::showWarnings(const Result &result, QWidget *parent)
{
    QString title = tr("No Sandbox");
    QString text;
    QString reason = QString::fromLatin1(result.seccomp.failedStep);
    if (result.seccomp.error != 0) {
        reason += ": "_L1 + QString::fromLocal8Bit(strerror(result.seccomp.error));
    }
    switch (result.seccomp.status) {
    case SeccompStatus::Applied:
    case SeccompStatus::SkippedForSanitizer:
        break;
    case SeccompStatus::UnsupportedArchitecture:
        text = tr("The seccomp sandbox is not available on this CPU architecture (%1), so this program runs without it.").arg(QSysInfo::buildCpuArchitecture());
        break;
    case SeccompStatus::Failed:
        text = tr("The seccomp sandbox could not be turned on (%1), so this program runs without it.").arg(reason);
        break;
    case SeccompStatus::DenyNetworkFailed:
        title = tr("Network Not Blocked");
        text = tr("The seccomp sandbox is on, but --deny-network could not successfully block IPv4 / IPv6 sockets (%1), so this program can still use the network.").arg(reason);
        break;
    }
    if (!text.isEmpty()) { QMessageBox::warning(parent, title, text); }

    // Warn only for Landlock ABI < 3, which cannot block `truncate()` (emptying a file by its path).
    // - ABI < 5 cannot restrict `ioctl()` on devices either, but that matters less:
    //   only /dev/null, the random devices and the GPU can be opened anyway.
    if (result.landlock.status != LandlockStatus::Applied || result.landlock.abiVersion >= 3) { return; }
    QMessageBox::warning(parent, tr("Filesystem Sandbox Incomplete"),
                         tr("The filesystem sandbox is on, but the Landlock of this kernel (ABI %1) cannot stop this program from emptying files outside the allowed paths. Linux 6.2 (ABI 3) or later can.")
                             .arg(result.landlock.abiVersion));
}
#endif // Q_OS_LINUX
