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
#include "landlockhelpers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QLoggingCategory>
#include <QStandardPaths>

#include <cerrno>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <elf.h>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>


using namespace Qt::StringLiterals;
using namespace LandlockHelpers;

namespace {

Q_LOGGING_CATEGORY(qlcMainAppSandbox, "mainappsandbox.landlock")

constexpr __u64 LL_RO = AGG_LANDLOCK_ACCESS_FS_READ;
constexpr __u64 LL_RW = AGG_LANDLOCK_ACCESS_FS_READ | AGG_LANDLOCK_ACCESS_FS_WRITE;
constexpr __u64 LL_RX = AGG_LANDLOCK_ACCESS_FS_READ | AGG_LANDLOCK_ACCESS_FS_EXECUTE;
/// The device files of the GPU: read, write, and `ioctl()`.
constexpr __u64 LL_DEVICE = AGG_LANDLOCK_ACCESS_FS_READ | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_IOCTL_DEV;

/// Read-only system paths.
/// - No execute right: only the LZH extractors can be executed (see below).
const char *const PATHS_SYSTEM_RO[] = {
    "/usr",
    "/bin",
    "/sbin",
    "/lib",
    "/lib32",
    "/lib64",
    "/opt",
    "/etc",
    "/var/cache/fontconfig",
    "/var/lib/dbus/machine-id",
    // GPU, CPU, for libdrm, Mesa, and glibc.
    "/sys/devices",
    "/sys/dev",
    "/sys/class",
    "/sys/bus",
    "/run/udev/data",   // The properties of the devices, for libudev.
    "/dev/zero",
    "/dev/random",
    "/dev/urandom",
};

/// The read-only files & directories in `$XDG_CONFIG_HOME` (default: `~/.config`).
const char *const ENTRIES_IN_XDG_CONFIG_HOME[] = {
    "fontconfig",
    "gtk-3.0",
    "gtk-4.0",
    "dconf",
    "kdeglobals",
    "kdedefaults",
    "kcminputrc",
    "breezerc",
    "qt6ct",
    "Kvantum",
    "ibus",
    "pulse",
    "pipewire",
};

/// The read-only folders in`$XDG_DATA_HOME` (default: `~/.local/share`).
const char *const ENTRIES_IN_XDG_DATA_HOME[] = {
    "fonts",
    "icons",
    "themes",
    "mime",
    "color-schemes",
};

/// The older places of the same in `$HOME`.
const char *const ENTRIES_IN_HOME[] = {
    ".fonts",
    ".icons",
    ".themes",
};

struct PathRule {
    QString path;
    __u64 access;
};

/**
 * @brief Logs why the Landlock layer cannot be enabled, and returns a `Failed` result.
 * @param failedStep What failed, e.g. "settings folder" or "--allow-path-ro". The error dialog shows it to the user.
 * @param path The path of that step, or an empty string.
 * @param error `errno` of that step, or 0 when it has none (e.g. `QDir::mkpath()` gives no `errno`).
 * @return The result that `applyLandlock()` returns.
 */
MainAppSandbox::LandlockResult failLandlock(const QString &failedStep, const QString &path, int error)
{
    qCWarning(qlcMainAppSandbox).noquote() << "Cannot turn on the filesystem sandbox:" << failedStep << path << (error != 0 ? strerror(error) : "");
    return {.status = MainAppSandbox::LandlockStatus::Failed, .failedStep = failedStep, .path = path, .error = error};
}

/// The environment variable `envVarPath`, or `fallback` if it is unset or empty.
QString getPathFromEnv(const char *envVarPath, const QString &fallback)
{
    const QString value = qEnvironmentVariable(envVarPath);
    return value.isEmpty() ? fallback : QDir::cleanPath(value);
}

/// The environment variable `envVarPath` if it is an absolute path, else `fallback`.
/// - Same as Qt: the XDG Base Directory Specification says to ignore relative paths.
QString getAbsPathFromEnv(const char *envVarPath, const QString &fallback)
{
    const QString value = qEnvironmentVariable(envVarPath);
    return QDir::isAbsolutePath(value) ? QDir::cleanPath(value) : fallback;
}

/// True for `/`, `$HOME`, and the parent folders of `$HOME` (e.g. `/home`).
/// - Such a folder from an environment variable (e.g. `XDG_DATA_DIRS`) must not be allowed as a whole.
/// - The `/` on both sides compares whole folder names: `/home/on` is not a parent of `/home/ono`.
bool isRootOrContainsHome(const QString &canonicalDir, const QString &home)
{
    return canonicalDir == "/"_L1 || (home + u'/').startsWith(canonicalDir + u'/');
}

/*
/// True if `path` is a private folder of $USER:
/// - A real folder, not a symlink.
/// - Owned by this user, with no permission for group & others.
bool isPrivateDir(const QString &path)
{
    struct stat pathStat;
    return lstat(QFile::encodeName(path).constData(), &pathStat) == 0 &&
            S_ISDIR(pathStat.st_mode) && pathStat.st_uid == geteuid() &&
            (pathStat.st_mode & 0077) == 0;  // means 0o077
}
*/

/// Creates the folder `path` if needed, and makes the folder private (see `isPrivateDir()`).
/// - Checks and `fchmod()` via one fd, so the folder cannot be swapped for a symlink in between.
bool preparePrivateDir(const QString &path)
{
    if (mkdir(QFile::encodeName(path).constData(), 0700) != 0 && errno != EEXIST) { return false; }
    const int fd = open(QFile::encodeName(path).constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) { return false; }
    struct stat status;
    bool ok = fstat(fd, &status) == 0;
    if (ok && status.st_uid != geteuid()) {
        errno = EPERM;
        ok = false;
    }
    ok = ok && fchmod(fd, 0700) == 0;
    const int error = errno;
    close(fd);
    errno = error;
    return ok;
}

/// The ELF interpreter (dynamic loader) of `program`, e.g. `/lib64/ld-linux-x86-64.so.2`, or an empty string.
/// - `execve()` needs the execute right on the interpreter too.
/// - Only 64-bit little-endian ELF (same as the CPU architectures of the seccomp filters).
QString getInterpreterOf(const QString &program)
{
    QFile file(program);
    if (!file.open(QIODevice::ReadOnly)) { return QString(); }
    Elf64_Ehdr header;
    if (file.read(reinterpret_cast<char *>(&header), sizeof(header)) != sizeof(header)
        || memcmp(header.e_ident, ELFMAG, SELFMAG) != 0
        || header.e_ident[EI_CLASS] != ELFCLASS64
        || header.e_ident[EI_DATA] != ELFDATA2LSB
        || header.e_phentsize != sizeof(Elf64_Phdr)) {
        return QString();
    }
    for (int i = 0; i < header.e_phnum; i++) {
        Elf64_Phdr programHeader;
        if (!file.seek(header.e_phoff + i * sizeof(Elf64_Phdr))
            || file.read(reinterpret_cast<char *>(&programHeader), sizeof(programHeader)) != sizeof(programHeader)) {
            return QString();
        }
        if (programHeader.p_type != PT_INTERP) { continue; }
        if (programHeader.p_filesz < 2 || programHeader.p_filesz > PATH_MAX || !file.seek(programHeader.p_offset)) { return QString(); }
        const QByteArray path = file.read(programHeader.p_filesz);
        if (path.size() != qsizetype(programHeader.p_filesz) || !path.endsWith('\0')) { return QString(); }
        return QFile::decodeName(path.constData());
    }
    return QString();
}

/// Landlock restricts only the calling thread. (Other threads would stay unrestricted.)
bool isSingleThreaded()
{
    DIR *dir = opendir("/proc/self/task");
    if (dir == nullptr) { return false; }
    int count = 0;
    while (const dirent *entry = readdir(dir)) {
        if (entry->d_name[0] != '.') { count++; }
    }
    closedir(dir);
    return count == 1;
}

} // namespace


