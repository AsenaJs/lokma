#include "root.h"
#include "OwnedFd.h"
#include <cstdio>
#include <cstdlib>

#if !OS(WINDOWS)
#if !defined(LOKMA_QUICKJS)
#include <wtf/Threading.h>
#include <wtf/WTFConfig.h>
#endif
#include <sys/resource.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <pthread.h>
#include <termios.h>
#include <sys/ioctl.h>
#if OS(DARWIN)
#include <mach-o/loader.h>
#endif
#if defined(BUN_SAFE_STACK)
#include <climits>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#if ENABLE(AOT_GUARDED_PAGES)
#include <wtf/WTFConfig.h>
#endif
#endif
#else
#include <fcntl.h>
#include <windows.h>
#include <corecrt_io.h>
#include <atomic>
#include <new>
#if !defined(LOKMA_QUICKJS)
#include <wtf/Threading.h>
#endif
#endif // !OS(WINDOWS)
#if BUSE(HARDENED_MALLOC)
#include <bmalloc/MimallocDomains.h>
#endif

#if OS(LINUX) || OS(FREEBSD)

#include <sys/syscall.h>

#ifndef CLOSE_RANGE_CLOEXEC
#define CLOSE_RANGE_CLOEXEC (1U << 2)
#endif

#if OS(LINUX)
#ifndef __NR_close_range
// True for architectures we support:
// - arch/arm64/include/asm/unistd32.h
// - include/uapi/asm-generic/unistd.h
// Not true for:
// - DEC Alpha AXP (Alpha architecture)
#define __NR_close_range 436
#endif

// close_range is glibc > 2.33, which is very new
extern "C" ssize_t bun_close_range(unsigned int start, unsigned int end, unsigned int flags)
{
    return syscall(__NR_close_range, start, end, flags);
}

#if CPU(X86_64) || CPU(ARM64)
#include <atomic>
#include <ucontext.h>

#ifndef SYS_SECCOMP
#define SYS_SECCOMP 1
#endif

extern "C" void Bun__onPosixSignal(int signalNumber);

static std::atomic<bool> forwardSIGSYSToJS { false };

// A SECCOMP_RET_TRAP policy (Android) reports a blocked syscall with SIGSYS instead of an
// errno. Turn it into the ENOSYS return that the callers (close_range, pidfd_open, ...) handle.
static void onSIGSYS(int sig, siginfo_t* info, void* context)
{
    if (info->si_code == SYS_SECCOMP && context) {
        ucontext_t* uc = static_cast<ucontext_t*>(context);
#if CPU(X86_64)
        uc->uc_mcontext.gregs[REG_RAX] = -ENOSYS;
#else
        uc->uc_mcontext.regs[0] = static_cast<unsigned long long>(-ENOSYS);
#endif
        return;
    }

    // Otherwise it was sent with kill(2).
    if (forwardSIGSYSToJS.load(std::memory_order_relaxed)) {
        Bun__onPosixSignal(sig);
        return;
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static void installSIGSYSHandler()
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = onSIGSYS;
    // SA_RESTART matches installForwardSignalHandler, for a SIGSYS sent with kill(2).
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSYS, &sa, nullptr);
}

// BunProcess.cpp routes process.on("SIGSYS") through onSIGSYS instead of replacing it.
// Returns false on targets without onSIGSYS, where the caller installs its own handler.
extern "C" bool Bun__forwardSIGSYSToJS(bool enabled)
{
    forwardSIGSYSToJS.store(enabled, std::memory_order_relaxed);
    if (enabled)
        installSIGSYSHandler();
    return true;
}
#else
static void installSIGSYSHandler()
{
}

extern "C" bool Bun__forwardSIGSYSToJS(bool)
{
    return false;
}
#endif // CPU(X86_64) || CPU(ARM64)
#else // OS(FREEBSD)
// FreeBSD 12.2+ libc has close_range; 14.0+ supports CLOSE_RANGE_CLOEXEC
// (same value 1<<2 as Linux). Passing flags through means execveZ-failure
// recovery keeps fds open (CLOEXEC) instead of closing them outright.
extern "C" ssize_t bun_close_range(unsigned int start, unsigned int end, unsigned int flags)
{
    return close_range(start, end, flags);
}
#endif

