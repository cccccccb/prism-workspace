#include "process_sandbox_p.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <vector>

#ifndef SECCOMP_RET_KILL_PROCESS
#define SECCOMP_RET_KILL_PROCESS SECCOMP_RET_KILL
#endif

namespace prism::host::detail {

namespace {

#if defined(__x86_64__)
constexpr std::uint32_t kExpectedAuditArch = AUDIT_ARCH_X86_64;
#elif defined(__aarch64__)
constexpr std::uint32_t kExpectedAuditArch = AUDIT_ARCH_AARCH64;
#else
#error "Unsupported architecture for Prism native Seccomp-BPF sandbox"
#endif

// Syscalls permanently denied with EPERM after Layer 1 namespace setup completes.
// Covers namespace/mount escape, cross-process memory/fd inspection, kernel/BPF/io_uring,
// module/reboot/swap/clock/keyring administration.
constexpr std::uint32_t kBlockedSyscalls[] = {
// Namespace and mount manipulation
#ifdef __NR_unshare
    __NR_unshare,
#endif
#ifdef __NR_setns
    __NR_setns,
#endif
#ifdef __NR_mount
    __NR_mount,
#endif
#ifdef __NR_umount2
    __NR_umount2,
#endif
#ifdef __NR_pivot_root
    __NR_pivot_root,
#endif
#ifdef __NR_chroot
    __NR_chroot,
#endif
#ifdef __NR_open_tree
    __NR_open_tree,
#endif
#ifdef __NR_move_mount
    __NR_move_mount,
#endif
#ifdef __NR_fsopen
    __NR_fsopen,
#endif
#ifdef __NR_fsconfig
    __NR_fsconfig,
#endif
#ifdef __NR_fsmount
    __NR_fsmount,
#endif
#ifdef __NR_fspick
    __NR_fspick,
#endif
#ifdef __NR_mount_setattr
    __NR_mount_setattr,
#endif
// Cross-process tracing and descriptor/memory inspection
#ifdef __NR_ptrace
    __NR_ptrace,
#endif
#ifdef __NR_process_vm_readv
    __NR_process_vm_readv,
#endif
#ifdef __NR_process_vm_writev
    __NR_process_vm_writev,
#endif
#ifdef __NR_pidfd_open
    __NR_pidfd_open,
#endif
#ifdef __NR_pidfd_getfd
    __NR_pidfd_getfd,
#endif
#ifdef __NR_kcmp
    __NR_kcmp,
#endif
#ifdef __NR_userfaultfd
    __NR_userfaultfd,
#endif
#ifdef __NR_process_mrelease
    __NR_process_mrelease,
#endif
// Kernel attack surface, modules, io_uring, hardware, and system administration
#ifdef __NR_bpf
    __NR_bpf,
#endif
#ifdef __NR_perf_event_open
    __NR_perf_event_open,
#endif
#ifdef __NR_io_uring_setup
    __NR_io_uring_setup,
#endif
#ifdef __NR_io_uring_enter
    __NR_io_uring_enter,
#endif
#ifdef __NR_io_uring_register
    __NR_io_uring_register,
#endif
#ifdef __NR_kexec_load
    __NR_kexec_load,
#endif
#ifdef __NR_kexec_file_load
    __NR_kexec_file_load,
#endif
#ifdef __NR_init_module
    __NR_init_module,
#endif
#ifdef __NR_finit_module
    __NR_finit_module,
#endif
#ifdef __NR_delete_module
    __NR_delete_module,
#endif
#ifdef __NR_reboot
    __NR_reboot,
#endif
#ifdef __NR_swapon
    __NR_swapon,
#endif
#ifdef __NR_swapoff
    __NR_swapoff,
#endif
#ifdef __NR_acct
    __NR_acct,
#endif
#ifdef __NR_quotactl
    __NR_quotactl,
#endif
#ifdef __NR_syslog
    __NR_syslog,
#endif
#ifdef __NR_settimeofday
    __NR_settimeofday,
#endif
#ifdef __NR_clock_settime
    __NR_clock_settime,
#endif
#ifdef __NR_adjtimex
    __NR_adjtimex,
#endif
#ifdef __NR_clock_adjtime
    __NR_clock_adjtime,
#endif
#ifdef __NR_sethostname
    __NR_sethostname,
#endif
#ifdef __NR_setdomainname
    __NR_setdomainname,
#endif
#ifdef __NR_add_key
    __NR_add_key,
#endif
#ifdef __NR_request_key
    __NR_request_key,
#endif
#ifdef __NR_keyctl
    __NR_keyctl,
#endif
#ifdef __NR_lookup_dcookie
    __NR_lookup_dcookie,
#endif
#ifdef __NR_open_by_handle_at
    __NR_open_by_handle_at,
#endif
#ifdef __NR_name_to_handle_at
    __NR_name_to_handle_at,
#endif
#ifdef __NR_ioperm
    __NR_ioperm,
#endif
#ifdef __NR_iopl
    __NR_iopl,
#endif
#ifdef __NR_modify_ldt
    __NR_modify_ldt,
#endif
#ifdef __NR_vhangup
    __NR_vhangup,
#endif
#ifdef __NR_personality
    __NR_personality,
#endif
};

constexpr std::size_t kBlockedCount = sizeof(kBlockedSyscalls) / sizeof(kBlockedSyscalls[0]);
static_assert(kBlockedCount > 0 && kBlockedCount < 250,
              "BPF 8-bit jump offset requires fewer than 250 blocked syscalls");

std::vector<sock_filter> BuildSeccompFilterProgram()
{
    std::vector<sock_filter> filter;
    filter.reserve(kBlockedCount + 6U);

    // 1. Validate syscall architecture; kill process immediately on ABI mismatch (e.g. x32/compat).
    filter.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
                              static_cast<std::uint32_t>(offsetof(seccomp_data, arch))));
    filter.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kExpectedAuditArch, 1, 0));
    filter.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS));

    // 2. Load syscall number and compare against the denylist table.
    filter.push_back(
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, static_cast<std::uint32_t>(offsetof(seccomp_data, nr))));
    for (std::size_t i = 0; i < kBlockedCount; ++i) {
        const auto remaining = static_cast<std::uint8_t>(kBlockedCount - 1U - i);
        // If matched, jump over remaining checks + ALLOW statement directly to DENY.
        filter.push_back(BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kBlockedSyscalls[i],
                                  static_cast<std::uint8_t>(remaining + 1U), 0));
    }

    // 3. Default allow, followed by the EPERM denial return.
    filter.push_back(BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW));
    filter.push_back(
        BPF_STMT(BPF_RET | BPF_K,
                 SECCOMP_RET_ERRNO | (static_cast<std::uint32_t>(EPERM) & SECCOMP_RET_DATA)));
    return filter;
}

} // namespace

bool ApplySeccompFilter(SandboxStatus *status, std::string *diagnostic)
{
    std::vector<sock_filter> filter = BuildSeccompFilterProgram();
    sock_fprog prog{};
    prog.len = static_cast<unsigned short>(filter.size());
    prog.filter = filter.data();

    if (::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog) != 0) {
        if (diagnostic) {
            *diagnostic = "prctl(PR_SET_SECCOMP) failed: " + std::string(std::strerror(errno));
        }
        return false;
    }

    if (status) {
        status->seccomp_active = true;
    }
    return true;
}

} // namespace prism::host::detail
