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

#include "CrashLog.h"

#include <android/log.h>
#include <array>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

namespace {

constexpr std::array SIGNALS = {SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGABRT, SIGFPE};
constexpr int MAX_FRAMES = 32;
constexpr uintptr_t MAX_FRAME_DISTANCE = 1 << 20;
constexpr unsigned MAX_SECONDS = 3;
// Some processors sign the addresses to return to in the bits above these.
constexpr uintptr_t ADDRESS_BITS = (1ULL << 48) - 1;
constexpr size_t THREAD_NAME_SIZE = 16;

template <typename... Args> void log(const char* format, Args... args)
{
    __android_log_print(ANDROID_LOG_FATAL, "WPECrash", format, args...);
}

void logFrame(int number, uintptr_t address)
{
    address &= ADDRESS_BITS;
    Dl_info info = {};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
    if (!dladdr(reinterpret_cast<void*>(address), &info) || !info.dli_fname) {
        log("  #%d unknown", number);
        return;
    }
    const char* name = strrchr(info.dli_fname, '/');
    log("  #%d %s %zx", number, name ? name + 1 : info.dli_fname,
        static_cast<size_t>(address - reinterpret_cast<uintptr_t>(info.dli_fbase)));
}

// Asks the kernel, as Android's runtime keeps the actions that it is asked for to itself.
void resetAction(int number)
{
    constexpr size_t KERNEL_MASK_SIZE = 8;
    constexpr std::array<uint64_t, 4> defaultAction = {}; // The kernel's struct sigaction, with SIG_DFL.
    syscall(__NR_rt_sigaction, number, defaultAction.data(), nullptr, KERNEL_MASK_SIZE);
}

void onCrash(int number, siginfo_t* info, void* data)
{
    // A crash in here ends the process, and so does a lock that the thread held.
    for (int each : SIGNALS)
        resetAction(each);
    resetAction(SIGALRM);
    alarm(MAX_SECONDS);

    const auto& context = static_cast<ucontext_t*>(data)->uc_mcontext;
#if defined(__aarch64__)
    uintptr_t address = context.pc;
    uintptr_t caller = context.regs[30];
    uintptr_t frame = context.regs[29];
#else
    auto address = static_cast<uintptr_t>(context.gregs[REG_RIP]);
    uintptr_t caller = 0;
    auto frame = static_cast<uintptr_t>(context.gregs[REG_RBP]);
#endif

    std::array<char, THREAD_NAME_SIZE + 1> thread = {};
    prctl(PR_GET_NAME, thread.data());
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access)
    log("Web process %d: signal %d, code %d, address %p, thread %s", getpid(), number, info->si_code, info->si_addr,
        thread.data());
    int count = 0;
    logFrame(count++, address);
    // The function at the top may not have a frame of its own yet, or never.
    if (caller)
        logFrame(count++, caller);
    while (count < MAX_FRAMES && frame && !(frame % sizeof(uintptr_t))) {
        std::array<uintptr_t, 2> record = {};
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
        memcpy(record.data(), reinterpret_cast<const void*>(frame), sizeof(record));
        if (!record[1])
            break;
        logFrame(count++, record[1]);
        if (record[0] <= frame || record[0] - frame > MAX_FRAME_DISTANCE)
            break;
        frame = record[0];
    }

    // What the processor raised comes again on return, and what a call sent has to be sent again.
    if (info->si_code <= 0) // NOLINT(cppcoreguidelines-pro-type-union-access)
        syscall(__NR_tgkill, getpid(), gettid(), number);
}

} // namespace

void CrashLog::start()
{
    struct sigaction action = {};
    action.sa_sigaction = onCrash; // NOLINT(cppcoreguidelines-pro-type-union-access)
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (int number : SIGNALS)
        sigaction(number, &action, nullptr);
}
