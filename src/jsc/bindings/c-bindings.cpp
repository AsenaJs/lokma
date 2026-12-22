// when we don't want to use @cInclude, we can just stick wrapper functions here
#include "root.h"
#include "OwnedFd.h"
#include <cstdio>
#include <cstdlib>

#if !OS(WINDOWS)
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
#else
#include <fcntl.h>
#include <windows.h>
#include <corecrt_io.h>
#include <atomic>
#include <new>
#endif // !OS(WINDOWS)
#if BUSE(HARDENED_MALLOC)
#include <bmalloc/MimallocDomains.h>
#endif

// Runs before Output and the Windows env block are initialized, so it uses the CRT.
extern "C" [[noreturn]] void bun_abort_missing_simd()
{
#if CPU(X86_64)
    fputs("error: this CPU is missing SSE4.2 support, which Bun requires.\n"
          "  If this is a VM, enable host CPU passthrough (e.g. -cpu host for QEMU/KVM).\n",
        stderr);
#else
    fputs("error: this CPU is missing SIMD support that Bun requires.\n", stderr);
#endif
    if (const char* forced = getenv("SIMDUTF_FORCE_IMPLEMENTATION")) {
        fprintf(stderr, "  note: SIMDUTF_FORCE_IMPLEMENTATION is set to \"%s\"\n", forced);
    }
    fflush(stderr);
    exit(134);
}

#if !OS(WINDOWS)
// Error condition is encoded as max int32_t.
// The only error in this function is ESRCH (no process found)
extern "C" int32_t get_process_priority(int32_t pid)
{
    errno = 0;
    int priority = getpriority(PRIO_PROCESS, pid);
    if (priority == -1 && errno != 0)
        return std::numeric_limits<int32_t>::max();
    return priority;
}

extern "C" int32_t set_process_priority(int32_t pid, int32_t priority)
{
    return setpriority(PRIO_PROCESS, pid, priority);
}

extern "C" bool is_executable_file(const char* path)
{
#if defined(O_EXEC) && !OS(LINUX)
    // musl defines O_EXEC as O_PATH, which opens any file.
    return !!Bun::OwnedFd { open(path, O_EXEC | O_CLOEXEC | O_NONBLOCK | O_NOCTTY, 0) };
#endif // defined(O_EXEC) && !OS(LINUX)

    struct stat st;
    if (stat(path, &st) != 0)
        return false;

    // regular file and user can execute
    return S_ISREG(st.st_mode) && (st.st_mode & S_IXUSR);
}
#endif

extern "C" ssize_t bun_sysconf__SC_CLK_TCK()
{
#ifdef __APPLE__
    return sysconf(_SC_CLK_TCK);
#else
    return 0;
#endif
}

#if !OS(WINDOWS)
// Host CPU count, ignoring sched_getaffinity and cgroup cpu.max (unlike WTF::numberOfProcessorCores).
// Used to size os.cpus() so it matches the native cpus() result count.
extern "C" int32_t bun_sysconf__SC_NPROCESSORS_ONLN()
{
    return sysconf(_SC_NPROCESSORS_ONLN);
}
#endif

#if OS(DARWIN) && BUN_DEBUG
#include <malloc/malloc.h>

extern "C" void dump_zone_malloc_stats()
{
    vm_address_t* zones;
    unsigned count;

    // Zero out the structures in case a zone is missing
    malloc_statistics_t stats;
    stats.blocks_in_use = 0;
    stats.size_in_use = 0;
    stats.max_size_in_use = 0;
    stats.size_allocated = 0;

    malloc_get_all_zones(mach_task_self(), 0, &zones, &count);
    for (unsigned i = 0; i < count; i++) {
        if (const char* name = malloc_get_zone_name(reinterpret_cast<malloc_zone_t*>(zones[i]))) {
            printf("%s:\n", name);
            malloc_zone_statistics(reinterpret_cast<malloc_zone_t*>(zones[i]), &stats);
            printf("  blocks_in_use:   %u\n", stats.blocks_in_use);
            printf("  size_in_use:     %zu\n", stats.size_in_use);
            printf("  max_size_in_use: %zu\n", stats.max_size_in_use);
            printf("  size_allocated:  %zu\n", stats.size_allocated);
            printf("\n");
        }
    }
}

#elif OS(DARWIN)

extern "C" void dump_zone_malloc_stats()
{
}

#endif