MainAppSandbox::LandlockResult MainAppSandbox::applyLandlock(const Options &options)
{
    const int abiVersion = syscallLandlockGetAbiVersion();
    if (abiVersion < 0) {
        if (errno == ENOSYS || errno == EOPNOTSUPP) { return {.status = LandlockStatus::Unavailable}; }
        return failLandlock(u"Landlock"_s, QString(), errno);
    }
    if (!isSingleThreaded()) { return failLandlock(u"another thread already exists (e.g. from LD_PRELOAD)"_s, QString(), 0); }

    QList<PathRule> rules;
    for (const char *path : PATHS_SYSTEM_RO) { rules.append({QString::fromLatin1(path), LL_RO}); }
    rules.append({u"/proc/self"_s, LL_RO});
    rules.append({u"/proc/sys/kernel/random/boot_id"_s, LL_RO});   // For `QLockFile` (the lock file of `QSettings`).
    rules.append({u"/dev/null"_s, LL_RW});
    rules.append({u"/dev/dri"_s, LL_DEVICE});
    if (DIR *dev = opendir("/dev")) {   // NVIDIA: /dev/nvidiactl, /dev/nvidia0, /dev/nvidia-modeset...
        while (const dirent *entry = readdir(dev)) {
            if (strncmp(entry->d_name, "nvidia", 6) == 0) { rules.append({u"/dev/"_s + QFile::decodeName(entry->d_name), LL_DEVICE}); }
        }
        closedir(dev);
    }

    const QString home = QFileInfo(QDir::homePath()).canonicalFilePath();   // Empty if it does not exist.
    const QString configRootDir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    const QString dataRootDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString cacheRootDir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    for (const char *entry : ENTRIES_IN_XDG_CONFIG_HOME) { rules.append({configRootDir + u'/' + QLatin1StringView(entry), LL_RO}); }
    const QString settingsDir = configRootDir + "/qkiss"_L1;   // `QSettings` of the organization and application "qkiss".
    if (!QDir().mkpath(settingsDir)) { return failLandlock(u"settings folder"_s, settingsDir, 0); }
    rules.append({settingsDir, LL_RW});
    for (const char *entry : ENTRIES_IN_XDG_DATA_HOME) { rules.append({dataRootDir + u'/' + QLatin1StringView(entry), LL_RO}); }
    rules.append({dataRootDir + "/user-places.xbel"_L1, LL_RO});   // The places (bookmarks) of the KDE file dialog.
    if (!home.isEmpty()) {
        for (const char *entry : ENTRIES_IN_HOME) { rules.append({home + u'/' + QLatin1StringView(entry), LL_RO}); }
    }
    rules.append({getPathFromEnv("XAUTHORITY", QDir::homePath() + "/.Xauthority"_L1), LL_RO});
    // Other folders of fonts, icons & settings, given by the desktop (e.g. by Flatpak).
    for (const char *name : {"XDG_DATA_DIRS", "XDG_CONFIG_DIRS"}) {
        for (const QString &dir : qEnvironmentVariable(name).split(u':', Qt::SkipEmptyParts)) {
            const QString canonicalDir = QFileInfo(dir).canonicalFilePath();
            if (QDir::isAbsolutePath(dir) && !canonicalDir.isEmpty() && !isRootOrContainsHome(canonicalDir, home)) { rules.append({canonicalDir, LL_RO}); }
        }
    }

    // Private temp & cache folders, instead of the whole /tmp and ~/.cache (which has the caches of browsers).
    // - Qt (`QDir::tempPath()`), fontconfig, Mesa and the LZH extractors find these folders via `TMPDIR` and `XDG_CACHE_HOME`.
    const QString tempDir = u"/tmp/qkiss-%1"_s.arg(geteuid());
    if (!preparePrivateDir(tempDir)) { return failLandlock(u"temporary folder"_s, tempDir, errno); }
    const QString cacheDir = cacheRootDir + "/qkiss-sandbox"_L1;
    if (!QDir().mkpath(QFileInfo(cacheDir).path())) { return failLandlock(u"cache folder"_s, cacheDir, 0); }
    if (!preparePrivateDir(cacheDir)) { return failLandlock(u"cache folder"_s, cacheDir, errno); }
    qputenv("TMPDIR", QFile::encodeName(tempDir));
    qputenv("XDG_CACHE_HOME", QFile::encodeName(cacheDir));
    rules.append({tempDir, LL_RW});
    rules.append({cacheDir, LL_RW});
    const QString runtimeDir = getAbsPathFromEnv("XDG_RUNTIME_DIR", QString());   // `/run/user/1000`
    if (!runtimeDir.isEmpty()) { rules.append({runtimeDir + "/dconf"_L1, LL_RW}); }   // dconf (GTK settings) saves its changes here.

    // AppImage: the mounted folder has the libraries, the Qt plugins and the LZH extractors.
    const QString executable = QFileInfo(u"/proc/self/exe"_s).canonicalFilePath();
    const QString appDir = QFileInfo(getPathFromEnv("APPDIR", QString())).canonicalFilePath();
    if (!appDir.isEmpty() && !isRootOrContainsHome(appDir, home) && executable.startsWith(appDir + u'/')) { rules.append({appDir, LL_RO}); }
    // Only the LZH extractors (and their interpreters) can be executed.
    // - Same search order as `main.cpp`: the helpers folder of the AppImage first, then PATH.
    // - `ExtractorSandbox::appImageHelpersDirPath()` needs `QApplication`, so build the same path here.
    const QString helpersDir = QDir::cleanPath(QFileInfo(executable).path() + "/../lib/qkiss/helpers"_L1);
    const QStringList bundledHelperDirs = { helpersDir + "/lha"_L1, helpersDir + "/unar/bin"_L1 };
    for (const char *helper : {"lha", "unar"}) {
        QString program = QStandardPaths::findExecutable(QLatin1StringView(helper), bundledHelperDirs);
        if (program.isEmpty()) { program = QStandardPaths::findExecutable(QLatin1StringView(helper)); }
        program = QFileInfo(program).canonicalFilePath();
        if (program.isEmpty()) { continue; }
        rules.append({program, LL_RX});
        const QString interpreter = QFileInfo(getInterpreterOf(program)).canonicalFilePath();
        if (!interpreter.isEmpty()) { rules.append({interpreter, LL_RX}); }
    }

    // `--allow-path-ro` / `--allow-path-rw`.
    // - Must exist: a Landlock rule is bound to an inode.
    for (const QString &path : options.readOnlyPaths) {
        if (!QFileInfo::exists(path)) { return failLandlock(u"--allow-path-ro"_s, path, ENOENT); }
        rules.append({QFileInfo(path).canonicalFilePath(), LL_RO});
    }
    for (const QString &path : options.readWritePaths) {
        if (!QFileInfo::exists(path)) { return failLandlock(u"--allow-path-rw"_s, path, ENOENT); }
        rules.append({QFileInfo(path).canonicalFilePath(), LL_RW});
    }
    if (!options.file.isEmpty()) {
        const QFileInfo info(options.file);
        if (info.isDir()) {
            rules.append({info.canonicalFilePath(), LL_RO});
        } else if (info.exists()) {
            // Allow the whole folder: the file browser shows the folder, and a CNF needs the CEL / KCF files beside it.
            rules.append({QFileInfo(info.absolutePath()).canonicalFilePath(), LL_RO});
            rules.append({info.canonicalPath(), LL_RO});   // The folder of the real file, if `file` is a symbolic link.
        }
    }

    landlock_ruleset_attr attributes = {};
    attributes.handled_access_fs = getDefaultBlockedLandlockAccesFs(abiVersion);
    const int rulesetFd = syscallLandlockCreateRuleset(&attributes, sizeof(attributes), 0);
    if (rulesetFd < 0) { return failLandlock(u"Landlock ruleset"_s, QString(), errno); }
    for (const PathRule &rule : rules) {
        if (rule.path.isEmpty()) { continue; }
        if (!allowPath(rulesetFd, QFile::encodeName(rule.path).constData(), rule.access & attributes.handled_access_fs)) {
            const int error = errno;
            close(rulesetFd);
            return failLandlock(u"Landlock rule"_s, rule.path, error);
        }
        qCDebug(qlcMainAppSandbox).noquote() << (QFileInfo::exists(rule.path) ? "Allowed" : "Not found:") << Qt::hex << (rule.access & attributes.handled_access_fs) << rule.path;
        // Keep the /proc rules valid: open the path, and never close the fd.
        // - A Landlock rule is bound to an inode.
        // - But a procfs entry (e.g. /proc/<pid>) gets a new inode after its dentry is reclaimed.
        // - (A child process has its own /proc/self, which this rule doesn't allow anyway.)
        if (rule.path.startsWith("/proc/"_L1)) { open(QFile::encodeName(rule.path).constData(), O_PATH | O_CLOEXEC); }
    }
    // Required by Landlock without root.
    // - `applySeccomp()` has set it already, unless seccomp was skipped.
    if (prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) != 0 || syscallLandlockRestrictSelf(rulesetFd) != 0) {
        const int error = errno;
        close(rulesetFd);
        return failLandlock(u"Landlock restriction"_s, QString(), error);
    }
    close(rulesetFd);
    qCInfo(qlcMainAppSandbox) << "The filesystem sandbox is on. Landlock ABI:" << abiVersion;
    return {.status = LandlockStatus::Applied, .abiVersion = abiVersion};
}
#endif // Q_OS_LINUX