#endif // OS(LINUX) || OS(FREEBSD)

#if !OS(WINDOWS)

static void unset_cloexec(int fd)
{
    int flags = fcntl(fd, F_GETFD, 0);
    if (flags == -1) {
        return;
    }
    flags &= ~FD_CLOEXEC;
    fcntl(fd, F_SETFD, flags);
}

#if OS(LINUX)
#include <dirent.h>
#include <vector>

static std::vector<int>& inheritedFileDescriptors()
{
    static std::vector<int>& descriptors = *new std::vector<int>;
    return descriptors;
}

extern "C" void bun_remember_inherited_file_descriptors()
{
    std::unique_ptr<DIR, decltype([](DIR* directory) { closedir(directory); })> directory { opendir("/proc/self/fd") };
    if (!directory)
        return;
    while (struct dirent* entry = readdir(directory.get())) {
        char* end = nullptr;
        long fd = strtol(entry->d_name, &end, 10);
        if (end != entry->d_name && *end == '\0' && fd >= 3 && fd <= INT_MAX && fd != dirfd(directory.get()))
            inheritedFileDescriptors().push_back(static_cast<int>(fd));
    }
}
#endif

extern "C" void Bun__willRestartProcess();

extern "C" void on_before_reload_process_posix([[maybe_unused]] bool closeInheritedFileDescriptors)
{
    unset_cloexec(STDIN_FILENO);
    unset_cloexec(STDOUT_FILENO);
    unset_cloexec(STDERR_FILENO);

#if OS(LINUX) || OS(FREEBSD)
    // close all file descriptors except stdin, stdout, stderr and possibly IPC.
    // if you're passing additional file descriptors to Bun, you're probably not passing more than 8.
    // If this fails, it's ultimately okay, we're just trying our best to avoid leaking file descriptors.
    if (closeInheritedFileDescriptors)
        bun_close_range(3, ~0U, CLOSE_RANGE_CLOEXEC);
#endif
#if OS(LINUX)
    if (!closeInheritedFileDescriptors) {
        for (int fd : inheritedFileDescriptors())
            unset_cloexec(fd);
    }
#endif

    // Preserve the IPC channel to the parent across the execve: NODE_CHANNEL_FD survives in
    // environ and the reloaded image re-attaches to it; CLOEXEC'd, the parent stops receiving
    // 'message' events after the first reload.
    if (const char* s = getenv("NODE_CHANNEL_FD")) {
        char* end = nullptr;
        long fd = strtol(s, &end, 10);
        if (end != s && *end == '\0' && fd >= 3 && fd <= INT_MAX)
            unset_cloexec(static_cast<int>(fd));
    }

    // Reset caught dispositions so a SIGTERM arriving between here and execve isn't queued-then-
    // lost. Inherited SIG_IGN is left alone. SIGSEGV/SIGBUS/SIGSYS/RT/sigThreadSuspendResume are left
    // for execve to reset atomically — resetting them here races JSC's sampler/GC threads fatally.
    struct sigaction sa {};
    sa.sa_handler = SIG_DFL;
    sigemptyset(&sa.sa_mask);
    for (int s = 1; s < NSIG; s++) {
        if (s == SIGKILL || s == SIGSTOP || s == SIGSEGV || s == SIGBUS)
            continue;
#if OS(LINUX)
        if (s == SIGSYS)
            continue;
#if !defined(LOKMA_QUICKJS)
        if (s == g_wtfConfig.sigThreadSuspendResume)
            continue;
#endif
#endif
#ifdef SIGRTMIN
        if (s >= SIGRTMIN)
            break;
#endif
        struct sigaction old {};
        if (sigaction(s, nullptr, &old) != 0)
            continue;
        if (old.sa_handler == SIG_IGN || old.sa_handler == SIG_DFL)
            continue;
        sigaction(s, &sa, nullptr);
    }

    sigset_t signal_set;
    sigemptyset(&signal_set);
    sigprocmask(SIG_SETMASK, &signal_set, nullptr);

    Bun__willRestartProcess();
}

