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

#include "mainsandbox.h"

#ifdef Q_OS_LINUX
#include <QCoreApplication>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QSysInfo>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <sys/ioctl.h>
#include <sys/personality.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

Q_LOGGING_CATEGORY(qlcMainSandbox, "mainsandbox")

// ======================================================
// Sanitizers
// ======================================================
// LeakSanitizer (also a part of AddressSanitizer) stops the threads with `ptrace()` at exit, which the filter turns off.
// GCC < 14 has no `__has_feature`, hence the nested `#if`.
// Not detected: GCC's `-fsanitize=leak` alone, which defines no macro. Use `-fsanitize=address` instead.
#if defined(__SANITIZE_ADDRESS__)
#define MAIN_SANDBOX_SKIPPED_FOR_SANITIZER
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(leak_sanitizer)
#define MAIN_SANDBOX_SKIPPED_FOR_SANITIZER
#endif
#endif

// ======================================================
// `seccomp` and BPF definitions
// ======================================================
// > - See `extractorsandbox.cpp` for how BPF works
// > - When you change the `#if` below, change the same `#if` in `extractorsandbox.cpp` too.
// ======================================================
//
// The system call numbers in the filter are only valid for the architecture they were compiled for.
// So the filter is defined only for the architectures below, with 2 more conditions:
// - `!defined(__ILP32__)`: not x32 (`gcc -mx32`).
//   - An x32 program also defines `__x86_64__`, but all its system calls are x32 ones. (any process encountering this should always be killed for safety)
//     (So without this condition, an x32 build would be killed right after the filter is turned on.)
// - Little-endian: the filter reads only the first 4 bytes of a 64-bit argument (e.g. the flags of `clone()`).
//   - On little-endian, the first 4 bytes are the low 32 bits, which hold the flags.
//   - On big-endian (e.g. `aarch64_be`), they are the high 32 bits, so the check would read a wrong value.
// Otherwise, `SANDBOX_SECCOMP_ARCH` is not defined, and no filter is applied ("no filter for this CPU architecture yet").
#if defined(__x86_64__) && !defined(__ILP32__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define SANDBOX_SECCOMP_ARCH AUDIT_ARCH_X86_64
#elif defined(__aarch64__) && !defined(__ILP32__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define SANDBOX_SECCOMP_ARCH AUDIT_ARCH_AARCH64
#endif

#if defined(SANDBOX_SECCOMP_ARCH) && !defined(MAIN_SANDBOX_SKIPPED_FOR_SANITIZER)
/// Makes the system call `name` fail with `error`.
#define DENY(name, error) \
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##name, 0, 1), \
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | (error))

/*
 * ================================================
 * Clarify `clone()` and `unshare()` and namespace
 * ================================================
 * - Both `clone` and `unshare` are system calls. (and glibc provides same-name C APIs for both system calls.)
 * - Both `clone` and `unshare` do NOT always create new namespace.
 *
 *
 * # `clone()` -- Create new process or thread.
 *   - Only when the flags `CLONE_NEW*` is/are passed to `clone()`, new namespace is created.
 *   - Widely used, `fork()` and `pthread_create` also relies on it.
 *      - Therefore, only block namespace-related flags.
 *
 * # `unshare()`  -- Make a resource "private" on an existing process or thread (stop sharing the resource with the other threads.)
 *   - Only when the flags `CLONE_NEW*` is/are passed to `unshare()`, new namespace is created.
 *   - Mostly used for namespace.
 *      - BUT still cannot 100% sure if a complex program like Qt GUI application really don't use it (e.g. `unshare(CLONE_FILES)`), therefore:
 *         - Main Qt GUI application: block only the namespace-related flags.
 *         - Extractor: block `unshare` completely
 */

/// The aggregated flags of `clone()` which should be blocked .
/// - If `clone()` is called with any of them, the filter blocks it (`EPERM`). Without them, `clone()` is allowed (threads, `fork()`).
/// - No CLONE_NEWTIME: for `clone()`, that bit is a part of the exit signal (`CSIGNAL`), so `clone()` cannot create a time namespace.
constexpr __u32 AGG_CLONE_NEW_NAMESPACES =
        CLONE_NEWNS |
        CLONE_NEWCGROUP |
        CLONE_NEWUTS |
        CLONE_NEWIPC |
        CLONE_NEWUSER |
        CLONE_NEWPID |
        CLONE_NEWNET;

/// The aggregated flags of `unshare()` which should be blocked .
/// - If `unshare()` is called with any of them, the filter blocks it (`EPERM`).
/// - Its other flags create no namespace (`CLONE_FILES`, `CLONE_FS`, `CLONE_SYSVSEM`), so they are still allowed.
/// - With `CLONE_NEWTIME`: unlike `clone()`, `unshare()` can create a time namespace.
constexpr __u32 AGG_UNSHARE_NEW_NAMESPACES = AGG_CLONE_NEW_NAMESPACES | CLONE_NEWTIME;

