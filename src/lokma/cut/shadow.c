/// Says which parts of a runtime a program needs that a cut would leave out, while the program runs as always.
///
///     clang -O2 -shared -fPIC -o shadow.so shadow.c
///     LD_PRELOAD=./shadow.so LOKMA_SHADOW=<list> LOKMA_SHADOW_OUT=<report> <runtime> ...
///
/// `LOKMA_CUT=words=<words> lokma build --compile --sealed` writes the words of the program, and
/// `shadow list <runtime> <words> <list>` (`examples/shadow.rs`) makes the list from them, both with the same runtime. Every
/// function in the list gets a breakpoint. When one is called, the return address says from where:
///
/// - Code that stays called it. A cut program would have ended here, so this is a line of the report, once for each caller.
/// - Code that would be gone itself called it. This proves nothing.
///
/// The breakpoint stays for the next caller. It goes when `CALLERS` of them are in the report, or after `QUIET_CALLS`
/// that said nothing new. That is a line as well: from then on nobody looks at the function.
///
/// The bytecode of a built-in module that would be gone lies in memory that cannot be read, so its first use is seen too.
///
/// The report is appended to, with addresses of the runtime in hexadecimal. The run ends with status 125 when it cannot:
///
///     watched <count>            how many functions, at the start
///     call <function> <place of the call> [<file>|<name>]
///     unwatched <function>
///     builtin <address of the pointer to its text> 0 [<file>|<name>]
///     child own|other            the program started another one, which nobody watches
///
/// With `-DLOKMA_SHADOW_ENGINE='"<header>"'` (`shadow_offsets.c` makes the header) a call has the JavaScript function that
/// runs at the time: `/app/index.ts|main` for one of the program, `node:fs|readFile` for one of a built-in module. One
/// without a name has its line and column instead: `node:fs|:12:5`.
///
/// The library deletes the list when it has read it, and the environment of the program does not show that any of this is
/// there. x86-64 Linux with glibc only.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <sys/uio.h>
#include <unistd.h>
#ifdef LOKMA_SHADOW_ENGINE
#include LOKMA_SHADOW_ENGINE
#endif

#define EXPORT __attribute__((visibility("default")))
#define BREAKPOINT 0xCC
#define CALLERS 4
#define QUIET_CALLS 2000
#define TRAP_FLAG 0x100
#define PAGE 4096

typedef struct Head {
    char magic[8];
    uint32_t version;
    uint32_t text_start;
    uint32_t text_end;
    uint32_t section_count;
    uint32_t entry_count;
    uint32_t builtin_count;
} Head;

typedef struct Builtin {
    uint32_t pointer;
    uint32_t length;
} Builtin;

typedef int SigactionFunction(int, const struct sigaction *, struct sigaction *);
typedef int MaskFunction(int, const sigset_t *, sigset_t *);
typedef int ExecveFunction(const char *, char *const[], char *const[]);
typedef int SpawnFunction(pid_t *, const char *, const posix_spawn_file_actions_t *, const posix_spawnattr_t *, char *const[], char *const[]);

static const Head *head;
static const uint32_t *sections;
static const uint32_t *entries;
static const Builtin *builtins;
static uint8_t *first_bytes;
static _Atomic uint32_t *quiet_calls;
static _Atomic uint32_t (*callers)[CALLERS];
static uint8_t *hidden;
static size_t hidden_size;
static uint32_t *hidden_at;
static char report_path[4096];
static char own_path[4096];
static pid_t own_pid;

/// What the program believes to have installed for the two signals that are ours.
static struct sigaction of_program[NSIG];
static __thread uint32_t stepped __attribute__((tls_model("initial-exec")));
static __thread unsigned long mask_before_step __attribute__((tls_model("initial-exec")));

static SigactionFunction *real_sigaction;

static _Noreturn void fail(const char *reason)
{
    dprintf(STDERR_FILENO, "shadow run: %s\n", reason);
    _exit(125);
}