#if OS(LINUX)
// Linked in with -Wl,--wrap=execve -Wl,--wrap=pthread_create (scripts/build/flags.ts).
// While a thread is inside execve(2), until de_thread() has killed the other threads or the
// exec has failed, the kernel fails every clone(CLONE_FS) in the process with EAGAIN
// (fs/exec.c check_unsafe_exec, kernel/fork.c copy_fs). WTF::Thread::create aborts on a
// failed pthread_create, which killed --watch reloads. A pthread_create EAGAIN that overlaps
// an exec of this process is retried instead. `execve_generation` counts execs ever started
// so one that began and ended inside a single pthread_create is still seen; it is bumped
// after `threads_in_execve` and read before it.
static std::atomic<int> threads_in_execve { 0 };
static std::atomic<unsigned> execve_generation { 0 };
// The clone(CLONE_VM) child of posix_spawn_bun execs in this address space and never returns
// to undo a count, so only the pid recorded in bun_initialize_process counts its execs.
static pid_t execve_counting_pid = 0;

extern "C" int __real_execve(const char*, char* const[], char* const[]);
extern "C" bool CrashHandler__isReloadingProcess();
extern "C" int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);

// The addresses that this file draws lie above.
[[maybe_unused]] constexpr uintptr_t lowestRandomAddress =
#if BUSE(HARDENED_MALLOC)
    74ull << 40; // the allocator places its arenas between 48 TB and 74 TB (on arm64: 38 TB and 64 TB). Nothing of Bun or WebKit maps there: a convention that this code keeps, which the kernel does not enforce.
#else
    64ull << 30;
#endif

#if defined(BUN_SAFE_STACK)
extern "C" __attribute__((visibility("default"))) thread_local void* __safestack_unsafe_stack_ptr = nullptr;

