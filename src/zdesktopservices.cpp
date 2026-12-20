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

#include "zdesktopservices.h"

#include <QDesktopServices>

// ==============================================================================
// Linux only (Anonymous namespace)
// ==============================================================================

#ifdef Q_OS_LINUX
#include <QApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QFile>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QThread>
#include <QWindow>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace {

Q_LOGGING_CATEGORY(qlcZDesktopServices, "zdesktopservices")

/// - The protocol schemes that `ZDesktopServices::install()` handles.
/// - Other schemes will be fallbacked to `QDesktopServices::openUrl()`, which may use `xdg-open`, as a child process (instead of via DBus).
constexpr const char *HANDLED_SCHEMES[] = { "file", "http", "https" };

constexpr QLatin1StringView XDG_PORTAL_SERVICE = "org.freedesktop.portal.Desktop"_L1;
constexpr QLatin1StringView XDG_PORTAL_OBJECT_PATH = "/org/freedesktop/portal/desktop"_L1;
constexpr QLatin1StringView XDG_OPEN_URI_INTERFACE = "org.freedesktop.portal.OpenURI"_L1;
constexpr QLatin1StringView XDG_REQUEST_INTERFACE = "org.freedesktop.portal.Request"_L1;

/// Created by `ZDesktopServices::install()`, as a child of the `QApplication`.
ZDesktopServices *zdesktopServicesInstance = nullptr;

/// - Whether this process has a restriction that its child processes would inherit (e.g. `seccomp`, `Landlock`, `AppArmor`).
/// - Check at each call of `openUrl()`, because a restriction can be added later (but would be never removed)
bool hasInheritableRestrictions()
{
    /// Check if the current process has `no_new_privs` -- `seccomp` and `Landlock` need it.
    if (prctl(PR_GET_NO_NEW_PRIVS, 0UL, 0UL, 0UL, 0UL) == 1) {    // `0UL` means "(unsigned long)0" instead of `(int)0`, which is required by `PR_GET_NO_NEW_PRIVS`.
        return true;
    }
    /// Possible values: `unconfined`, `myapp (enforce)`.
    QFile appArmorLabelFile {"/proc/self/attr/apparmor/current"};
    if (!appArmorLabelFile.open(QIODevice::ReadOnly)) {   // No AppArmor
        return false;
    }
    const QByteArray appArmorLabel = appArmorLabelFile.readAll().trimmed();
    return !appArmorLabel.isEmpty() && appArmorLabel != "unconfined";
}

/// e.g. "Open With":
///   - X11: `x11:<window ID in hexadecimal>`
///   - Wayland: not supported (it needs an exported xdg-foreign handle, but Qt doesn't provide public API.)
QString getXdgWindowIdentifierOfFocusedWindow()
{
    const QWindow *focusWindow = QGuiApplication::focusWindow();
    if (focusWindow == nullptr || QGuiApplication::platformName() != "xcb"_L1) {
        return QString();    // wayland
    }
    return "x11:"_L1 + QString::number(focusWindow->winId(), 16);
}

/// Example:
/// - file:///foo/bar       ->  /foo/bar
/// - https://www.foo.bar   ->  https://www.foo.bar
QString urlToHumanReadableText(const QUrl &url)
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

// `ZTranslator` translates these texts, so this class does not need the
// `*.ts` files of the app. Same as "&Copy" in `ZTreeWidget`: the texts are
// in variables, so `lupdate` does not add them to the `*.ts` files.
static const char *strCannotOpen { "Cannot Open" };
static const char *strCannotOpenWithReason { "Cannot open \"%1\": %2." };
static const char *strXdgPortalMissing { R"#(Cannot open "%1": this system has no XDG Desktop Portal that can open it.
Install `xdg-desktop-portal` and a backend that can choose apps,
such as `xdg-desktop-portal-gtk` or `xdg-desktop-portal-kde`.)#" };
static const char *strXdgPortalFailed { R"#(Cannot open "%1": the XDG Desktop Portal failed.)#" };

void showErrorInDialog(const QString &text, const QString &details)
{
    QMessageBox *messageBox = new QMessageBox(QMessageBox::Warning, ZDesktopServices::tr(strCannotOpen), text,
                                              QMessageBox::Ok, QApplication::activeWindow());
    messageBox->setTextFormat(Qt::PlainText);  // A file name such as "<b>.cel" shows as it is.
    messageBox->setTextInteractionFlags(Qt::TextSelectableByMouse);  // The user can copy the path or the URL, and open it by hand.
    if (!details.isEmpty()) {
        messageBox->setDetailedText(details);
    }
    messageBox->setAttribute(Qt::WA_DeleteOnClose);
    messageBox->open(); // Don't use `QMessageBox::exec()` here, which will create a nested event loop inside a D-Bus callback.
}

