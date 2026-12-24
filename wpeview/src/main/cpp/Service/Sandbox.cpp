/**
 * Copyright (C) 2026 AfterColour Studios
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "Sandbox.h"

#include "CrashLog.h"
#include "FileBrokerProtocol.h"
#include "Logging.h"

#define EGL_EGLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <algorithm>
#include <android/hardware_buffer.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/sched.h>
#include <linux/seccomp.h>
#include <string_view>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <ucontext.h>
#include <unistd.h>
#include <vector>

namespace {

using FileBrokerProtocol::Operation;
using FileBrokerProtocol::Request;
using FileBrokerProtocol::Response;

#if defined(__aarch64__)
constexpr uint32_t ARCHITECTURE = AUDIT_ARCH_AARCH64;
#elif defined(__x86_64__)
constexpr uint32_t ARCHITECTURE = AUDIT_ARCH_X86_64;
#else
#error "The sandbox does not know this architecture"
#endif

// Those of the kernel that some versions of the NDK leave out.
constexpr int NR_OPENAT2 = 437;
constexpr int NR_PIDFD_GETFD = 438;
constexpr int NR_FACCESSAT2 = 439;

// The system calls that the handler below carries out with the help of the app's process.
constexpr std::array BROKERED_CALLS = {
    __NR_openat,
    __NR_statx,
    __NR_newfstatat,
    __NR_faccessat,
    NR_FACCESSAT2,
    __NR_readlinkat,
    __NR_statfs,
    __NR_unlinkat,
#if defined(__x86_64__)
    __NR_open,
    __NR_stat,
    __NR_lstat,
    __NR_access,
    __NR_readlink,
    __NR_unlink,
#endif
};

constexpr std::array REFUSED_CALLS = {
    // Files.
    __NR_mkdirat, __NR_renameat2, __NR_linkat, __NR_symlinkat, __NR_mknodat, __NR_fchmodat, __NR_fchmod, __NR_fchown,
    __NR_fsetxattr, __NR_fremovexattr, __NR_fchownat, __NR_utimensat, __NR_truncate, __NR_setxattr, __NR_lsetxattr,
    __NR_getxattr, __NR_lgetxattr, __NR_listxattr, __NR_llistxattr, __NR_removexattr, __NR_lremovexattr, __NR_chdir,
    __NR_fchdir, __NR_chroot, __NR_inotify_add_watch, __NR_name_to_handle_at, __NR_open_by_handle_at, __NR_mount,
    __NR_umount2, __NR_pivot_root, __NR_renameat,
#if defined(__x86_64__)
    __NR_mkdir, __NR_rmdir, __NR_creat, __NR_rename, __NR_link, __NR_symlink, __NR_mknod, __NR_chmod, __NR_chown,
    __NR_lchown, __NR_utime, __NR_utimes, __NR_futimesat,
#endif
    // Programs and other processes.
    __NR_execve, __NR_execveat, __NR_ptrace, __NR_process_vm_readv, __NR_process_vm_writev, __NR_kcmp, __NR_pidfd_open,
    NR_PIDFD_GETFD, __NR_pidfd_send_signal, __NR_tkill, __NR_unshare, __NR_connect, __NR_bind, __NR_listen, __NR_accept,
    __NR_accept4, __NR_setns,
    // Parts of the kernel that a page does not need.
    __NR_bpf, __NR_perf_event_open, __NR_add_key, __NR_request_key, __NR_keyctl, __NR_acct, __NR_init_module,
    __NR_finit_module, __NR_kexec_load, __NR_reboot, __NR_fanotify_init, __NR_fanotify_mark};

// Newer calls that programs do without if the kernel does not have them. The kernel keeps their arguments, or what they
// do later, from the filter.
constexpr std::array MISSING_CALLS
    = {NR_OPENAT2, __NR_clone3, __NR_io_uring_setup, __NR_io_uring_enter, __NR_io_uring_register};

// Those that name a process or a thread group first.
constexpr std::array SIGNAL_CALLS = {__NR_kill, __NR_tgkill, __NR_rt_sigqueueinfo, __NR_rt_tgsigqueueinfo};

constexpr int MAX_FD = 1 << 20;

// Devices that belong to the process that opened them: their drivers refuse others, or mix up the memory of the two. So
// the process opens them before it enters the sandbox, as often as the libraries for graphics may do, and hands those
// files out later. The first one leads to the allocator of graphics memory on many phones.
constexpr std::array OWN_DEVICES = {"/dev/hwbinder", "/dev/kgsl-3d0", "/dev/mali0", "/dev/dri/renderD128"};
constexpr int OWN_DEVICE_FILES = 4;

struct OwnDevice {
    std::array<int, OWN_DEVICE_FILES> files;
    std::atomic<int> used;
};
std::array<OwnDevice, OWN_DEVICES.size()> s_ownDevices;

int s_brokerSocket = -1;
struct sigaction s_previousAction;

class Filter {
public:
    Filter()
    {
        load(offsetof(seccomp_data, arch));
        jumpIfEqual(ARCHITECTURE, 1, 0);
        returnValue(SECCOMP_RET_KILL_PROCESS);
        load(offsetof(seccomp_data, nr));
#if defined(__x86_64__)
        // The calls of the x32 ABI, which are others with the same effect.
        m_code.push_back(BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000U, 0, 1));
        returnValue(SECCOMP_RET_KILL_PROCESS);
#endif
    }

    void load(size_t offset)
    {
        m_code.push_back(BPF_STMT(BPF_LD | BPF_W | BPF_ABS, static_cast<uint32_t>(offset)));
    }

    // The lower half of an argument. Both architectures are little endian.
    void loadArgument(int index)
    {
        load(offsetof(seccomp_data, args) + (index * sizeof(uint64_t)));
    }

    void jumpIfEqual(uint32_t value, int ifSo, int ifNot)
    {
        jump(BPF_JEQ, value, ifSo, ifNot);
    }
    void jumpIfAnyBit(uint32_t bits, int ifSo, int ifNot)
    {
        jump(BPF_JSET, bits, ifSo, ifNot);
    }
    void returnValue(uint32_t value)
    {
        m_code.push_back(BPF_STMT(BPF_RET | BPF_K, value));
    }
    void returnError(int error)
    {
        returnValue(SECCOMP_RET_ERRNO | error);
    }

    void onCall(int call, uint32_t value)
    {
        jumpIfEqual(call, 0, 1);
        returnValue(value);
    }

    // Traps the call unless its flags say that the path is empty, and the file one that is open.
    void onCallWithPathUnlessEmpty(int call, int flagsIndex)
    {
        jumpIfEqual(call, 0, 4);
        loadArgument(flagsIndex);
        jumpIfAnyBit(AT_EMPTY_PATH, 0, 1);
        returnValue(SECCOMP_RET_ALLOW);
        returnValue(SECCOMP_RET_TRAP);
    }

    void allowOnlyWithArgument(int call, int index, uint32_t value, int error)
    {
        jumpIfEqual(call, 0, 4);
        loadArgument(index);
        jumpIfEqual(value, 0, 1);
        returnValue(SECCOMP_RET_ALLOW);
        returnError(error);
    }

    void refuseWithBits(int call, int index, uint32_t bits, int error)
    {
        jumpIfEqual(call, 0, 4);
        loadArgument(index);
        jumpIfAnyBit(bits, 1, 0);
        returnValue(SECCOMP_RET_ALLOW);
        returnError(error);
    }

    // Applies to all threads, at once. Returns 0, or an error number.
    int install()
    {
        returnValue(SECCOMP_RET_ALLOW);
        sock_fprog program = {static_cast<uint16_t>(m_code.size()), m_code.data()};
        if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
            return errno;
        auto result = syscall(__NR_seccomp, SECCOMP_SET_MODE_FILTER, SECCOMP_FILTER_FLAG_TSYNC, &program);
        if (result > 0)
            return ESRCH; // A thread that could not take it.
        return result < 0 ? errno : 0;
    }

private:
    void jump(int test, uint32_t value, int ifSo, int ifNot)
    {
        m_code.push_back(BPF_JUMP(static_cast<uint16_t>(BPF_JMP | test | BPF_K), value, static_cast<uint8_t>(ifSo),
            static_cast<uint8_t>(ifNot)));
    }

    std::vector<sock_filter> m_code;
};

// From here on, what runs in the signal handler: no memory from the heap, and no locks, as the thread may hold any.

// Sends a request to the app's process. Returns 0 or a negative error number. The caller owns the opened file.
int askBroker(Operation operation, int folder, const char* path, int flags, mode_t mode, int* file, char* link)
{
    if (!path)
        return -EFAULT;

    // Bigger than what the stack of a signal handler has to spare, so only the path is on it, once.
    Request request;
    auto length = strnlen(path, sizeof(request.path));
    if (length == sizeof(request.path))
        return -ENAMETOOLONG;
    request.operation = operation;
    request.flags = flags;
    request.mode = mode;
    memcpy(request.path, path, length + 1);

    std::array<int, 2> sockets;
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sockets.data()))
        return -errno;

    iovec data = {&request, offsetof(Request, path) + length + 1};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(2 * sizeof(int))> control = {};
    std::array<int, 2> fds = {sockets[1], folder};
    size_t fdsSize = (path[0] != '/' && folder >= 0 ? 2 : 1) * sizeof(int);
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control.data();
    message.msg_controllen = CMSG_SPACE(fdsSize);
    auto* header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(fdsSize);
    memcpy(CMSG_DATA(header), fds.data(), fdsSize);

    int result = TEMP_FAILURE_RETRY(sendmsg(s_brokerSocket, &message, MSG_NOSIGNAL)) < 0 ? -EACCES : 0;
    close(sockets[1]);
    if (!result) {
        // The answer takes the place of the request.
        static_assert(sizeof(Response) <= sizeof(Request));
        auto* response = reinterpret_cast<Response*>(&request);
        data = {response, sizeof(Response)};
        message = {};
        message.msg_iov = &data;
        message.msg_iovlen = 1;
        message.msg_control = control.data();
        message.msg_controllen = control.size();
        auto size = TEMP_FAILURE_RETRY(recvmsg(sockets[0], &message, MSG_CMSG_CLOEXEC));
        if (size <= static_cast<ssize_t>(offsetof(Response, link)))
            result = -EACCES;
        else
            result = -response->error;
        header = size > 0 ? CMSG_FIRSTHDR(&message) : nullptr;
        if (header && header->cmsg_type == SCM_RIGHTS)
            memcpy(file, CMSG_DATA(header), sizeof(int));
        if (!result && link)
            memcpy(link, response->link, sizeof(response->link));
    }
    close(sockets[0]);
    return result;
}

OwnDevice* ownDevice(const char* path)
{
    for (size_t i = 0; path && i < OWN_DEVICES.size(); i++) {
        if (s_ownDevices[i].files[OWN_DEVICE_FILES - 1] >= 0 && !strcmp(path, OWN_DEVICES[i]))
            return &s_ownDevices[i];
    }
    return nullptr;
}

int openFile(int folder, const char* path, int flags, mode_t mode)
{
    int file = -1;
    if (auto* device = ownDevice(path)) {
        // The last one stays, for copies.
        if (!(flags & O_PATH)) {
            int index = device->used.load();
            while (index < OWN_DEVICE_FILES - 1 && !device->used.compare_exchange_weak(index, index + 1)) {}
            if (index < OWN_DEVICE_FILES - 1)
                file = device->files[index];
        }
        if (file < 0)
            file = fcntl(device->files[OWN_DEVICE_FILES - 1], F_DUPFD_CLOEXEC, 0);
        if (file < 0)
            return -errno;
        fcntl(file, F_SETFL, flags & O_NONBLOCK);
        fcntl(file, F_SETFD, flags & O_CLOEXEC ? FD_CLOEXEC : 0);
        return file;
    }
    int error = askBroker(Operation::Open, folder, path, flags, mode, &file, nullptr);
    if (error)
        return error;
    if (file >= 0 && !(flags & O_CLOEXEC))
        fcntl(file, F_SETFD, 0);
    return file >= 0 ? file : -EACCES;
}

int64_t result(int64_t value)
{
    return value < 0 ? -errno : value;
}

// Opens the path without access to its content, which is enough to ask about it.
template <typename Query> int64_t queryFile(int folder, const char* path, int flags, Query query)
{
    int file = openFile(folder, path, O_PATH | O_CLOEXEC | (flags & AT_SYMLINK_NOFOLLOW ? O_NOFOLLOW : 0), 0);
    if (file < 0)
        return file;
    int64_t value = result(query(file));
    close(file);
    return value;
}

int64_t statFile(int folder, const char* path, void* buffer, int flags)
{
    return queryFile(
        folder, path, flags, [&](int file) { return syscall(__NR_newfstatat, file, "", buffer, AT_EMPTY_PATH); });
}

int64_t accessFile(int folder, const char* path, int mode)
{
    if (ownDevice(path))
        return mode & X_OK ? -EACCES : 0;
    int file = -1;
    return askBroker(Operation::Access, folder, path, mode, 0, &file, nullptr);
}

int64_t readLink(int folder, const char* path, char* buffer, size_t size)
{
    int file = -1;
    // /proc/self/fd/<number>, which only the process itself may read. It has the file, so it sends that.
    static constexpr std::string_view ownFiles = "/proc/self/fd/";
    if (path && !strncmp(path, ownFiles.data(), ownFiles.size())) {
        folder = 0;
        for (const auto* digit = path + ownFiles.size(); *digit; digit++) {
            if (*digit < '0' || *digit > '9' || folder > MAX_FD)
                return -ENOENT;
            folder = (folder * 10) + (*digit - '0');
        }
        path = "";
    }
    std::array<char, sizeof(Response::link)> link;
    if (int error = askBroker(Operation::ReadLink, folder, path, 0, 0, &file, link.data()))
        return error;
    auto length = std::min(strnlen(link.data(), link.size()), size);
    memcpy(buffer, link.data(), length);
    return static_cast<int64_t>(length);
}

int64_t unlinkFile(int folder, const char* path, int flags)
{
    int file = -1;
    return flags ? -EACCES : askBroker(Operation::Unlink, folder, path, 0, 0, &file, nullptr);
}

template <typename T> T as(uint64_t value)
{
    return reinterpret_cast<T>(value);
}

int64_t carryOut(int call, const std::array<uint64_t, 5>& args)
{
    int folder = static_cast<int>(args[0]);
    const auto* path = as<const char*>(args[1]);
    switch (call) {
    case __NR_openat:
        return openFile(folder, path, static_cast<int>(args[2]), args[3]);
    case __NR_newfstatat:
        return statFile(folder, path, as<void*>(args[2]), static_cast<int>(args[3]));
    case __NR_statx:
        return queryFile(folder, path, static_cast<int>(args[2]),
            [&](int file) { return syscall(__NR_statx, file, "", AT_EMPTY_PATH, args[3], args[4]); });
    case __NR_faccessat:
    case NR_FACCESSAT2:
        return accessFile(folder, path, static_cast<int>(args[2]));
    case __NR_readlinkat:
        return readLink(folder, path, as<char*>(args[2]), args[3]);
    case __NR_statfs:
        return queryFile(AT_FDCWD, as<const char*>(args[0]), 0,
            [&](int file) { return fstatfs(file, as<struct statfs*>(args[1])); });
    case __NR_unlinkat:
        return unlinkFile(folder, path, static_cast<int>(args[2]));
#if defined(__x86_64__)
    case __NR_open:
        return openFile(AT_FDCWD, as<const char*>(args[0]), static_cast<int>(args[1]), args[2]);
    case __NR_stat:
        return statFile(AT_FDCWD, as<const char*>(args[0]), as<void*>(args[1]), 0);
    case __NR_lstat:
        return statFile(AT_FDCWD, as<const char*>(args[0]), as<void*>(args[1]), AT_SYMLINK_NOFOLLOW);
    case __NR_access:
        return accessFile(AT_FDCWD, as<const char*>(args[0]), static_cast<int>(args[1]));
    case __NR_readlink:
        return readLink(AT_FDCWD, as<const char*>(args[0]), as<char*>(args[1]), args[2]);
    case __NR_unlink:
        return unlinkFile(AT_FDCWD, as<const char*>(args[0]), 0);
#endif
    default:
        return -ENOSYS;
    }
}

bool isBrokered(int call)
{
    return std::any_of(BROKERED_CALLS.begin(), BROKERED_CALLS.end(), [&](int brokered) { return brokered == call; });
}

// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
void onRefusedCall(int signal, siginfo_t* info, void* data)
{
    constexpr int SECCOMP_CODE = 1; // SYS_SECCOMP
    if (info->si_code != SECCOMP_CODE || !isBrokered(info->si_syscall)) {
        // Another filter: that of Android for all apps.
        if (s_previousAction.sa_flags & SA_SIGINFO)
            s_previousAction.sa_sigaction(signal, info, data);
        else if (s_previousAction.sa_handler != SIG_DFL && s_previousAction.sa_handler != SIG_IGN)
            s_previousAction.sa_handler(signal);
        else
            _exit(1);
        return;
    }

    int savedErrno = errno;
    auto& context = static_cast<ucontext_t*>(data)->uc_mcontext;
#if defined(__aarch64__)
    context.regs[0] = carryOut(
        info->si_syscall, {context.regs[0], context.regs[1], context.regs[2], context.regs[3], context.regs[4]});
#else
    auto& registers = context.gregs;
    auto argument = [&](int index) { return static_cast<uint64_t>(registers[index]); };
    registers[REG_RAX] = carryOut(info->si_syscall,
        {argument(REG_RDI), argument(REG_RSI), argument(REG_RDX), argument(REG_R10), argument(REG_R8)});
#endif
    errno = savedErrno;
}

// NOLINTEND(cppcoreguidelines-pro-type-union-access)

void openOwnDevices()
{
    for (size_t i = 0; i < OWN_DEVICES.size(); i++) {
        for (int& file : s_ownDevices[i].files)
            file = open(OWN_DEVICES[i], O_RDWR | O_CLOEXEC);
    }
}

// Draws into a buffer of graphics memory as WebKit does for a page. The libraries of the device for such memory open
// their files on first use, which differ from maker to maker, and end the process if they cannot.
void drawToBuffer(EGLDisplay display)
{
    AHardwareBuffer_Desc description = {};
    description.width = 64;
    description.height = 64;
    description.layers = 1;
    description.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    description.usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE
        | AHARDWAREBUFFER_USAGE_CPU_READ_RARELY;
    AHardwareBuffer* buffer = nullptr;
    if (AHardwareBuffer_allocate(&description, &buffer))
        return;
    const std::array<EGLint, 3> attributes = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    auto* image = eglCreateImageKHR(
        display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, eglGetNativeClientBufferANDROID(buffer), attributes.data());
    if (image != EGL_NO_IMAGE_KHR) {
        GLuint texture = 0;
        GLuint framebuffer = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, image);
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &texture);
        eglDestroyImageKHR(display, image);
    }
    void* pixels = nullptr;
    if (!AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_RARELY, -1, nullptr, &pixels))
        AHardwareBuffer_unlock(buffer, nullptr);
    AHardwareBuffer_release(buffer);
}

// Starts the driver of the GPU, which may need more than it gets in the sandbox.
void startGpu()
{
    auto* display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(display, nullptr, nullptr))
        return;
    const std::array<EGLint, 5> configAttributes
        = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE};
    EGLConfig config;
    EGLint count = 0;
    if (!eglChooseConfig(display, configAttributes.data(), &config, 1, &count) || !count)
        return;
    const std::array<EGLint, 3> contextAttributes = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    const std::array<EGLint, 5> surfaceAttributes = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    auto* context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes.data());
    auto* surface = eglCreatePbufferSurface(display, config, surfaceAttributes.data());
    if (eglMakeCurrent(display, surface, surface, context)) {
        glClear(GL_COLOR_BUFFER_BIT);
        glFinish();
        drawToBuffer(display);
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
}

} // namespace

void Sandbox::enter(int brokerSocket)
{
    CrashLog::start();
    startGpu();
    openOwnDevices();
    // Without this, the kernel hides the files of the process in /proc even from the app's own process, which opens
    // them for this one. Android itself reads them now and then, and ends the process if it cannot.
    prctl(PR_SET_DUMPABLE, 1, 0, 0, 0);
    s_brokerSocket = brokerSocket;

    struct sigaction action = {};
    action.sa_sigaction = onRefusedCall; // NOLINT(cppcoreguidelines-pro-type-union-access)
    action.sa_flags = SA_SIGINFO | SA_RESTART | SA_NODEFER;
    sigaction(SIGSYS, &action, &s_previousAction);

    Filter filter;
    for (int call : BROKERED_CALLS) {
        if (call == __NR_newfstatat)
            filter.onCallWithPathUnlessEmpty(call, 3);
        else if (call == __NR_statx)
            filter.onCallWithPathUnlessEmpty(call, 2);
        else
            filter.onCall(call, SECCOMP_RET_TRAP);
    }
    for (int call : REFUSED_CALLS)
        filter.onCall(call, SECCOMP_RET_ERRNO | EACCES);
    for (int call : MISSING_CALLS)
        filter.onCall(call, SECCOMP_RET_ERRNO | ENOSYS);
    for (int call : SIGNAL_CALLS)
        filter.allowOnlyWithArgument(call, 0, getpid(), EPERM);
    // Only pairs of sockets work, which programs pass to each other, as nothing may connect.
    filter.allowOnlyWithArgument(__NR_socket, 0, AF_UNIX, EACCES);
    filter.refuseWithBits(__NR_clone, 0,
        CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWNET | CLONE_NEWIPC | CLONE_NEWUTS | CLONE_NEWCGROUP,
        EPERM);

    if (int error = filter.install()) {
        Logging::logError("Sandbox: cannot enter: error %d", error);
        _exit(1);
    }
    Logging::logDebug("Sandbox: entered");
}