static void report(const char *format, unsigned first, unsigned second, const char *asker)
{
    int before = errno;
    char line[512];
    int length = snprintf(line, sizeof(line), format, first, second, asker);
    if (length >= (int)sizeof(line)) {
        length = sizeof(line);
        line[length - 1] = '\n';
    } else if (length > 1 && line[length - 2] == ' ') {
        line[--length - 1] = '\n';
    }
    long fd;
    do
        fd = syscall(SYS_openat, AT_FDCWD, report_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    while (fd < 0 && errno == EINTR);
    if (fd < 0)
        fail("the report cannot be opened");
    long written;
    do
        written = syscall(SYS_write, fd, line, (size_t)length);
    while (written < 0 && errno == EINTR);
    if (written != length)
        fail("the report cannot be written");
    syscall(SYS_close, fd);
    errno = before;
}

#ifdef LOKMA_SHADOW_ENGINE
/// Reads memory of the process at an address that may be none. Gives 0 then.
static uint64_t look(uint64_t address, size_t size)
{
    uint64_t value = 0;
    struct iovec to = { &value, size };
    struct iovec from = { (void *)(uintptr_t)address, size };
    return syscall(SYS_process_vm_readv, own_pid, &to, 1, &from, 1, 0) == (long)size ? value : 0;
}

static bool is_context(uint64_t address)
{
    uint64_t link = address + CONTEXT_LINK;
    uint64_t next = look(link, 8);
    return next && look(look(link + 8, 8), 8) == link && look(next + 8, 8) == link;
}

/// The text of an atom of one byte a character, up to `size`, with nothing in it that ends a word of the report.
static size_t copy_atom(uint64_t runtime, uint32_t atom, char *out, size_t size)
{
    if (!atom || atom >= (uint32_t)look(runtime + RUNTIME_ATOM_COUNT, 4))
        return 0;
    uint64_t string = look(look(runtime + RUNTIME_ATOMS, 8) + 8 * (uint64_t)atom, 8);
    uint32_t length = (uint32_t)look(string, 4);
    if (!string || length >> 31)
        return 0;
    size_t count = length < size ? length : size;
    struct iovec to = { out, count };
    struct iovec from = { (void *)(uintptr_t)(string + STRING_TEXT), count };
    if (syscall(SYS_process_vm_readv, own_pid, &to, 1, &from, 1, 0) != (long)count)
        return 0;
    for (size_t i = 0; i < count; i++)
        if (out[i] <= ' ' || out[i] == '|')
            out[i] = '_';
    return count;
}

/// Nearly every function that JavaScript can reach has the context as its first argument.
static void find_asker(uint64_t first_argument, char *out, size_t size)
{
    static __thread uint64_t context __attribute__((tls_model("initial-exec")));
    out[0] = 0;
    if (is_context(first_argument))
        context = first_argument;
    if (!context || !is_context(context))
        return;
    uint64_t runtime = look(context + CONTEXT_RUNTIME, 8);
    uint64_t frame = look(runtime + RUNTIME_FRAME, 8);
    for (int depth = 0; frame && depth < 100; depth++, frame = look(frame + FRAME_BEFORE, 8)) {
        uint64_t object = look(frame + FRAME_FUNCTION, 8);
        uint64_t class = look(object + OBJECT_CLASS, 2);
        if (class != CLASS_FUNCTION && class != CLASS_GENERATOR && class != CLASS_ASYNC && class != CLASS_ASYNC_GENERATOR)
            continue;
        uint64_t code = look(object + OBJECT_CODE, 8);
        size_t length = copy_atom(runtime, (uint32_t)look(code + CODE_FILE, 4), out, size - 100);
        out[length++] = '|';
        size_t name = copy_atom(runtime, (uint32_t)look(code + CODE_NAME, 4), out + length, 80);
        if (name)
            length += name;
        else
            length += snprintf(out + length, size - length, ":%u:%u", (unsigned)look(code + CODE_LINE, 4), (unsigned)look(code + CODE_COLUMN, 4));
        out[length] = 0;
        return;
    }
}
#else
static void find_asker(uint64_t first_argument, char *out, size_t size)
{
    (void)first_argument;
    (void)size;
    out[0] = 0;
}
#endif

/// The index of the last number in `list` that is not above `value`, or -1.
static int64_t last_not_above(const uint32_t *list, uint32_t count, uint32_t value)
{
    uint32_t low = 0;
    uint32_t high = count;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (list[middle] <= value)
            low = middle + 1;
        else
            high = middle;
    }
    return (int64_t)low - 1;
}

/// Whether the code at `address` would be gone. What is no code of the runtime (a library, code that the JIT made) stays.
static bool is_gone(uint64_t address)
{
    if (address < head->text_start || address >= head->text_end)
        return false;
    int64_t index = last_not_above(sections, head->section_count, (uint32_t)address * 2 + 1);
    return index >= 0 && (sections[index] & 1);
}

static void write_code(uint32_t address, uint8_t byte)
{
    __atomic_store_n((uint8_t *)(uintptr_t)address, byte, __ATOMIC_SEQ_CST);
}