/// When a system either:
///
///   - has no `xdg-desktop-portal` installed,
///   - has no backend installed  (e.g. `xdg-desktop-portal-gtk`, `xdg-desktop-portal-kde`, `xdg-desktop-portal-gnome`),
///
/// then the XDG portal has no interface `org.freedesktop.portal.OpenURI`.
bool isDBusErrorMeansXdgPortalMissing(const QDBusError &error)
{
    switch (error.type()) {
    case QDBusError::ServiceUnknown:
    case QDBusError::UnknownObject:
    case QDBusError::UnknownInterface:
    case QDBusError::UnknownMethod:
        return true;
    default:
        return false;
    }
}

void showDBusErrorInDialog(const QUrl &url, const QDBusError &error)
{
    qCWarning(qlcZDesktopServices) << "The XDG Desktop Portal cannot open" << url << ":" << error.name() << error.message();
    const QString text = isDBusErrorMeansXdgPortalMissing(error)
            ? ZDesktopServices::tr(strXdgPortalMissing).arg(urlToHumanReadableText(url))
            : ZDesktopServices::tr(strXdgPortalFailed).arg(urlToHumanReadableText(url));
    showErrorInDialog(text, error.name() + ": "_L1 + error.message());
}

/// The object path of the request that the portal makes for `handleToken` (see `org.freedesktop.portal.Request`):
/// `/org/freedesktop/portal/desktop/request/SENDER/TOKEN`, where SENDER is our unique bus name, e.g. ":1.42" -> "1_42".
QString expectedRequestPath(const QDBusConnection &bus, const QString &handleToken)
{
    QString sender = bus.baseService().mid(1);
    sender.replace(u'.', u'_');
    return "/org/freedesktop/portal/desktop/request/"_L1 + sender + u'/' + handleToken;
}

} // namespace
#endif // Q_OS_LINUX

// ==================================================
// Main Class
// ==================================================

ZDesktopServices::ZDesktopServices(QObject *parent) :
    QObject(parent)
{
}

ZDesktopServices::~ZDesktopServices()
{
#ifdef Q_OS_LINUX
    // Qt: "You must call unsetUrlHandler() before destroying the handler object".
    for (const char *scheme : HANDLED_SCHEMES) {
        QDesktopServices::unsetUrlHandler(QString::fromLatin1(scheme));
    }
    zdesktopServicesInstance = nullptr;
#endif
}

void ZDesktopServices::install(QApplication &app)
{
#ifdef Q_OS_LINUX
    if (zdesktopServicesInstance != nullptr) {
        return;  // A second instance would remove the handlers of the first one when it is deleted.
    }
    zdesktopServicesInstance = new ZDesktopServices(&app);  // Deleted with the `QApplication`.
    for (const char *scheme : HANDLED_SCHEMES) {
        QDesktopServices::setUrlHandler(QString::fromLatin1(scheme), zdesktopServicesInstance, "handleUrl");
    }
#else
    Q_UNUSED(app);
#endif
}

bool ZDesktopServices::openUrl(const QUrl &url)
{
#ifdef Q_OS_LINUX
    Q_ASSERT(QThread::currentThread() == qApp->thread());
    if (hasInheritableRestrictions()) {
        Q_ASSERT_X(zdesktopServicesInstance != nullptr, "ZDesktopServices::openUrl()", "Please call `ZDesktopServices::install()` first.");
        return zdesktopServicesInstance->openUrlViaXdgPortal(url);
    }
#endif
    // Inside `handleUrl()`, `QDesktopServices::openUrl()` skips the handlers (it has a guard for that),
    // and does what it always does.
    return QDesktopServices::openUrl(url);
}

void ZDesktopServices::handleUrl(const QUrl &url)
{
    openUrl(url);
}

