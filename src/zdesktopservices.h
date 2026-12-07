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

#ifndef ZDESKTOPSERVICES_H
#define ZDESKTOPSERVICES_H

#include <QHash>
#include <QObject>
#include <QUrl>

class QApplication;
class QDBusMessage;

/**
 * - Mainly for Linux. Do nothing on other platform.
 * - For the GUI thread only.
 * - This class is NOT a derived class of `QDesktopServices`. Instead, this class should be used via static method `ZDesktopService::install(QApplication &app)`.
 *
 * ## On Linux
 * - Try to make `QDesktopServices::openUrl()` workable even if `seccomp`, `Landlock`, `AppArmor` is applied on Linux,
 * - When `seccomp` / `Landlock` / `AppArmor` is applied    (detecting via `no_new_priv` and `/proc/self`):
 *     - `openUrl()` only tries to use XDG Portal (DBus) to open the URI. (instead of `xdg-open`)
 *     - If `openUrl()` failed, show error message in dialog.
 * - When `seccomp` / `Landlock` / `AppArmor` is NOT applied:
 *     - Directly use Qt built-in `QDesktopServices::openUrl()`.
 *
 */
class ZDesktopServices : public QObject
{
    Q_OBJECT
public:
    /**
     * - Makes `QDesktopServices::openUrl()` call `ZDesktopServices::openUrl()` when protocol scheme is `file` / `http` / `https`,
     * - A URL of another scheme still goes the way of `QDesktopServices::openUrl()`: add its scheme to `HANDLED_SCHEMES`.
     * - Please call this once, after creating `QApplication`.
     */
    static void install(QApplication &app);
    /**
     * @returns false when failed immediately.
     *          If XDG Portal encounters any asynchronous error later, the error will be shown in a popped `QMessageBox`.
     */
    static bool openUrl(const QUrl &url);

private:
    explicit ZDesktopServices(QObject *parent);
    ~ZDesktopServices() override;
#ifdef Q_OS_LINUX
    bool openUrlViaXdgPortal(const QUrl &url);
    void listenToXdgPortalResponse(const QString &requestPath, const QUrl &url);
    void stopListeningToXdgPortalResponse(const QString &requestPath);

    /// The URL of each portal request that has not answered yet, by the object path of the request.
    QHash<QString, QUrl> m_urlsOfPendingRequests;
    /// For the `handle_token` of the requests, which makes each request path unique.
    quint64 m_lastRequestNumber = 0;
#endif   // Q_OS_LINUX

private slots:
    /// The URL handler slot registered via `QDesktopServices::setUrlHandler()`.
    void handleUrl(const QUrl &url);
    /// To handle the DBus signal `org.freedesktop.portal.Request::Response`
    void handleXdgPortalResponse(const QDBusMessage &message);
};

#endif // ZDESKTOPSERVICES_H