namespace {

constexpr size_t unsafeStackGuardSize = 256 * 1024;
constexpr size_t unsafeStackDefaultSize = 8 * 1024 * 1024;
constexpr size_t unsafeStackPageSize = 4096;

struct UnsafeStack {
    void* mapping;
    size_t mappingSize;
    void* (*routine)(void*);
    void* argument;
    pid_t process;
    pid_t thread;
    int destructorRoundsLeft;
    UnsafeStack* next;
};

pthread_key_t unsafeStackKey;
pthread_mutex_t retiredUnsafeStacksLock = PTHREAD_MUTEX_INITIALIZER;
UnsafeStack* retiredUnsafeStacks = nullptr;

#if ENABLE(AOT_GUARDED_PAGES)
// What the system places by itself shares one random base: an address of an array on this stack would give away the stack with the return addresses and the C library.
// Runs before the C library's own initializers too: it asks the kernel itself for the random number.
void* mapAtRandomAddress(size_t mappingSize)
{
    constexpr uintptr_t highestRandomAddress = 124ull << 40;
    constexpr unsigned maxDraws = 16;
    if (WTF::isAddressRandomizationDisabled())
        return MAP_FAILED;
    uintptr_t numberOfSlots = (highestRandomAddress - lowestRandomAddress - mappingSize) / unsafeStackPageSize;
    for (unsigned draw = 0; draw < maxDraws; ++draw) {
        uint64_t random;
        if (syscall(SYS_getrandom, &random, sizeof(random), 0) != sizeof(random))
            break;
        void* requestedAddress = reinterpret_cast<void*>(lowestRandomAddress + random % numberOfSlots * unsafeStackPageSize);
        void* mapping = mmap(requestedAddress, mappingSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (mapping == MAP_FAILED || mapping == requestedAddress)
            return mapping;
        munmap(mapping, mappingSize);
    }
    return MAP_FAILED;
}
#endif

void* mapUnsafeStack(size_t size, size_t& mappingSize)
{
    size = (size + unsafeStackPageSize - 1) & ~(unsafeStackPageSize - 1);
    mappingSize = size + 2 * unsafeStackGuardSize;
    void* mapping = MAP_FAILED;
#if ENABLE(AOT_GUARDED_PAGES)
    mapping = mapAtRandomAddress(mappingSize);
#endif
    if (mapping == MAP_FAILED)
        mapping = mmap(nullptr, mappingSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mapping == MAP_FAILED)
        return nullptr;
    if (mprotect(static_cast<char*>(mapping) + unsafeStackGuardSize, size, PROT_READ | PROT_WRITE)) {
        munmap(mapping, mappingSize);
        return nullptr;
    }
    return mapping;
}

void* topOfUnsafeStack(void* mapping, size_t mappingSize)
{
    return static_cast<char*>(mapping) + mappingSize - unsafeStackGuardSize;
}

void releaseUnsafeStack(UnsafeStack* stack)
{
    munmap(stack->mapping, stack->mappingSize);
    free(stack);
}

bool threadIsGone(const UnsafeStack* stack)
{
    return stack->process != getpid() || (syscall(SYS_tgkill, stack->process, stack->thread, 0) == -1 && errno == ESRCH);
}

void retireUnsafeStack(void* value)
{
    auto* stack = static_cast<UnsafeStack*>(value);
    if (--stack->destructorRoundsLeft > 0) {
        pthread_setspecific(unsafeStackKey, stack);
        return;
    }
    pthread_mutex_lock(&retiredUnsafeStacksLock);
    UnsafeStack** link = &retiredUnsafeStacks;
    while (UnsafeStack* each = *link) {
        if (threadIsGone(each)) {
            *link = each->next;
            releaseUnsafeStack(each);
        } else
            link = &each->next;
    }
    stack->next = retiredUnsafeStacks;
    retiredUnsafeStacks = stack;
    pthread_mutex_unlock(&retiredUnsafeStacksLock);
}

void* startWithUnsafeStack(void* value)
{
    auto* stack = static_cast<UnsafeStack*>(value);
    stack->process = getpid();
    stack->thread = static_cast<pid_t>(syscall(SYS_gettid));
    __safestack_unsafe_stack_ptr = topOfUnsafeStack(stack->mapping, stack->mappingSize);
    pthread_setspecific(unsafeStackKey, stack);
    return stack->routine(stack->argument);
}

UnsafeStack* makeUnsafeStack(const pthread_attr_t* attributes, void* (*routine)(void*), void* argument)
{
    size_t size = 0;
    pthread_attr_t defaults;
    if (attributes)
        pthread_attr_getstacksize(attributes, &size);
    else if (!pthread_attr_init(&defaults)) {
        pthread_attr_getstacksize(&defaults, &size);
        pthread_attr_destroy(&defaults);
    }
    auto* stack = static_cast<UnsafeStack*>(malloc(sizeof(UnsafeStack)));
    if (!stack)
        return nullptr;
    *stack = { nullptr, 0, routine, argument, 0, 0, PTHREAD_DESTRUCTOR_ITERATIONS, nullptr };
    stack->mapping = mapUnsafeStack(size ? size : unsafeStackDefaultSize, stack->mappingSize);
    if (!stack->mapping) {
        free(stack);
        return nullptr;
    }
    return stack;
}

// Runs before the C library's own initializers: it formats nothing.
[[noreturn]] void abortBecauseOf(const char* call, int error)
{
    char digits[12];
    char* first = digits + sizeof(digits);
    for (unsigned rest = static_cast<unsigned>(error); first == digits + sizeof(digits) || rest; rest /= 10)
        *--first = static_cast<char>('0' + rest % 10);
    const struct iovec sentence[] = {
        { const_cast<char*>("error: the main thread got no second stack: "), 44 },
        { const_cast<char*>(call), strlen(call) },
        { const_cast<char*>(" failed with errno "), 19 },
        { first, static_cast<size_t>(digits + sizeof(digits) - first) },
        { const_cast<char*>("\n"), 1 },
    };
    [[maybe_unused]] ssize_t written = writev(STDERR_FILENO, sentence, 5);
    abort();
}

void giveMainThreadItsUnsafeStack()
{
    struct rlimit limit;
    size_t size = !getrlimit(RLIMIT_STACK, &limit) && limit.rlim_cur != RLIM_INFINITY ? limit.rlim_cur : unsafeStackDefaultSize;
    size_t mappingSize;
    void* mapping = mapUnsafeStack(size, mappingSize);
    if (!mapping)
        abortBecauseOf("mmap or mprotect", errno);
    if (int error = pthread_key_create(&unsafeStackKey, retireUnsafeStack))
        abortBecauseOf("pthread_key_create", error);
    __safestack_unsafe_stack_ptr = topOfUnsafeStack(mapping, mappingSize);
}

__attribute__((section(".preinit_array"), used)) void (*unsafeStackInitializer)() = giveMainThreadItsUnsafeStack;

} // namespace
#endif

extern "C" int __wrap_execve(const char* path, char* const argv[], char* const envp[])
{
    if (getpid() != execve_counting_pid)
        return __real_execve(path, argv, envp);
    // execve keeps a signal that is pending on this thread and resets its handler, so a suspend or
    // resume signal sent now would kill the new image. Senders hold this lock. A thread that
    // crashed may already hold it, and it is not recursive.
#if !defined(LOKMA_QUICKJS)
    std::optional<WTF::ThreadSuspendLocker> suspendLocker;
    if (!CrashHandler__isReloadingProcess())
        suspendLocker.emplace();
#endif
    threads_in_execve.fetch_add(1, std::memory_order_seq_cst);
    execve_generation.fetch_add(1, std::memory_order_seq_cst);
    int rc = __real_execve(path, argv, envp);
    // Only reached when execve failed and the old image keeps running.
    threads_in_execve.fetch_sub(1, std::memory_order_seq_cst);
    return rc;
}

// The attempt bound keeps a real limit, hit while an exec never completes, from looping forever.
static int createThreadUnlessExecIsInFlight(pthread_t* thread, const pthread_attr_t* attr, void* (*start_routine)(void*), void* arg)
{
    for (int attempt = 0;; attempt++) {
        unsigned generation = execve_generation.load(std::memory_order_seq_cst);
        bool execInFlight = threads_in_execve.load(std::memory_order_seq_cst) > 0;
        int rc = __real_pthread_create(thread, attr, start_routine, arg);
        if (rc != EAGAIN || attempt >= 1000)
            return rc;
        if (!execInFlight && threads_in_execve.load(std::memory_order_seq_cst) == 0
            && execve_generation.load(std::memory_order_seq_cst) == generation) {
            // No exec overlapped this attempt: a real limit.
            return rc;
        }
        usleep(1000);
    }
}

extern "C" int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attr, void* (*start_routine)(void*), void* arg)
{
#if defined(BUN_SAFE_STACK)
    UnsafeStack* stack = makeUnsafeStack(attr, start_routine, arg);
    if (!stack)
        return EAGAIN;
    int rc = createThreadUnlessExecIsInFlight(thread, attr, startWithUnsafeStack, stack);
    if (rc)
        releaseUnsafeStack(stack);
    return rc;
#else
    return createThreadUnlessExecIsInFlight(thread, attr, start_routine, arg);
#endif
}
#endif // OS(LINUX)