#ifdef Q_OS_LINUX
bool ZDesktopServices::openUrlViaXdgPortal(const QUrl &url)
{
    qCDebug(qlcZDesktopServices) << "Open via the XDG Desktop Portal:" << url;
    QDBusConnection sessionBus = QDBusConnection::sessionBus();
    const QString handleToken = "zdesktopservices"_L1 + QString::number(++m_lastRequestNumber);
    QVariantMap options = {{u"handle_token"_s, handleToken}};
    QDBusMessage message;
    if (url.isLocalFile()) {
        // `OpenURI` does not take `file://` URLs: `OpenFile` takes the file (or the folder) opened instead.
        // O_NONBLOCK and O_NOCTTY: opening a FIFO or a terminal must not wait, or make it our controlling terminal.
        const QString path = url.toLocalFile();
        const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
        if (fd < 0) {
            const QString reason = QString::fromLocal8Bit(strerror(errno));
            showErrorInDialog(tr(strCannotOpenWithReason).arg(path, reason), QString());
            return false;
        }
        // `writable`: an app with a sandbox of its own (e.g. a Flatpak editor) gets the file through the document portal,
        // read-only unless this is set. The portal accepts it with a read-only fd from an app that is not sandboxed by it.
        struct stat fileStatus;
        if (fstat(fd, &fileStatus) == 0 && S_ISREG(fileStatus.st_mode)) {
            options.insert(u"writable"_s, true);
        }
        QDBusUnixFileDescriptor fileDescriptor;
        fileDescriptor.giveFileDescriptor(fd);  // It closes `fd` when no copy of it is left.
        message = QDBusMessage::createMethodCall(XDG_PORTAL_SERVICE, XDG_PORTAL_OBJECT_PATH, XDG_OPEN_URI_INTERFACE, u"OpenFile"_s);
        message << getXdgWindowIdentifierOfFocusedWindow() << QVariant::fromValue(fileDescriptor) << options;
    } else {
        message = QDBusMessage::createMethodCall(XDG_PORTAL_SERVICE, XDG_PORTAL_OBJECT_PATH, XDG_OPEN_URI_INTERFACE, u"OpenURI"_s);
        message << getXdgWindowIdentifierOfFocusedWindow() << url.toString() << options;
    }
    // Listen before calling: the portal can answer before the reply of the call arrives.
    const QString requestPath = expectedRequestPath(sessionBus, handleToken);
    listenToXdgPortalResponse(requestPath, url);
    const auto handleReply = [this, url, requestPath](const QDBusPendingReply<QDBusObjectPath> &reply) {
        if (reply.isError()) {
            stopListeningToXdgPortalResponse(requestPath);
            showDBusErrorInDialog(url, reply.error());
            return;
        }
        // Portals older than 0.9 ignore `handle_token` and make another path: then listen to that one.
        const QString returnedRequestPath = reply.value().path();
        if (returnedRequestPath != requestPath && m_urlsOfPendingRequests.contains(requestPath)) {
            stopListeningToXdgPortalResponse(requestPath);
            listenToXdgPortalResponse(returnedRequestPath, url);
        }
        // Never call `QDesktopServices::openUrl()` here: its guard against the handlers ended when `handleUrl()` returned,
        // so it would come back to `handleUrl()`.
    };
    // Asynchronous: a portal that is starting or hanging must not freeze the window (a call waits up to 25 s).
    const QDBusPendingCall pendingCall = sessionBus.asyncCall(message);
    if (pendingCall.isFinished()) {
        handleReply(pendingCall);  // E.g. without a session bus. Then a watcher would never emit `finished()`.
    } else {
        QDBusPendingCallWatcher *watcher = new QDBusPendingCallWatcher(pendingCall, this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [handleReply](QDBusPendingCallWatcher *finishedWatcher) {
            finishedWatcher->deleteLater();
            handleReply(*finishedWatcher);
        });
    }
    return true;
}

void ZDesktopServices::listenToXdgPortalResponse(const QString &requestPath, const QUrl &url)
{
    m_urlsOfPendingRequests.insert(requestPath, url);
    QDBusConnection::sessionBus().connect(XDG_PORTAL_SERVICE, requestPath, XDG_REQUEST_INTERFACE, u"Response"_s,
                                          this, SLOT(handleXdgPortalResponse(QDBusMessage)));
}

void ZDesktopServices::stopListeningToXdgPortalResponse(const QString &requestPath)
{
    m_urlsOfPendingRequests.remove(requestPath);
    QDBusConnection::sessionBus().disconnect(XDG_PORTAL_SERVICE, requestPath, XDG_REQUEST_INTERFACE, u"Response"_s,
                                             this, SLOT(handleXdgPortalResponse(QDBusMessage)));
}
#endif // Q_OS_LINUX

void ZDesktopServices::handleXdgPortalResponse(const QDBusMessage &message)
{
#ifdef Q_OS_LINUX
    const QString requestPath = message.path();
    const QUrl url = m_urlsOfPendingRequests.value(requestPath);
    stopListeningToXdgPortalResponse(requestPath);
    // 0: done. 1: cancelled by the user (e.g. who closed "Open With"). 2: failed (e.g. no app for it).
    const uint response = message.arguments().value(0).toUInt();
    if (response == 2) {
        qCWarning(qlcZDesktopServices) << "The XDG Desktop Portal failed to open" << url;
        showErrorInDialog(tr(strXdgPortalFailed).arg(urlToHumanReadableText(url)), QString());
    }
#else   // !Q_OS_LINUX
    Q_UNUSED(message);
#endif   // Q_OS_LINUX
}