/// Does what the first instruction of most functions does, `push` or `sub rsp`, in the place of the processor.
static bool do_first_instruction(greg_t *registers, uint32_t entry, uint8_t first)
{
    static const uint8_t numbers[16] = { REG_RAX, REG_RCX, REG_RDX, REG_RBX, REG_RSP, REG_RBP, REG_RSI, REG_RDI, REG_R8, REG_R9, REG_R10, REG_R11, REG_R12, REG_R13, REG_R14, REG_R15 };
    const uint8_t *code = (const uint8_t *)(uintptr_t)entry;
    int pushed = -1;
    int length = 1;
    if (first >= 0x50 && first <= 0x57 && first != 0x54) {
        pushed = first - 0x50;
    } else if (first == 0x41 && code[1] >= 0x50 && code[1] <= 0x57) {
        pushed = code[1] - 0x50 + 8;
        length = 2;
    } else if (first == 0x48 && code[1] == 0x83 && code[2] == 0xEC) {
        registers[REG_RSP] -= (int8_t)code[3];
        length = 4;
    } else if (first == 0x48 && code[1] == 0x81 && code[2] == 0xEC) {
        int32_t size;
        memcpy(&size, code + 3, sizeof(size));
        registers[REG_RSP] -= size;
        length = 7;
    } else {
        return false;
    }
    if (pushed >= 0) {
        registers[REG_RSP] -= 8;
        *(uint64_t *)registers[REG_RSP] = (uint64_t)registers[numbers[pushed]];
    }
    registers[REG_RIP] = entry + length;
    return true;
}

/// Gives a signal that is not ours to the program, as the kernel would.
static void hand_on(int number, siginfo_t *info, void *context)
{
    struct sigaction action = of_program[number];
    if (action.sa_flags & SA_RESETHAND && action.sa_handler != SIG_DFL && action.sa_handler != SIG_IGN)
        of_program[number] = (struct sigaction) { .sa_handler = SIG_DFL };
    if (action.sa_flags & SA_SIGINFO) {
        action.sa_sigaction(number, info, context);
        return;
    }
    if (action.sa_handler == SIG_IGN && info->si_code <= 0)
        return;
    if (action.sa_handler != SIG_DFL && action.sa_handler != SIG_IGN) {
        action.sa_handler(number);
        return;
    }
    struct sigaction standard = { .sa_handler = SIG_DFL };
    real_sigaction(number, &standard, NULL);
    if (info->si_code <= 0 || number == SIGTRAP)
        raise(number);
}

/// Whether the report does not have the call yet. When the list of callers is full, no more calls are looked at.
static bool is_new_caller(int64_t index, uint32_t caller)
{
    for (int i = 0; i < CALLERS; i++) {
        uint32_t known = 0;
        if (atomic_compare_exchange_strong(&callers[index][i], &known, caller)) {
            if (i == CALLERS - 1)
                atomic_store_explicit(&quiet_calls[index], QUIET_CALLS, memory_order_relaxed);
            return true;
        }
        if (known == caller)
            return false;
    }
    return false;
}

/// The signal mask that the interrupted code gets back. The kernel's has 8 bytes, a `sigset_t` has more.
static unsigned long *mask_of(void *context)
{
    return &((ucontext_t *)context)->uc_sigmask.__val[0];
}

/// The breakpoint of an entry: `rip` stands behind its byte. Another thread may have taken it away meanwhile, then the
/// instruction runs as it is.
///
/// No other signal may arrive while an instruction is stepped: its handler could step one too, and `stepped` has room for
/// one only.
static void on_trap(int number, siginfo_t *info, void *context)
{
    greg_t *registers = ((ucontext_t *)context)->uc_mcontext.gregs;
    if (info->si_code == TRAP_TRACE && stepped) {
        write_code(stepped, BREAKPOINT);
        stepped = 0;
        registers[REG_EFL] &= ~(greg_t)TRAP_FLAG;
        *mask_of(context) = mask_before_step;
        return;
    }
    uint64_t at = (uint64_t)registers[REG_RIP] - 1;
    int64_t index = at >= head->text_start && at < head->text_end ? last_not_above(entries, head->entry_count, (uint32_t)at) : -1;
    if (info->si_code != SI_KERNEL || index < 0 || entries[index] != at || first_bytes[index] == BREAKPOINT) {
        hand_on(number, info, context);
        return;
    }
    uint32_t entry = entries[index];
    registers[REG_RIP] = entry;
    if (*(volatile uint8_t *)(uintptr_t)entry != BREAKPOINT)
        return;
    int before = errno;
    uint64_t caller = *(uint64_t *)registers[REG_RSP] - 1;
    if (!is_gone(caller) && is_new_caller(index, caller < UINT32_MAX ? (uint32_t)caller : 1)) {
        char asker[384];
        find_asker((uint64_t)registers[REG_RDI], asker, sizeof(asker));
        report("call %x %x %s\n", entry, caller < UINT32_MAX ? (unsigned)caller : 0, asker);
    } else if (atomic_fetch_add_explicit(&quiet_calls[index], 1, memory_order_relaxed) == QUIET_CALLS) {
        write_code(entry, first_bytes[index]);
        report("unwatched %x\n", entry, 0, "");
        errno = before;
        return;
    }
    if (!do_first_instruction(registers, entry, first_bytes[index])) {
        write_code(entry, first_bytes[index]);
        stepped = entry;
        registers[REG_EFL] |= TRAP_FLAG;
        mask_before_step = *mask_of(context);
        *mask_of(context) = ~(1UL << (SIGTRAP - 1) | 1UL << (SIGSEGV - 1));
    }
    errno = before;
}