#endif // !OS(WINDOWS)

extern "C" void Bun__onExit();
extern "C" int32_t bun_stdio_tty[3];
#if !OS(WINDOWS)
static termios termios_to_restore_later[3];
// Whether Bun itself has modified the termios of each stdio fd during this
// process's lifetime (e.g. via process.stdin.setRawMode). Used to decide
// whether the exit-time termios restore should fire when Bun is acting as a
// pipeline producer (stdout is a pipe). See #29592 — writing our startup
// snapshot back to a shared /dev/pts device clobbers raw mode set on the
// same device by a downstream consumer (less, fzf, fx, ...).
//
// `volatile sig_atomic_t` because bun_restore_stdio() reads this from signal
// context (onExitSignal, SIGINT/SIGTERM) while Bun__ttySetMode() writes it
// from normal execution; sig_atomic_t is the only integral type POSIX
// guarantees can be accessed atomically across that boundary.
extern "C" volatile sig_atomic_t bun_stdio_modified[3] = { 0, 0, 0 };

extern "C" void bun_restore_stdio()
{
    // Only suppress the restore when Bun is a pipeline producer (stdout is a
    // pipe, not a TTY) and it didn't touch termios itself. That's the #29592
    // case — a downstream consumer on the same /dev/pts/* device has already
    // taken over termios and writing our startup snapshot back clobbers it.
    //
    // For the interactive-wrapper case (stdout IS a TTY, e.g. `bun run vim`
    // where the child put the terminal into raw mode and then crashed), we
    // keep the unconditional restore so the shell prompt comes back cooked.
    // Same for the crash-handler, --watch reload, and signal-death paths in
    // run_command / bunx / lifecycle_script_runner — those are all cases
    // where Bun is the foreground session owner and the startup snapshot is
    // the state the user expects back.
    const bool pipeline_producer = bun_stdio_tty[1] == 0;

    // restore stdio
    for (int32_t fd = 0; fd < 3; fd++) {
        if (!bun_stdio_tty[fd])
            continue;
        if (pipeline_producer && !bun_stdio_modified[fd])
            continue;

        sigset_t sa;
        int err;

        // We might be a background job that doesn't own the TTY so block SIGTTOU
        // before making the tcsetattr() call, otherwise that signal suspends us.
        sigemptyset(&sa);
        sigaddset(&sa, SIGTTOU);

        pthread_sigmask(SIG_BLOCK, &sa, nullptr);
        do
            err = tcsetattr(fd, TCSANOW, &termios_to_restore_later[fd]);
        while (err == -1 && errno == EINTR);
        pthread_sigmask(SIG_UNBLOCK, &sa, nullptr);
    }
}