// Accurate per-process memory footprint, in bytes. Returns 0 when the platform has no accessor; the
// JS caller falls back to process.memoryUsage.rss().
//
// Darwin:  task_info(TASK_VM_INFO).phys_footprint — Activity Monitor's number;
//          counts dirty + compressed, NOT reusable.
// Linux:   /proc/self/smaps_rollup Pss: — proportional set size, attributes
//          shared pages by share count instead of fully to every mapper.
// Windows: GetProcessMemoryInfo PrivateUsage — commit charge for this process.
#if OS(DARWIN)
extern "C" int getRSS(size_t* rss);
extern "C" size_t Bun__memoryFootprint()
{
    size_t footprint = 0;
    if (getRSS(&footprint) != 0) return 0;
    return footprint;
}
#elif OS(LINUX)
extern "C" size_t Bun__memoryFootprint()
{
    // smaps_rollup (Linux ≥4.14) is one read instead of walking every VMA.
    int opened;
    do {
        opened = open("/proc/self/smaps_rollup", O_RDONLY | O_CLOEXEC);
    } while (opened == -1 && errno == EINTR);
    Bun::OwnedFd fd { opened };
    if (!fd) return 0;

    char buf[2048];
    ssize_t n;
    do {
        n = read(fd.get(), buf, sizeof(buf) - 1);
    } while (n == -1 && errno == EINTR);
    if (n <= 0) return 0;
    buf[n] = '\0';

    // Look for "\nPss: <n> kB". Anchor on the newline so "Pss_Anon:" /
    // "Pss_File:" / "SwapPss:" don't match.
    const char* p = strstr(buf, "\nPss:");
    if (!p) return 0;
    p += sizeof("\nPss:") - 1;
    while (*p == ' ' || *p == '\t')
        p++;
    size_t kb = static_cast<size_t>(strtoull(p, nullptr, 10));
    return kb * 1024;
}
#elif OS(WINDOWS)
#include <psapi.h>
extern "C" size_t Bun__memoryFootprint()
{
    PROCESS_MEMORY_COUNTERS_EX pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc)))
        return 0;
    return static_cast<size_t>(pmc.PrivateUsage);
}
#else
extern "C" size_t Bun__memoryFootprint()
{
    return 0;
}
#endif

#if OS(WINDOWS)
#define MS_PER_SEC 1000ULL // MS = milliseconds
#define US_PER_MS 1000ULL // US = microseconds
#define NS_PER_US 1000ULL // NS = nanoseconds

#define NS_PER_SEC (MS_PER_SEC * US_PER_MS * NS_PER_US)

extern "C" void clock_gettime_monotonic(int64_t* tv_sec, int64_t* tv_nsec)
{
    // C++11 thread-safe static init: Timespec::now() runs on multiple threads.
    // QueryPerformanceFrequency is documented to always succeed on Windows XP+.
    static const LARGE_INTEGER ticksPerSec = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();

    LARGE_INTEGER ticks;
    QueryPerformanceCounter(&ticks);

    *tv_sec = (int64_t)(ticks.QuadPart / ticksPerSec.QuadPart);
    *tv_nsec = (int64_t)(((ticks.QuadPart % ticksPerSec.QuadPart) * NS_PER_SEC) / ticksPerSec.QuadPart);
}

extern "C" void windows_enable_stdio_inheritance()
{
    HANDLE handle;

    handle = GetStdHandle(STD_INPUT_HANDLE);
    if (handle != NULL && handle != INVALID_HANDLE_VALUE)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 1);

    handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle != NULL && handle != INVALID_HANDLE_VALUE)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 1);

    handle = GetStdHandle(STD_ERROR_HANDLE);
    if (handle != NULL && handle != INVALID_HANDLE_VALUE)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 1);
}

#endif

#if OS(LINUX)

#include <linux/fs.h>
#include <sys/syscall.h>
#include <sys/uio.h>

