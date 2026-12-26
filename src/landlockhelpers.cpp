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

#include "landlockhelpers.h"

#ifdef Q_OS_LINUX
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace LandlockHelpers {

int syscallLandlockCreateRuleset(const landlock_ruleset_attr *attributes, size_t size, __u32 flags)
{
    return static_cast<int>(syscall(__NR_landlock_create_ruleset, attributes, size, flags));
}

int syscallLandlockGetAbiVersion()
{
    return static_cast<int>(syscall(__NR_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION));
}

int syscallLandlockAddPathRule(int rulesetFd, const landlock_path_beneath_attr *rule)
{
    return static_cast<int>(syscall(__NR_landlock_add_rule, rulesetFd, LANDLOCK_RULE_PATH_BENEATH, rule, 0));
}

int syscallLandlockRestrictSelf(int rulesetFd)
{
    return static_cast<int>(syscall(__NR_landlock_restrict_self, rulesetFd, 0));
}

__u64 getDefaultBlockedLandlockAccesFs(int abiVersion)
{
    __u64 access =
            LANDLOCK_ACCESS_FS_EXECUTE |
            LANDLOCK_ACCESS_FS_WRITE_FILE |
            LANDLOCK_ACCESS_FS_READ_FILE |
            LANDLOCK_ACCESS_FS_READ_DIR |
            LANDLOCK_ACCESS_FS_REMOVE_DIR |
            LANDLOCK_ACCESS_FS_REMOVE_FILE |
            LANDLOCK_ACCESS_FS_MAKE_CHAR |
            LANDLOCK_ACCESS_FS_MAKE_DIR |
            LANDLOCK_ACCESS_FS_MAKE_REG |
            LANDLOCK_ACCESS_FS_MAKE_SOCK |
            LANDLOCK_ACCESS_FS_MAKE_FIFO |
            LANDLOCK_ACCESS_FS_MAKE_BLOCK |
            LANDLOCK_ACCESS_FS_MAKE_SYM;
    if (abiVersion >= 2) { access |= LANDLOCK_ACCESS_FS_REFER; }
    if (abiVersion >= 3) { access |= LANDLOCK_ACCESS_FS_TRUNCATE; }
    if (abiVersion >= 5) { access |= LANDLOCK_ACCESS_FS_IOCTL_DEV; }
    return access;
}

bool allowPath(int rulesetFd, const char *path, __u64 accessFlags)
{
    // (Remind: By default, `open()` follows symlink.)
    // O_PATH: locate the path only (merely ensure it's existed) without even read permission.
    // O_CLOEXEC: close-on-exec. When process calls `exec()`, the fd will be closed by kernel automatically.
    const int fd = open(path, O_PATH | O_CLOEXEC);
    if (fd < 0) { return errno == ENOENT; }  // If the path doesn't exist, return true.
    struct stat status;
    bool ok = fstat(fd, &status) == 0;
    if (ok) {
        landlock_path_beneath_attr rule = {};
        rule.parent_fd = fd;
        if (S_ISDIR(status.st_mode)) {
            rule.allowed_access = accessFlags;
        } else {
            rule.allowed_access = accessFlags & AGG_LANDLOCK_ACCESS_FS__FILE_RIGHTS;
        }
        if (rule.allowed_access) { ok = syscallLandlockAddPathRule(rulesetFd, &rule) == 0; }
    }
    close(fd);
    return ok;
}

} // namespace LandlockHelpers

#endif // Q_OS_LINUX