// Implemented by bun_core::Global::raise_default_action.
extern "C" [[noreturn]] void Bun__raiseDefaultAction(int sig);

extern "C" void onExitSignal(int sig)
{
    bun_restore_stdio();
    Bun__raiseDefaultAction(sig);
}
#endif

#if OS(WINDOWS)
extern "C" void Bun__installConsoleControlHandler();

// Held, never released, across ExitProcess: a WTF suspender it kills between
// SuspendThread and ResumeThread of this thread would leave it suspended forever.
extern "C" void Bun__lockThreadSuspensionForExit()
{
    static std::atomic<DWORD> owner { 0 };
    DWORD self = GetCurrentThreadId();
    DWORD expected = 0;
    if (!owner.compare_exchange_strong(expected, self, std::memory_order_acq_rel)) {
        // Re-entered on the thread that already holds the lock.
        if (expected == self)
            return;
        // Another thread's exit holds it and is about to terminate this thread.
        for (;;)
            SleepEx(INFINITE, FALSE);
    }
#if !defined(LOKMA_QUICKJS)
    alignas(WTF::ThreadSuspendLocker) static unsigned char storage[sizeof(WTF::ThreadSuspendLocker)];
    new (storage) WTF::ThreadSuspendLocker();
#endif
}
#endif

#if !defined(LOKMA_QUICKJS)
// For tests. Never released.
extern "C" void Bun__lockThreadSuspensionForTesting()
{
    new WTF::ThreadSuspendLocker();
}
#endif

extern "C" int32_t bun_is_stdio_null[3] = { 0, 0, 0 };

#if OS(DARWIN)
extern "C" int __cxa_atexit(void (*)(void*), void*, void*);
extern "C" struct mach_header __dso_handle;
#endif

#if OS(LINUX) || OS(DARWIN) || OS(FREEBSD)
static NEVER_INLINE void openDevNullIfStdioIsClosed(int fd)
{
    // Don't use isatty() here. It also fails with EBADF on an open O_PATH descriptor.
    if (fcntl(fd, F_GETFD) != -1 || errno != EBADF)
        return;

    bun_is_stdio_null[fd] = 1;
    int devNullFd;
    do {
        devNullFd = open("/dev/null", O_RDWR | O_CLOEXEC, 0);
    } while (devNullFd < 0 && errno == EINTR);

    // Every lower fd is open, so open() must return `fd`.
    if (devNullFd != fd) [[unlikely]]
        abort();
}
#endif

