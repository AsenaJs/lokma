/// macOS on arm64: one mapping, code first. `mprotect` makes a page writable or executable, as on Linux.
///
/// This is ordinary memory and not one with MAP_JIT, which a thread switches as a whole between writing and running without a system call: a
/// virtual Mac has no such switch, and a real one refuses `mprotect` for such memory. So only ordinary memory goes one way on both. A program
/// with a hardened runtime needs the entitlement `com.apple.security.cs.allow-unsigned-executable-memory` for it.
///
/// Before the first region of a process the system is asked, and a small function proves what it says (`t2_new_code_runs`). Where the answer is
/// no, no memory is given and the interpreter does all of it.
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>

/// What the system knows of the signature of a process. It is in no header.
int csops(pid_t process, unsigned int question, void *answer, size_t size);

/// Whether only signed code runs in this process. That is asked because nothing else says so in time: `mprotect` may agree, and the first call
/// ends the process with SIGKILL, which nobody can catch. No answer counts as yes.
static bool t2_only_signed_code_runs(void)
{
    enum { STATUS = 0, ENFORCEMENT = 0x1000 };
    uint32_t flags = 0;
    return csops(getpid(), STATUS, &flags, sizeof(flags)) != 0 || flags & ENFORCEMENT;
}

/// A question that is open: who asks, where it goes on after a signal, and what the signals did before.
static struct {
    sigjmp_buf back;
    pthread_t thread;
    struct sigaction before[3];
} t2_asking;
static const int t2_asking_signals[] = { SIGILL, SIGSEGV, SIGBUS };

/// The thread that asks goes back. Another one gets its handler back, and its instruction, which runs again, meets that one.
static void t2_asking_signal(int signal)
{
    if (pthread_equal(pthread_self(), t2_asking.thread))
        siglongjmp(t2_asking.back, 1);
    for (int i = 0; i < 3; i++)
        if (t2_asking_signals[i] == signal)
            sigaction(signal, &t2_asking.before[i], NULL);
}

/// Whether two functions that are written to the same place, one after the other and twice, give 42 and 43.
static bool t2_code_answers(const uint32_t code[2][2])
{
    struct sigaction action = { .sa_handler = t2_asking_signal };
    size_t page = getpagesize();
    uint8_t *at = mmap(NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    volatile bool is_right = false;

    if (at == MAP_FAILED)
        return false;
    t2_asking.thread = pthread_self();
    if (!sigsetjmp(t2_asking.back, 1)) {
        sigemptyset(&action.sa_mask);
        for (int i = 0; i < 3; i++) {
            sigaction(t2_asking_signals[i], NULL, &t2_asking.before[i]);
            sigaction(t2_asking_signals[i], &action, NULL);
        }
        bool goes_on = true;
        for (int turn = 0; goes_on && turn < 4; turn++) {
            goes_on = mprotect(at, page, PROT_READ | PROT_WRITE) == 0;
            if (goes_on) {
                memcpy(at, code[turn % 2], sizeof(code[0]));
                sys_icache_invalidate(at, sizeof(code[0]));
                goes_on = mprotect(at, page, PROT_READ | PROT_EXEC) == 0 && ((int (*)(void))at)() == 42 + turn % 2;
            }
        }
        is_right = goes_on;
    }
    for (int i = 0; i < 3; i++)
        sigaction(t2_asking_signals[i], &t2_asking.before[i], NULL);
    munmap(at, page);
    return is_right;
}

/// `mov w0, #42` and `mov w0, #43`, each with `ret`.
static const uint32_t t2_asking_code[2][2] = { { 0x52800540, 0xd65f03c0 }, { 0x52800560, 0xd65f03c0 } };
static bool t2_new_code_answered;

static void t2_ask_for_new_code(void)
{
    t2_new_code_answered = !t2_only_signed_code_runs() && t2_code_answers(t2_asking_code);
}

/// Whether code that this process makes runs in it. Asked once, by the first region.
static bool t2_new_code_runs(void)
{
    static js_once_t once = JS_ONCE_INIT;
    js_once(&once, t2_ask_for_new_code);
    return t2_new_code_answered;
}

/// A mapping at exactly this address, or NULL. With 0 for the address the system chooses.
static uint8_t *t2_memory_at(uintptr_t address, size_t size)
{
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (address && at != (void *)address) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Below the program nothing can be mapped. Above it are its libraries and the heap, with holes between them.
static uint8_t *t2_memory_close_to(uintptr_t home, size_t size)
{
    uintptr_t step = (T2_REACH >> 6) + 1, reach = T2_REACH - T2_REACH / 8 - step, middle = home - home % step;
    uint8_t *at;

    for (uintptr_t away = step; away < reach - size; away += step)
        if ((at = t2_memory_at(middle + away, size)))
            return at;
    return NULL;
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, page = getpagesize();
    size_t returns;

    if (!t2_new_code_runs())
        return false;
    bool searches = t2_begin_near_search(size, &returns);
    uint8_t *at = searches ? t2_memory_close_to(home, size) : NULL;

    if (at && searches)
        t2_end_near_search(size, returns, true);

    if (!at) {
        at = t2_memory_at(0, size);
        if (at && searches)
            t2_end_near_search(size, returns, false);
    }
    if (!at)
        return false;
    if (mprotect(at, page, PROT_READ | PROT_EXEC) != 0 || mprotect(at, page, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, size);
        return false;
    }
    *memory = (T2Memory){ .code = at, .data = at + code_size, .code_size = code_size, .data_size = data_size, .page = page };
    return true;
}

static bool t2_memory_protect(const T2Memory *memory, uint8_t *at, size_t size, int rights)
{
    size_t before = (uintptr_t)at % memory->page;
    return mprotect(at - before, before + size, rights) == 0;
}

static bool t2_memory_write(const T2Memory *memory, uint8_t *at, size_t size)
{
    return t2_memory_protect(memory, at, size, PROT_READ | PROT_WRITE);
}

static bool t2_memory_run(const T2Memory *memory, uint8_t *at, size_t size)
{
    sys_icache_invalidate(at, size);
    return t2_memory_protect(memory, at, size, PROT_READ | PROT_EXEC);
}

static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size)
{
    if (!t2_memory_write(memory, at, size))
        return false;
    memcpy(at, from, size);
    if (!t2_memory_run(memory, at, size))
        abort();
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    munmap(memory->code, memory->code_size + memory->data_size);
}