static void on_fault(int number, siginfo_t *info, void *context)
{
    uint8_t *at = info->si_addr;
    if (info->si_code <= 0 || at < hidden || at >= hidden + hidden_size) {
        hand_on(number, info, context);
        return;
    }
    int before = errno;
    int64_t index = last_not_above(hidden_at, head->builtin_count, (uint32_t)(at - hidden));
    size_t size = (builtins[index].length + PAGE) / PAGE * PAGE;
    mprotect(hidden + hidden_at[index], size, PROT_READ);
    char asker[384];
    find_asker(0, asker, sizeof(asker));
    report("builtin %x %x %s\n", builtins[index].pointer, 0, asker);
    errno = before;
}

static bool is_ours(int number)
{
    return head && (number == SIGTRAP || number == SIGSEGV);
}

/// A child of `vfork` has the memory of its parent but signals of its own, which it resets: `execve` does that too.
EXPORT int sigaction(int number, const struct sigaction *action, struct sigaction *before)
{
    if (!real_sigaction)
        real_sigaction = (SigactionFunction *)dlsym(RTLD_NEXT, "sigaction");
    if (is_ours(number)) {
        if (before)
            *before = of_program[number];
        if (action && syscall(SYS_getpid) == own_pid)
            of_program[number] = *action;
        return 0;
    }
    if (!head || !action || action->sa_handler == SIG_DFL || action->sa_handler == SIG_IGN)
        return real_sigaction(number, action, before);
    struct sigaction open = *action;
    sigdelset(&open.sa_mask, SIGTRAP);
    sigdelset(&open.sa_mask, SIGSEGV);
    return real_sigaction(number, &open, before);
}

EXPORT sighandler_t signal(int number, sighandler_t handler)
{
    struct sigaction action = { .sa_handler = handler, .sa_flags = SA_RESTART };
    struct sigaction before;
    return sigaction(number, &action, &before) ? SIG_ERR : before.sa_handler;
}

/// A breakpoint ends the process if its signal is blocked.
static int set_mask(MaskFunction *real, int how, const sigset_t *set, sigset_t *before)
{
    if (!head || !set || how == SIG_UNBLOCK)
        return real(how, set, before);
    sigset_t open = *set;
    sigdelset(&open, SIGTRAP);
    sigdelset(&open, SIGSEGV);
    return real(how, &open, before);
}

EXPORT int sigprocmask(int how, const sigset_t *set, sigset_t *before)
{
    static MaskFunction *real;
    if (!real)
        real = (MaskFunction *)dlsym(RTLD_NEXT, "sigprocmask");
    return set_mask(real, how, set, before);
}

EXPORT int pthread_sigmask(int how, const sigset_t *set, sigset_t *before)
{
    static MaskFunction *real;
    if (!real)
        real = (MaskFunction *)dlsym(RTLD_NEXT, "pthread_sigmask");
    return set_mask(real, how, set, before);
}

static void note_child(const char *path)
{
    if (head)
        report(path && !strcmp(path, own_path) ? "child own\n" : "child other\n", 0, 0, "");
}

EXPORT int execve(const char *path, char *const arguments[], char *const environment[])
{
    note_child(path);
    return syscall(SYS_execve, path, arguments, environment);
}

EXPORT int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *actions, const posix_spawnattr_t *attributes, char *const arguments[], char *const environment[])
{
    static SpawnFunction *real;
    if (!real)
        real = (SpawnFunction *)dlsym(RTLD_NEXT, "posix_spawn");
    note_child(path);
    return real(pid, path, actions, attributes, arguments, environment);
}