/// What a GUI app never needs. Unlike the filter of extractorsandbox.cpp, it allows sockets (X11, Wayland, D-Bus, audio),
/// `memfd_create()` (shared memory of Wayland and PipeWire) and `execveat()`.
constexpr sock_filter MAIN_PROCESS_SECCOMP_FILTERS[] = {
    /// Kill the process on a system call of another architecture: the numbers below mean other system calls there.
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)), // Read 4 bytes from `seccomp_data.arch` into A
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SANDBOX_SECCOMP_ARCH, 1, 0), // If SANDBOX_SECCOMP_ARCH (that is, contant K) == A, skip the following 1 command.
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)), // Read the system call number into A, for `DENY`.
#ifdef __x86_64__
    /// Also kill the process when encountering x32 system calls. (because x32's NRs are all >= `__X32_SYSCALL_BIT`.)
    BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, __X32_SYSCALL_BIT, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
#endif
    /// Namespaces. A filter cannot read the flags of clone3(), which are in memory: ENOSYS makes glibc use clone().
    DENY(clone3, ENOSYS),  // `clone3()`'s content is a structure whose content is invisible in `seccomp_data`, so block it. glibc will fallback to `clone()` automatically when `clone3()` returns `ENOSYS`
    DENY(setns, EPERM),
    /// Other processes: their memory and their file descriptors.
    DENY(ptrace, EPERM),
    DENY(process_vm_readv, EPERM),
    DENY(process_vm_writev, EPERM),
    DENY(pidfd_getfd, EPERM),
    /// Kernel attack surfaces that a GUI app does not need.
    DENY(io_uring_setup, EPERM),
    DENY(io_uring_enter, EPERM),
    DENY(io_uring_register, EPERM),
    DENY(bpf, EPERM),
    DENY(perf_event_open, EPERM),
    DENY(userfaultfd, EPERM),
#ifdef __x86_64__   // aarch64 has no modify_ldt().
    DENY(modify_ldt, EPERM),
#endif
    DENY(keyctl, EPERM),
    DENY(add_key, EPERM),
    DENY(request_key, EPERM),
    DENY(mount, EPERM),
    DENY(umount2, EPERM),
    DENY(pivot_root, EPERM),
    DENY(chroot, EPERM),
    DENY(fsopen, EPERM),
    DENY(fsconfig, EPERM),
    DENY(fsmount, EPERM),
    DENY(fspick, EPERM),
    DENY(move_mount, EPERM),
    DENY(open_tree, EPERM),
    DENY(mount_setattr, EPERM),
    /// Sockets: only allow the families that a GUI app uses. Rare families may have kernel bugs.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 0, 7),   // If A != `__NR_socket`, skip this block (7 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the low 32 bits of `args[0]` (the family) into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 4, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 3, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 2, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_NETLINK, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EAFNOSUPPORT),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    /// `socketpair()`: only AF_UNIX. (AF_TIPC also supports it.)
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socketpair, 0, 4),   // If A != `__NR_socketpair`, skip this block (4 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the low 32 bits of `args[0]` (the family) into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_UNIX, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EAFNOSUPPORT),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    /// `personality()`: only the default (PER_LINUX) and the query (0xffffffff). Because the other personalities can turn off ASLR (`ADDR_NO_RANDOMIZE`) from the next `execve()` on, e.g. for lha / unar.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_personality, 0, 5),   // If A != `__NR_personality`, skip this block (5 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the low 32 bits of `args[0]` into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, PER_LINUX, 2, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xffffffff, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    /// Block all `ioctl()` system calls which may be abused as TTY injection (TIOCSTI and TIOCLINUX)
    ///   - Note 1: Compare only the lowest 4bytes (32bits): else the same command with other high bits slips through (CVE-2019-10063 of Flatpak).
    ///   - Note 2: All codes here are wrapped inside `#if __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__`, so don't need to calculate offset when getting the lowest 4 bytes.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_ioctl, 0, 5),   // If A != `__NR_ioctl`, skip this block (5 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args) + sizeof(__u64)),  // Read the lowest 4 bytes (`BPF_W` means `word`) of `args[1]` into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, TIOCSTI, 2, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, TIOCLINUX, 1, 0),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),   // Any other `ioctl()` calls
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    /// Block all `clone()` system calls which will create new namespaces.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 4),   // If A != `__NR_clone`, skip this block (4 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the lowest 4 bytes (`BPF_W` means `word`) of `args[0]` into A.
    BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, AGG_CLONE_NEW_NAMESPACES, 0, 1),  // If (A & AGG_CLONE_NEW_NAMESPACES), next line, else skip it.
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    /// Block all `unshare()` system calls which will create new namespaces.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_unshare, 0, 3),   // If A != `__NR_unshare`, skip this block (3 commands).
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the lowest 4 bytes (`BPF_W` means `word`) of `args[0]` into A.
    BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, AGG_UNSHARE_NEW_NAMESPACES, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),   // Allow all the other system calls.
};
#undef DENY