static inline void make_pos_h_l(unsigned long* pos_h, unsigned long* pos_l,
    off_t offset)
{
#if __BITS_PER_LONG == 64
    *pos_l = offset;
    *pos_h = 0;
#else
    *pos_l = offset & 0xffffffff;
    *pos_h = ((uint64_t)offset) >> 32;
#endif
}
extern "C" ssize_t sys_preadv2(int fd, const struct iovec* iov, int iovcnt,
    off_t offset, unsigned int flags)
{
    return syscall(SYS_preadv2, fd, iov, iovcnt, offset, offset >> 32, RWF_NOWAIT);
}
extern "C" ssize_t sys_pwritev2(int fd, const struct iovec* iov, int iovcnt,
    off_t offset, unsigned int flags)
{
    unsigned long pos_l, pos_h;

    make_pos_h_l(&pos_h, &pos_l, offset);
    return syscall(__NR_pwritev2, fd, iov, iovcnt, pos_l, pos_h, flags);
}
#else
extern "C" ssize_t preadv2(int fd, const struct iovec* iov, int iovcnt,
    off_t offset, unsigned int flags)
{
    errno = ENOSYS;
    return -1;
}
extern "C" ssize_t pwritev2(int fd, const struct iovec* iov, int iovcnt,
    off_t offset, unsigned int flags)
{
    errno = ENOSYS;
    return -1;
}

#endif

#if !OS(WINDOWS)

static bool can_open_as_nonblocking_tty(int32_t fd)
{
    int result;
#if OS(LINUX) || OS(FREEBSD)
    int dummy = 0;

    result = ioctl(fd, TIOCGPTN, &dummy) != 0;
#elif OS(DARWIN)

    char dummy[256];

    result = ioctl(fd, TIOCPTYGNAME, &dummy) != 0;

#else

#error "TODO"

#endif

    return result;
}

extern "C" int32_t open_as_nonblocking_tty(int32_t fd, int32_t mode)
{
    if (!can_open_as_nonblocking_tty(fd)) {
        return -1;
    }

    char pathbuf[PATH_MAX + 1];
    if (ttyname_r(fd, pathbuf, sizeof(pathbuf)) != 0) {
        return -1;
    }

    return open(pathbuf, mode | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
}

#endif

#if !OS(WINDOWS)
extern "C" int Bun__callWithoutThreadSuspension(int (*function)(void*), void* context)
{
#if OS(LINUX) && !defined(LOKMA_QUICKJS)
    WTF::ThreadSuspendLocker suspendLocker;
#endif
    return function(context);
}
#endif

extern "C" [[ZIG_EXPORT(nothrow)]] size_t Bun__ramSize()
{
#if !defined(LOKMA_QUICKJS)
    // This value is cached internally.
    return WTF::ramSize();
#elif OS(WINDOWS)
    MEMORYSTATUSEX status;
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
#else
    long pages = sysconf(_SC_PHYS_PAGES);
    long pageSize = sysconf(_SC_PAGESIZE);
    return pages > 0 && pageSize > 0 ? static_cast<size_t>(pages) * static_cast<size_t>(pageSize) : 0;
#endif
}

#if defined(LOKMA_QUICKJS)
extern "C" void* Bun__FFI__replaceSignalFunction(void* function)
{
    return function;
}
#endif

extern "C" int ffi_vprintf(const char* fmt, va_list ap)
{
    int ret = vfprintf(stderr, fmt, ap);
    fflush(stderr);
    return ret;
}

extern "C" int ffi_vfprintf(FILE* stream, const char* fmt, va_list ap)
{
    int ret = vfprintf(stream, fmt, ap);
    fflush(stream);
    return ret;
}

extern "C" int ffi_printf(const char* __restrict fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vprintf(fmt, ap);
    va_end(ap);
    fflush(stdout);
    return r;
}

extern "C" int ffi_fprintf(FILE* stream, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stream, fmt, ap);
    va_end(ap);
    fflush(stream);
    return r;
}

