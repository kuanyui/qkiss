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

#ifndef LANDLOCKHELPERS_H
#define LANDLOCKHELPERS_H

#include <QtGlobal>

#ifdef Q_OS_LINUX
#include <cstddef>
#include <linux/landlock.h>

/// Landlock helpers, shared by `extractorsandbox.cpp` and `mainappsandboxlandlock.cpp`.
/// - ATTENTION: keep these helpers async-signal-safe (system calls & C strings only; no malloc, no Qt).
///   Because `extractorsandbox.cpp` calls these helpers in the child process, between `fork()` and `exec()`.
namespace LandlockHelpers {

// ======================================================
// Landlock System Call Wrapper Functions
// (glibc has no wrappers for Landlock, so wrap them by ourselves.)
// ======================================================

/// Syscall wrapper for Landlock.
/// Create empty ruleset and return a fd of it.
/// @return -1 if error.
int syscallLandlockCreateRuleset(const landlock_ruleset_attr *attributes, size_t size, __u32 flags);

/// Syscall wrapper for Landlock.
/// Yeah... syscall `__NR_landlock_create_ruleset` is also used to get Landlock ABI version...
/// @return -1 means not support.
int syscallLandlockGetAbiVersion();

/// Syscall wrapper for Landlock.
/// Add rule into ruleset (ex: `/usr` is RO)
/// @return -1 if error. 0 if success.
int syscallLandlockAddPathRule(int rulesetFd, const landlock_path_beneath_attr *rule);

/// Syscall wrapper for Landlock.
/// Apply ruleset to self (and cannot be removed by itself anymore.)
/// @return -1 if error. 0 if success.
int syscallLandlockRestrictSelf(int rulesetFd);

// ======================================================
// Landlock Contants
// ======================================================

inline constexpr __u64 AGG_LANDLOCK_ACCESS_FS_READ =
        LANDLOCK_ACCESS_FS_READ_FILE |
        LANDLOCK_ACCESS_FS_READ_DIR;
inline constexpr __u64 AGG_LANDLOCK_ACCESS_FS_EXECUTE =
        LANDLOCK_ACCESS_FS_EXECUTE;
inline constexpr __u64 AGG_LANDLOCK_ACCESS_FS_WRITE =
        LANDLOCK_ACCESS_FS_WRITE_FILE |
        LANDLOCK_ACCESS_FS_REMOVE_DIR |
        LANDLOCK_ACCESS_FS_REMOVE_FILE |
        LANDLOCK_ACCESS_FS_MAKE_DIR |
        LANDLOCK_ACCESS_FS_MAKE_REG |
        LANDLOCK_ACCESS_FS_MAKE_SYM |
        LANDLOCK_ACCESS_FS_REFER |
        LANDLOCK_ACCESS_FS_TRUNCATE;

/// The rights that only a file (**NOT** a folder!!!) can have.
inline constexpr __u64 AGG_LANDLOCK_ACCESS_FS__FILE_RIGHTS =
        LANDLOCK_ACCESS_FS_EXECUTE |
        LANDLOCK_ACCESS_FS_WRITE_FILE |
        LANDLOCK_ACCESS_FS_READ_FILE |
        LANDLOCK_ACCESS_FS_TRUNCATE |
        LANDLOCK_ACCESS_FS_IOCTL_DEV;

/// - Get our-defined list of `LANDLOCK_ACCESS_FS_*`, which will be blocked by default.
///   - `landlock_ruleset_attr` contains fields `handled_access_fs`, `handled_access_net`, `scoped`. This function only returns `handled_access_fs`.
/// - If set this into `landlock_ruleset_attr.handled_access_fs`, **ALL paths in this system** will be denied by default (whitelist mode),
///   you need to add exceptions into whitelist via `landlock_path_beneath_attr.allowed_access` and `__NR_landlock_add_rule`
/// @return `fs_access` (`landlock_ruleset_attr.handled_access_fs`)
__u64 getDefaultBlockedLandlockAccesFs(int abiVersion);

// ======================================================
// Landlock Logics
// ======================================================

/// Add allow (`access`) rule to ruleset.
/// Grants `access` beneath the folder `path`, or on `path` itself if it is a file.
/// @returns false on error. A path that does not exist is skipped without raising error.
bool allowPath(int rulesetFd, const char *path, __u64 accessFlags);

} // namespace LandlockHelpers

#endif // Q_OS_LINUX
#endif // LANDLOCKHELPERS_H
