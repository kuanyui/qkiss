/**************************************************************************
* QKiSS - A modern implementation of KiSS (Kisekae) viewer in Qt 6.
*
* Copyright (C) 2024 - 2026 ono ono (kuanyui) <azazabc123@gmail.com>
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

#include "mainwindow.h"
#include "aboutdialog.h"

#include <QApplication>
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QLocale>
#include <QTranslator>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include "extractorsandbox.h"
#include "mainappsandbox.h"
#include "zproxystyle.h"
#include "translationmanager.h"
#include "ztranslator.h"
#include "zdesktopservices.h"
#include "logging.h"
#include "version.h"

QtMessageHandler originalMessageHandler = nullptr;
MainWindow *mainWindow = nullptr;

void customizedMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (mainWindow != nullptr && type != QtMsgType::QtDebugMsg) {
        if (!cstrStartsWith(context.category, "qkiss")) { goto end; }   /// @see `logging.h`
        mainWindow->receiveMsgFromCustomQtDebugMessageHandler(type, context, msg);
    }
    end:
    if (originalMessageHandler) {
        // QString fmttedMsg = qFormatLogMessage(type, context, msg);
        (*originalMessageHandler)(type, context, msg);
        // (*originalMessageHandler)(type, context, QString::fromUtf8(context.file) + QString::number(context.line) + msg);
    }
}

bool applyTranslatorsFromConfig()
{
    /// QTranslate
    static QTranslator *currQTranslator = nullptr;
    /// ZTranslator as fallback
    static ZTranslator *currZTranslator = nullptr;

    if (currQTranslator) {
        qApp->removeTranslator(currQTranslator);
        delete currQTranslator;
        currQTranslator = nullptr;
    }
    if (currZTranslator) {
        qApp->removeTranslator(currZTranslator);
        delete currZTranslator;
        currZTranslator = nullptr;
    }

    currQTranslator = new QTranslator{};
    currZTranslator = new ZTranslator{};
    QString langId = ConfigFile::instance().effectedUiLanguage();
    if (currQTranslator->load(":/i18n/qkiss_" + langId + ".qm")) {
        currZTranslator->setLang(langId);
        // NOTE: installed translator is applied in reversed order.
        qApp->installTranslator(currZTranslator);   // 1. fallback
        qApp->installTranslator(currQTranslator);   // 0. primary
        qkDebug << "[DEBUG] ::applyTranslatorsFromConfig() SUCCESS" << langId;
        return true;
    } else {
        qkDebug << "[DEBUG] ::applyTranslatorsFromConfig() FAILED" << langId;
        delete currQTranslator;
        currQTranslator = nullptr;
        delete currZTranslator;
        currZTranslator = nullptr;
        return false;
    }
}


int main(int argc, char *argv[])
{
    // qSetMessagePattern("[%{type}][%{file}:%{line}] %{message}");
    // Or envvar
    // export QT_MESSAGE_PATTERN="[%{type}][%{file}:%{line}] %{message}"
    originalMessageHandler = qInstallMessageHandler(customizedMessageHandler);
    /*
     * Qt doc: "This property holds the **Internet domain** of the organization that wrote this application".
     * For macOS only.
     * - If set to `qkiss.app`, macOS converts it to `app.qkiss.<APP>.plist`
     */
    QCoreApplication::setOrganizationDomain("qkiss.app");
    /*
     * For new project, lowercase is safer.
     * - Windows:
     *    - HKEY_CURRENT_USER\Software\<ORG>\<APP>
     *    - C:\Users\<user>\AppData\{Roaming,Local}\<ORG>\<APP>.ini
     * - macOS:
     *    - (If domain is set) ~/Library/Preferences/<reversed(DOMAIN)>.<APP>.plist
     *    - (If no domain set) ~/Library/Preferences/<ORG>.<APP>.plist
     * - Linux:
     *    - ~/.config/<ORG>/<APP>.conf
     */
    QCoreApplication::setOrganizationName("qkiss");
    QCoreApplication::setApplicationName("qkiss");
    QCoreApplication::setApplicationVersion(PROJECT_VERSION);   // For `--version`.

    // avoid wrong icon bouncing when startup in KDE
    QGuiApplication::setDesktopFileName("qkiss");

#ifdef Q_OS_WIN
    /// - Windows style + color is too ugly on Windows... So use `Fusion` on Windows.
    /// - Nevertheless, I tend to allow user to override via envvar `QT_STYLE_OVERRIDE` or `-style` option.
    /// - Qt has no API that tells whether the option `-style` was given.
    /// - `QApplication` reads envvar `QT_STYLE_OVERRIDE`, while `-style` still wins over it.
    if (qEnvironmentVariableIsEmpty("QT_STYLE_OVERRIDE")) { qputenv("QT_STYLE_OVERRIDE", "Fusion"); }