/// Added on top of the filter above by `--deny-network`: no IPv4 / IPv6 sockets.
/// No architecture check. Because the strictest filtering result of all filters wins.
constexpr sock_filter DENY_NETWORK_SECCOMP_FILTERS[] = {
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)), // Read the system call number into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 0, 4),   // If A != `__NR_socket`, skip to the last command.
    BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args)),  // Read the low 32 bits of `args[0]` (the family) into A.
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 1, 0),
    BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 0, 1),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EAFNOSUPPORT),
    BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
};
#endif

} // namespace


MainSandboxResult sandboxMainProcess([[maybe_unused]] bool denyNetwork)
{
#if defined(MAIN_SANDBOX_SKIPPED_FOR_SANITIZER)
    qCInfo(qlcMainSandbox) << "No seccomp filter: built with a sanitizer, which needs ptrace().";
    return {MainSandboxStatus::SkippedForSanitizer, nullptr, 0};
#elif !defined(SANDBOX_SECCOMP_ARCH)
    qCWarning(qlcMainSandbox) << "No seccomp filter for this CPU architecture yet:" << QSysInfo::buildCpuArchitecture();
    return {MainSandboxStatus::UnsupportedArchitecture, nullptr, 0};
#else
    // Required by seccomp without root. No child process can gain privileges any more, e.g. via setuid.
    // `0UL` means "(unsigned long)0" instead of `(int)0`, which is required by `PR_SET_NO_NEW_PRIVS`.
    if (prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) != 0) {
        const int error = errno;
        qCWarning(qlcMainSandbox) << "Cannot set no_new_privs:" << strerror(error);
        return {MainSandboxStatus::Failed, "no_new_privs", error};
    }
    const sock_fprog mainSeccompProgram = {
        static_cast<unsigned short>(sizeof(MAIN_PROCESS_SECCOMP_FILTERS) / sizeof(MAIN_PROCESS_SECCOMP_FILTERS[0])),
        const_cast<sock_filter *>(MAIN_PROCESS_SECCOMP_FILTERS),
    };
    // TSYNC: also for the threads that already exist (normally none yet). When it cannot synchronize one, it returns the ID of that thread, not -1.
    const long mainSeccompResult = syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &mainSeccompProgram);
    if (mainSeccompResult != 0) {
        const int error = mainSeccompResult < 0 ? errno : 0;
        qCWarning(qlcMainSandbox) << "Cannot turn on the seccomp filter:" << mainSeccompResult << (error != 0 ? strerror(error) : "");
        return {MainSandboxStatus::Failed, mainSeccompResult < 0 ? "seccomp" : "seccomp TSYNC", error};
    }
    qCDebug(qlcMainSandbox) << "The seccomp filter of the main process is on.";
    // --deny-network
    if (denyNetwork) {
        const sock_fprog denyNetworkSeccompProgram = {
            static_cast<unsigned short>(sizeof(DENY_NETWORK_SECCOMP_FILTERS) / sizeof(DENY_NETWORK_SECCOMP_FILTERS[0])),
            const_cast<sock_filter *>(DENY_NETWORK_SECCOMP_FILTERS),
        };
        const long denyNetworkSeccompResult = syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &denyNetworkSeccompProgram);
        if (denyNetworkSeccompResult != 0) {
            const int error = denyNetworkSeccompResult < 0 ? errno : 0;
            qCWarning(qlcMainSandbox) << "Cannot block new IPv4 / IPv6 sockets:" << denyNetworkSeccompResult << (error != 0 ? strerror(error) : "");
            return {MainSandboxStatus::DenyNetworkFailed, denyNetworkSeccompResult < 0 ? "seccomp" : "seccomp TSYNC", error};
        }
        qCInfo(qlcMainSandbox) << "New IPv4 / IPv6 sockets are blocked (--deny-network).";
    }
    return {MainSandboxStatus::Applied, nullptr, 0};
#endif
}

void warnIfMainProcessIsNotSandboxed(const MainSandboxResult &result, QWidget *parent)
{
    QString title = QCoreApplication::translate("MainSandbox", "No Sandbox");
    QString text;
    QString reason = QString::fromLatin1(result.failedStep);
    if (result.error != 0) {
        reason += ": "_L1 + QString::fromLocal8Bit(strerror(result.error));
    }
    switch (result.status) {
    case MainSandboxStatus::Applied:
    case MainSandboxStatus::SkippedForSanitizer:
        return;
    case MainSandboxStatus::UnsupportedArchitecture:
        text = QCoreApplication::translate("MainSandbox", "The seccomp sandbox is not available on this CPU architecture (%1), so this program runs without it.")
                   .arg(QSysInfo::buildCpuArchitecture());
        break;
    case MainSandboxStatus::Failed:
        text = QCoreApplication::translate("MainSandbox", "The seccomp sandbox could not be turned on (%1), so this program runs without it.")
                   .arg(reason);
        break;
    case MainSandboxStatus::DenyNetworkFailed:
        title = QCoreApplication::translate("MainSandbox", "Network Not Blocked");
        text = QCoreApplication::translate("MainSandbox", "The seccomp sandbox is on, but --deny-network could not block IPv4 / IPv6 sockets (%1), so this program can still use the network.")
                   .arg(reason);
        break;
    }
    QMessageBox::warning(parent, title, text);
}
#endif // Q_OS_LINUX