#if BUSE(HARDENED_MALLOC)
// bun_global_allocator defines the first and WebKit's library (MimallocDomains.cpp) the second, which refers to the other two as well: a build with one of the three switched off does not link.
extern "C" const uint8_t Bun__rustSortsIntoDomains;
extern "C" const uint8_t Bun__webkitSortsIntoDomains;
extern "C" const uint8_t Bun__bindingsSortIntoDomains;
const uint8_t Bun__bindingsSortIntoDomains = 1;
#endif

extern "C" void bun_initialize_process()
{
#if OS(DARWIN) && !defined(LOKMA_QUICKJS)
    if (JSC::Bun__removableFeatureState.isTrimmed || JSC::Bun__removableFeatureState.removedRangeCount) [[unlikely]]
        Bun__prepareTrimmedExecutable();
#endif

    // Disable printf() buffering. We buffer it ourselves.
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);

#if OS(LINUX)
    // A seccomp policy may trap bun_close_range.
    installSIGSYSHandler();

    // Prevent leaking inherited file descriptors on Linux
    // This is less of an issue for macOS due to posix_spawn
    // This is best effort, not all linux kernels support close_range or CLOSE_RANGE_CLOEXEC
    // To avoid breaking --watch, we skip stdin, stdout, stderr and IPC.
    bun_close_range(4, ~0U, CLOSE_RANGE_CLOEXEC);

    execve_counting_pid = getpid();
#if BUSE(HARDENED_MALLOC)
    asm volatile("" ::"r"(&Bun__rustSortsIntoDomains), "r"(&Bun__webkitSortsIntoDomains));
    if (bmalloc::MimallocDomains::endOfWindows() > lowestRandomAddress) [[unlikely]] {
        static constexpr char lastWords[] = "error: the allocator places its arenas where Bun draws addresses at random.\n";
        (void)write(STDERR_FILENO, lastWords, sizeof(lastWords) - 1);
        abort();
    }
#endif
#endif

#if OS(LINUX) || OS(DARWIN) || OS(FREEBSD)

    bool anyTTYs = false;

    for (int fd = 0; fd < 3; fd++) {
        int result = isatty(fd);
        if (result == 0) {
            if (errno == EBADF) [[unlikely]] {
                openDevNullIfStdioIsClosed(fd);
            }
        } else {
            bun_stdio_tty[fd] = 1;
            int err = 0;

            do {
                err = tcgetattr(fd, &termios_to_restore_later[fd]);
            } while (err == -1 && errno == EINTR);

            if (err == 0) [[likely]] {
                anyTTYs = true;
            }
        }
    }

    // Restore TTY state on exit
    if (anyTTYs) {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sigemptyset(&sa.sa_mask);

        sa.sa_flags = SA_RESETHAND;
        sa.sa_handler = onExitSignal;

        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGINT, &sa, nullptr);
    }
#elif OS(WINDOWS)
    for (int fd = 0; fd <= 2; ++fd) {
        auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
        if (handle == INVALID_HANDLE_VALUE || GetFileType(handle) == FILE_TYPE_UNKNOWN) {
            // Ignore _close result. If it fails or not depends on used Windows
            // version. We will just check _open result.
            _close(fd);
            bun_is_stdio_null[fd] = 1;
            int nullFd = _open("nul", O_RDWR);
            RELEASE_ASSERT(nullFd == fd);
            constexpr DWORD standardHandles[] = { STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE };
            SetStdHandle(standardHandles[fd], reinterpret_cast<HANDLE>(_get_osfhandle(fd)));
        }
    }

    Bun__installConsoleControlHandler();
#endif

#if OS(DARWIN)
    // atexit() on macOS dladdr()s the handler, a linear walk of this executable's
    // symbol table (~0.5ms with symbols). __cxa_atexit lands on the same LIFO
    // list without the lookup, as the compiler does for static destructors.
    __cxa_atexit([](void*) { Bun__onExit(); }, nullptr, &__dso_handle);
#elif ASAN_ENABLED
    atexit(Bun__onExit);
#elif !OS(WINDOWS)
    at_quick_exit(Bun__onExit);
#endif
}