static void *own_memory(size_t size)
{
    void *memory = mmap(NULL, size + PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED)
        fail("no memory");
    return memory;
}

static void allow_writing(uint32_t start, uint32_t end, int protection)
{
    uintptr_t first = start / PAGE * PAGE;
    if (mprotect((void *)first, end - first, protection | PROT_WRITE))
        fail("the memory of the runtime cannot be written");
}

static void hide_builtins(void)
{
    hidden_at = own_memory(head->builtin_count * sizeof(uint32_t));
    for (uint32_t i = 0; i < head->builtin_count; i++) {
        hidden_at[i] = (uint32_t)hidden_size;
        hidden_size += (builtins[i].length + PAGE) / PAGE * PAGE;
    }
    if (!hidden_size)
        return;
    hidden = own_memory(hidden_size);
    for (uint32_t i = 0; i < head->builtin_count; i++) {
        const uint8_t **pointer = (const uint8_t **)(uintptr_t)builtins[i].pointer;
        memcpy(hidden + hidden_at[i], *pointer, builtins[i].length);
        allow_writing(builtins[i].pointer, builtins[i].pointer + sizeof(*pointer), PROT_READ);
        *pointer = hidden + hidden_at[i];
    }
    mprotect(hidden, hidden_size, PROT_NONE);
}

/// The program may change its directory before a later line.
static void keep_report_path(const char *path)
{
    char directory[sizeof(report_path)] = "";
    if (path[0] != '/' && !getcwd(directory, sizeof(directory)))
        fail("the path of the report cannot be made absolute");
    int length = snprintf(report_path, sizeof(report_path), "%s%s%s", directory, directory[0] ? "/" : "", path);
    if (length < 0 || length >= (int)sizeof(report_path))
        fail("the path of the report is too long");
}

__attribute__((constructor)) static void start(void)
{
    const char *list = getenv("LOKMA_SHADOW");
    const char *out = getenv("LOKMA_SHADOW_OUT");
    if (!list || !out)
        return;
    int fd = open(list, O_RDONLY | O_CLOEXEC);
    struct stat status;
    if (fd < 0 || fstat(fd, &status))
        fail("the list cannot be read");
    const Head *read = mmap(NULL, status.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    unlink(list);
    if (read == MAP_FAILED || (size_t)status.st_size < sizeof(Head) || memcmp(read->magic, "LOKMASHD", 8) || read->version != 1)
        fail("the list is none of this version");
    if (sizeof(Head) + 4 * ((size_t)read->section_count + read->entry_count + 2 * (size_t)read->builtin_count) != (size_t)status.st_size)
        fail("the list ends early");
    keep_report_path(out);
    ssize_t length = readlink("/proc/self/exe", own_path, sizeof(own_path) - 1);
    own_path[length > 0 ? length : 0] = 0;
    own_pid = getpid();
    unsetenv("LOKMA_SHADOW");
    unsetenv("LOKMA_SHADOW_OUT");
    unsetenv("LD_PRELOAD");

    sections = (const uint32_t *)(read + 1);
    entries = sections + read->section_count;
    builtins = (const Builtin *)(entries + read->entry_count);
    first_bytes = own_memory(read->entry_count);
    quiet_calls = own_memory(read->entry_count * sizeof(*quiet_calls));
    callers = own_memory(read->entry_count * sizeof(*callers));
    if (!real_sigaction)
        real_sigaction = (SigactionFunction *)dlsym(RTLD_NEXT, "sigaction");
    head = read;
    hide_builtins();
    struct sigaction action = { .sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART };
    action.sa_sigaction = on_fault;
    real_sigaction(SIGSEGV, &action, NULL);
    sigfillset(&action.sa_mask);
    sigdelset(&action.sa_mask, SIGSEGV);
    action.sa_sigaction = on_trap;
    real_sigaction(SIGTRAP, &action, NULL);
    sigset_t ours;
    sigemptyset(&ours);
    sigaddset(&ours, SIGTRAP);
    sigaddset(&ours, SIGSEGV);
    if (sigprocmask(SIG_UNBLOCK, &ours, NULL))
        fail("the signals of the breakpoints cannot be unblocked");
    allow_writing(head->text_start, head->text_end, PROT_READ | PROT_EXEC);
    for (uint32_t i = 0; i < head->entry_count; i++) {
        uint8_t *entry = (uint8_t *)(uintptr_t)entries[i];
        first_bytes[i] = *entry;
        if (first_bytes[i] != BREAKPOINT)
            *entry = BREAKPOINT;
    }
    report("watched %u\n", head->entry_count, 0, "");
}