extern "C" int ffi_scanf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vscanf(fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int ffi_fscanf(FILE* stream, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfscanf(stream, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" int ffi_vsscanf(const char* str, const char* fmt, va_list ap)
{
    va_list ap_copy;
    va_copy(ap_copy, ap);
    int result = vsscanf(str, fmt, ap_copy);
    va_end(ap_copy);
    return result;
}

extern "C" int ffi_sscanf(const char* str, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsscanf(str, fmt, ap);
    va_end(ap);
    return r;
}

extern "C" FILE* ffi_fopen(const char* path, const char* mode)
{
    return fopen(path, mode);
}

extern "C" int ffi_fclose(FILE* file)
{
    return fclose(file);
}

extern "C" int ffi_fgetc(FILE* file)
{
    return fgetc(file);
}

extern "C" int ffi_fputc(int c, FILE* file)
{
    return fputc(c, file);
}

extern "C" int ffi_ungetc(int c, FILE* file)
{
    return ungetc(c, file);
}

extern "C" int ffi_feof(FILE* file)
{
    return feof(file);
}

extern "C" int ffi_fseek(FILE* file, long offset, int whence)
{
    return fseek(file, offset, whence);
}

extern "C" long ffi_ftell(FILE* file)
{
    return ftell(file);
}

extern "C" int ffi_fflush(FILE* file)
{
    return fflush(file);
}

extern "C" int ffi_fileno(FILE* file)
{
    return fileno(file);
}

// Handle signals in bun.spawnSync.
// If we receive a signal, we want to forward the signal to the child process.
#if OS(LINUX) || OS(DARWIN) || OS(FREEBSD)
#include <signal.h>
#include <pthread.h>
#include <mutex>

// The handler below can run on any thread while the spawning thread stores the pid.
extern "C" std::atomic<int64_t> Bun__currentSyncPID { 0 }; // `AtomicI64` on the Rust side.
static_assert(std::atomic<int64_t>::is_always_lock_free);
static std::atomic<int> Bun__pendingSignalToSend { 0 };
static struct sigaction previous_actions[NSIG];
// Bun.openInEditor runs spawnSync on detached threads, so register and unregister can overlap.
static constinit std::mutex signalForwardingLock;
static int signalForwardingDepth = 0;

// npm's signal list minus SIGIOT/SIGPOLL (aliases of SIGABRT/SIGIO; listing both would overwrite previous_actions[N])
// and minus SIGSYS, which the kernel raises for the process's own syscall.
// https://github.com/npm/cli/blob/fefd509992a05c2dfddbe7bc46931c42f1da69d7/workspaces/arborist/lib/signals.js#L26-L57
#define FOR_EACH_POSIX_SIGNAL(M) \
    M(SIGABRT);                  \
    M(SIGALRM);                  \
    M(SIGHUP);                   \
    M(SIGINT);                   \
    M(SIGTERM);                  \
    M(SIGVTALRM);                \
    M(SIGXCPU);                  \
    M(SIGXFSZ);                  \
    M(SIGUSR2);                  \
    M(SIGTRAP);                  \
    M(SIGQUIT);                  \
    M(SIGIO);

#if OS(LINUX)
// SIGPWR is intentionally excluded: JSC uses it for GC thread suspend/resume
// (see wtf/posix/ThreadingPOSIX.cpp); overriding it here breaks GC.
#define FOR_EACH_LINUX_ONLY_SIGNAL(M) \
    M(SIGSTKFLT);

#endif

#if OS(DARWIN) || OS(FREEBSD)
#define FOR_EACH_SIGNAL(M) FOR_EACH_POSIX_SIGNAL(M)
#endif

#if OS(LINUX)
#define FOR_EACH_SIGNAL(M)   \
    FOR_EACH_POSIX_SIGNAL(M) \
    FOR_EACH_LINUX_ONLY_SIGNAL(M)
#endif

// The spawning thread stores the pid, then reads the pending signal. The handler stores the signal, then loads
// the pid. At least one of them sees the other's store, and the exchange ensures only one of them sends the signal.
extern "C" void Bun__sendPendingSignalIfNecessary()
{
    int sig = Bun__pendingSignalToSend.exchange(0);
    int64_t pid = Bun__currentSyncPID.load();
    if (sig == 0 || pid == 0)
        return;

    kill(pid, sig);
}

extern "C" void Bun__registerSignalsForForwarding()
{
    std::scoped_lock locker { signalForwardingLock };
    if (signalForwardingDepth++ != 0)
        return;

    Bun__pendingSignalToSend.store(0);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);
    // Not SA_RESETHAND: a nested runner sees the signal more than once and must not die on a repeat delivery.
    sa.sa_flags = 0;
    sa.sa_handler = [](int sig) {
        int64_t pid = Bun__currentSyncPID.load();
        if (pid == 0) {
            Bun__pendingSignalToSend.store(sig);
            pid = Bun__currentSyncPID.load();
            if (pid == 0 || Bun__pendingSignalToSend.exchange(0) == 0)
                return;
        }

        kill(pid, sig);
    };

#define REGISTER_SIGNAL(SIG)                                 \
    if (sigaction(SIG, &sa, &previous_actions[SIG]) == -1) { \
    }

    FOR_EACH_SIGNAL(REGISTER_SIGNAL)

#undef REGISTER_SIGNAL
}

extern "C" void Bun__unregisterSignalsForForwarding()
{
    Bun__currentSyncPID.store(0);

    std::scoped_lock locker { signalForwardingLock };
    if (--signalForwardingDepth != 0)
        return;

#define UNREGISTER_SIGNAL(SIG)                                \
    if (sigaction(SIG, &previous_actions[SIG], NULL) == -1) { \
    }

    FOR_EACH_SIGNAL(UNREGISTER_SIGNAL)
    memset(previous_actions, 0, sizeof(previous_actions));
#undef UNREGISTER_SIGNAL
}

#endif

#if OS(LINUX) || OS(DARWIN) || OS(FREEBSD)
#include <paths.h>

extern "C" const char* BUN_DEFAULT_PATH_FOR_SPAWN = _PATH_DEFPATH;
#elif OS(WINDOWS)
extern "C" const char* BUN_DEFAULT_PATH_FOR_SPAWN = "C:\\Windows\\System32;C:\\Windows;";
#else
extern "C" const char* BUN_DEFAULT_PATH_FOR_SPAWN = "/usr/bin:/bin";
#endif

#if OS(DARWIN)
#include <os/signpost.h>
#include "generated_perf_trace_events.h"

// The event names have to be compile-time constants.
// So we trick the compiler into thinking they are by using a macro.
extern "C" void Bun__signpost_emit(os_log_t log, os_signpost_type_t type, os_signpost_id_t spid, int trace_event_id)
{
#define EMIT_SIGNPOST(name, id)                                 \
    case id:                                                    \
        os_signpost_emit_with_type(log, type, spid, #name, ""); \
        break;

    switch (trace_event_id) {
        FOR_EACH_TRACE_EVENT(EMIT_SIGNPOST)
    default: {
        ASSERT_NOT_REACHED_WITH_MESSAGE("Invalid trace event id. Please run scripts/generate-perf-trace-events.sh to update the list of trace events.");
    }
    }
}

#undef EMIT_SIGNPOST
#undef FOR_EACH_TRACE_EVENT

#endif // OS(DARWIN) signpost code

#if OS(DARWIN) || defined(__linux__) || defined(__FreeBSD__)

#if OS(DARWIN)
// exe_format/macho.rs expands the __BUN segment in place at this alignment
// (the page size on Apple Silicon).
#define BLOB_HEADER_ALIGNMENT (16 * 1024)
#else
// ELF: the section holds only this 8-byte header; exe_format/elf.rs places the
// --compile payload at a page-aligned vaddr itself. A larger alignment raises
// the RW PT_LOAD's p_align past the page size, which makes it overlap the
// previous segment under strict-p_align loaders like UPX's stub (#40752).
#define BLOB_HEADER_ALIGNMENT 8
#endif

extern "C" {
struct BlobHeader {
    uint64_t size; // 64-bit to ensure data[] starts at 8-byte aligned offset (required for bytecode cache)
    uint8_t data[];
} __attribute__((aligned(BLOB_HEADER_ALIGNMENT)));
}

#if OS(DARWIN)

#include <mach-o/getsect.h>
#include <mach-o/ldsyms.h>

extern "C" BlobHeader __attribute__((section("__BUN,__bun"))) BUN_COMPILED = { 0, 0 };

// A payload with compiled code is three sections, one behind the other: the pages that hold the code are executable,
// the data in front of them and behind them is not.
static unsigned long sizeOfPayloadSections()
{
    static constexpr struct {
        const char* segment;
        const char* section;
    } parts[] = { { "__BUN", "__bun_data" }, { "__BUN_CODE", "__bun_code" }, { "__BUN_DATA", "__bun_data" } };

    unsigned long totalSize = 0;
    if (getsectiondata(&_mh_execute_header, "__BUN", "__bun", &totalSize)) return totalSize;

    totalSize = 0;
    const uint8_t* end = nullptr;
    for (const auto& part : parts) {
        unsigned long size = 0;
        const uint8_t* start = getsectiondata(&_mh_execute_header, part.segment, part.section, &size);
        if (!start || (end && start != end)) break;
        end = start + size;
        totalSize += size;
    }
    return totalSize;
}

extern "C" uint64_t* Bun__getStandaloneModuleGraphMachoLength()
{
    // A corrupt file can claim any length, so check it against the section size from the load command.
    unsigned long sectionSize = sizeOfPayloadSections();
    if (sectionSize < sizeof(uint64_t)) return nullptr;
    if (BUN_COMPILED.size > sectionSize - sizeof(uint64_t)) return nullptr;
    return &BUN_COMPILED.size;
}

#else // __linux__ / __FreeBSD__ — both ELF, same .bun section approach

extern "C" BlobHeader __attribute__((section(".bun"), aligned(BLOB_HEADER_ALIGNMENT), used)) BUN_COMPILED = { 0 };

extern "C" uint64_t* Bun__getStandaloneModuleGraphELFVaddr()
{
    return &BUN_COMPILED.size;
}

#endif // OS(DARWIN) / __linux__

#elif defined(_WIN32)
// Windows PE section handling
#include <windows.h>
#include <winnt.h>

static uint64_t* pe_section_size = nullptr;
static uint8_t* pe_section_data = nullptr;

static bool hasName(const IMAGE_SECTION_HEADER& section, const char (&name)[9])
{
    return memcmp(section.Name, name, 8) == 0;
}

// Helper function to find and map the .bun section
static bool initializePESection()
{
    if (pe_section_size != nullptr) return true;

    HMODULE hModule = GetModuleHandleA(NULL);
    if (!hModule) return false;

    PIMAGE_DOS_HEADER dosHeader = (PIMAGE_DOS_HEADER)hModule;
    if (dosHeader->e_magic != IMAGE_DOS_SIGNATURE) return false;

    PIMAGE_NT_HEADERS ntHeaders = (PIMAGE_NT_HEADERS)((BYTE*)hModule + dosHeader->e_lfanew);
    if (ntHeaders->Signature != IMAGE_NT_SIGNATURE) return false;

    PIMAGE_SECTION_HEADER sectionHeader = IMAGE_FIRST_SECTION(ntHeaders);

    const PIMAGE_SECTION_HEADER endOfSections = sectionHeader + ntHeaders->FileHeader.NumberOfSections;

    for (; sectionHeader != endOfSections; sectionHeader++) {
        if (hasName(*sectionHeader, ".bun\0\0\0\0") || hasName(*sectionHeader, ".bundata")) {
            // Found the .bun section
            // Section format: 8 bytes size (uint64_t) + data
            // A corrupt file can claim any length, but only VirtualSize bytes are mapped.
            uint64_t sectionSize = sectionHeader->Misc.VirtualSize;
            // A payload with compiled code goes on in the sections behind it: the pages that hold the code are executable,
            // the data in front of them and behind them is not.
            for (PIMAGE_SECTION_HEADER next = sectionHeader + 1; next != endOfSections; next++) {
                if (!hasName(*next, ".buncode") && !hasName(*next, ".bundata")) break;
                if (next->VirtualAddress != sectionHeader->VirtualAddress + sectionSize) break;
                sectionSize += next->Misc.VirtualSize;
            }
            if (sectionSize < sizeof(uint64_t)) return false;

            BYTE* sectionData = (BYTE*)hModule + sectionHeader->VirtualAddress;
            uint64_t embeddedLength;
            memcpy(&embeddedLength, sectionData, sizeof(embeddedLength));
            if (embeddedLength > sectionSize - sizeof(uint64_t)) return false;

            pe_section_size = (uint64_t*)sectionData;
            pe_section_data = sectionData + sizeof(uint64_t); // Skip size (8)
            return true;
        }
    }

    return false;
}

extern "C" uint64_t Bun__getStandaloneModuleGraphPELength()
{
    if (!initializePESection()) return 0;
    return pe_section_size ? *pe_section_size : 0;
}

extern "C" uint8_t* Bun__getStandaloneModuleGraphPEData()
{
    if (!initializePESection()) return nullptr;
    return pe_section_data;
}

#endif

#if BUSE(HARDENED_MALLOC) && !ASAN_ENABLED

// For C and C++ that has no allocator of WTF's (us_malloc_bytes). mi_free() frees them.
extern "C" void* Bun__allocateBytes(size_t size)
{
    return bmalloc::MimallocDomains::tryMalloc(bmalloc::MimallocHeap::PrimitiveBytes, size);
}

extern "C" void* Bun__reallocateBytes(void* block, size_t size)
{
    return bmalloc::MimallocDomains::tryRealloc(bmalloc::MimallocHeap::PrimitiveBytes, block, size);
}

#endif