#endif
    /// - `app.setStyleSheet()` marks every widget as styled. But by default, Qt then doesn't pass palette & font of a widget to its children. (only on top-level)
    /// - If without this attribute, half of widgets will keep the old colors when system switches between light / dark theme.
    QCoreApplication::setAttribute(Qt::AA_UseStyleSheetPropagationInWidgetStyles);
#ifdef Q_OS_LINUX
    // Before the `QApplication`, i.e. before any other thread: every thread and child process inherits it (see `mainappsandbox.h`).
    const MainAppSandbox::Options sandboxOptions = MainAppSandbox::parseOptionsFromArgv(argc, argv);
    const MainAppSandbox::Result sandboxResult = MainAppSandbox::apply(sandboxOptions);
#endif
    QApplication app(argc, argv);
    ZDesktopServices::install(app);
#ifdef Q_OS_MACOS
    /// - An app opened from Finder gets only `/usr/bin:/bin:/usr/sbin:/sbin` as PATH. Then `QProcess` cannot find `lha` or `unar`.
    /// - So put `qkiss.app/Contents/Helpers/` first in PATH. It has the `lha` and `unar` that come with the app.
    /// - And put the folders of Homebrew (Apple silicon, Intel) and MacPorts last, where the user may have installed `unar`.
    /// - `applicationDirPath()` needs the `QApplication` object, so this is after it.
    QStringList pathDirs = qEnvironmentVariable("PATH").split(u':', Qt::SkipEmptyParts);
    pathDirs.prepend(QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../Helpers"));
    const QStringList packageManagerDirs = {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin"};
    for (const QString &dir : packageManagerDirs) {
        if (!pathDirs.contains(dir)) { pathDirs.append(dir); }
    }
    qputenv("PATH", QFile::encodeName(pathDirs.join(u':')));
#endif
#ifdef Q_OS_LINUX
    /// Use the `lha` and `unar` of the AppImage (see `ExtractorSandbox::appImageHelpersDirPath()`) before the ones of the system, as on macOS.
    const QString helpersDir = ExtractorSandbox::appImageHelpersDirPath();
    if (QFileInfo(helpersDir).isDir()) {
        QStringList pathDirs = {helpersDir + "/lha", helpersDir + "/unar/bin"};
        const QString path = qEnvironmentVariable("PATH");
        if (!path.isEmpty()) { pathDirs.append(path); }
        qputenv("PATH", QFile::encodeName(pathDirs.join(u':')));
    }
#endif
    // Our-defined `ZProxyStyle`. Without a base style, it uses the style of `QT_STYLE_OVERRIDE` or `-style`, else the style of the system.
    app.setStyle(new ZProxyStyle{});
    QFile qssFile(":/styles/main.qss");
    [[maybe_unused]] bool success = qssFile.open(QFile::ReadOnly);
    QString qssContent = QLatin1String(qssFile.readAll());
    app.setStyleSheet(qssContent);
    qApp->installEventFilter(&TranslationManager::instance());
    applyTranslatorsFromConfig();

    // Parse ARGV after TranslationManager is loaded, to translate the text of `--help`.
    QCommandLineParser cliParser;
    cliParser.setApplicationDescription(AboutDialog::summary());
    cliParser.addHelpOption();
    cliParser.addVersionOption();
#ifdef Q_OS_LINUX
    MainAppSandbox::addOptionsToCommandLineParser(cliParser);
#endif
    cliParser.addPositionalArgument(QStringLiteral("file"), QCoreApplication::translate("main", "The file or folder to open. Should be a KiSS file (*.LZH), or a folder containing LZH files."), QStringLiteral("[file]"));
    cliParser.process(app);
#ifdef Q_OS_LINUX
    // The user asked for these sandboxes: quit rather than run without them.
    if (!MainAppSandbox::validateParsedOptionsWithCommandLineParser(sandboxOptions, cliParser) || !MainAppSandbox::showErrorIfFailed(sandboxResult)) {
        return 1;
    }
#endif

    //
    mainWindow = new MainWindow();
    QObject::connect(&ConfigFile::instance(), &ConfigFile::uiLanguageChanged, []() {
        applyTranslatorsFromConfig();
        mainWindow->retranslate();
    });
    mainWindow->show();
#ifdef Q_OS_LINUX
    MainAppSandbox::showWarnings(sandboxResult, mainWindow);
#endif
    if (!cliParser.positionalArguments().isEmpty()) {
        mainWindow->openDirOrFile(cliParser.positionalArguments().first());
    }
#ifdef Q_OS_LINUX
    // Landlock: the file browser cannot list `$HOME`, so show the first allowed folder instead.
    if (cliParser.positionalArguments().isEmpty() && sandboxResult.landlock.status == MainAppSandbox::LandlockStatus::Applied) {
        for (const QString &path : sandboxOptions.readOnlyPaths + sandboxOptions.readWritePaths) {
            if (QFileInfo(path).isDir()) {
                mainWindow->openDirOrFile(path);
                break;
            }
        }
    }
#endif
    // qInstallMessageHandler(originalMessageHandler);
    return app.exec();
}
