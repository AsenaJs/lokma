/// Linux: code first, data behind it. Where the system gives it, the code has two addresses of the same memory, that of a file without a name:
/// one to run it, close to the functions of the program, and one to write it, somewhere at random with nothing beside it. No right changes
/// after the start, so a new function stops no other thread. Elsewhere there is one address, and `mprotect` makes a page writable or
/// executable. `handle` is the T2View of a region that has or had two addresses, NULL for one that never had.
///
/// A child of fork() must not write or run what its parent writes, so it does not inherit the two views. Before the fork the used code of every
/// region is copied into ordinary memory, and in the child that copy is moved to where the code runs, before anything else does: the child goes
/// on with code of its own, written with `mprotect`. Only who forks pays. vfork() and posix_spawn() run no such handler and need none.
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

/// A mapping at exactly this address, or NULL. A kernel from before 4.17 takes the address as a wish.
static uint8_t *t2_memory_at(uintptr_t address, size_t size)
{
    void *at = mmap((void *)address, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | (address ? MAP_FIXED_NOREPLACE : 0), -1, 0);
    if (at == MAP_FAILED)
        return NULL;
    if (address && at != (void *)address) {
        munmap(at, size);
        return NULL;
    }
    return at;
}

/// Free addresses from where calls reach the functions around `home`. Below the program there is nothing. Above it is the heap, which grows
/// upwards, so the search there begins at the far end.
static uint8_t *t2_memory_close_to(uintptr_t home, size_t size)
{
    uintptr_t step = (T2_REACH >> 6) + 1, reach = T2_REACH - T2_REACH / 8 - step, middle = home - home % step;
    uint8_t *at;

    for (uintptr_t away = size; away < reach && away < middle; away += step)
        if ((at = t2_memory_at(middle - away, size)))
            return at;
    for (uintptr_t away = (reach - size) / step * step; away > 0; away -= step)
        if ((at = t2_memory_at(middle + away, size)))
            return at;
    return NULL;
}

/// A region with two addresses. `written` is the one to write, NULL in a child of fork(), and `used` how far the code has been written.
typedef struct T2View {
    struct T2View *next;
    struct T2View *previous;
    uint8_t *code;
    uint8_t *written;
    size_t size;
    size_t used;
    uint8_t *copy;
    size_t copied;
} T2View;

/// The mutex guards the list and is held across a fork. Writing code takes no mutex: a thread counts itself in `t2_writing` and waits while
/// `t2_forking`. So what a thread has written and published before a fork is in the copy, and what it writes later the parent alone has.
static pthread_mutex_t t2_views_lock = PTHREAD_MUTEX_INITIALIZER;
static size_t t2_writing;
static bool t2_forking;
static T2View *t2_views;
static uint8_t *t2_copies;
static size_t t2_copies_size;
static pthread_once_t t2_forks_once = PTHREAD_ONCE_INIT;
static bool t2_forks_are_watched;
/// The system has refused two addresses for a reason that does not pass, so no region of the process asks again.
static bool t2_views_refused;

/// Runs in the thread that forks, before the fork. No code of its runtimes changes meanwhile; what another thread writes is in a region that the
/// child cannot use.
static void t2_before_fork(void)
{
    size_t page = sysconf(_SC_PAGESIZE), size = 0;

    pthread_mutex_lock(&t2_views_lock);
    __atomic_store_n(&t2_forking, true, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&t2_writing, __ATOMIC_SEQ_CST))
        sched_yield();
    for (T2View *view = t2_views; view; view = view->next) {
        view->copied = view->written ? (__atomic_load_n(&view->used, __ATOMIC_ACQUIRE) + page - 1) & ~(page - 1) : 0;
        size += view->copied;
    }
    uint8_t *at = size ? mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : MAP_FAILED;
    t2_copies = at == MAP_FAILED ? NULL : at;
    t2_copies_size = size;
    for (T2View *view = t2_views; view; view = view->next) {
        view->copy = NULL;
        if (t2_copies && view->copied) {
            memcpy(at, view->code, view->copied);
            view->copy = at;
            at += view->copied;
        }
    }
}

static void t2_after_fork_in_parent(void)
{
    if (t2_copies)
        munmap(t2_copies, t2_copies_size);
    t2_copies = NULL;
    __atomic_store_n(&t2_forking, false, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&t2_views_lock);
}

/// A child without its code cannot run a function, so it ends here and not later at a jump into nothing.
static void t2_after_fork_in_child(void)
{
    for (T2View *view = t2_views; view; view = view->next) {
        if (!view->written)
            continue;
        if (view->copied && (!view->copy || mremap(view->copy, view->copied, view->copied, MREMAP_MAYMOVE | MREMAP_FIXED, view->code) == MAP_FAILED
                                || mprotect(view->code, view->copied, PROT_READ | PROT_EXEC) != 0))
            abort();
        if (view->copied < view->size && mmap(view->code + view->copied, view->size - view->copied, PROT_READ | PROT_WRITE,
                                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) == MAP_FAILED)
            abort();
        __builtin___clear_cache((char *)view->code, (char *)view->code + view->copied);
        view->written = NULL;
    }
    t2_copies = NULL;
    __atomic_store_n(&t2_writing, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&t2_forking, false, __ATOMIC_SEQ_CST);
    pthread_mutex_unlock(&t2_views_lock);
}

static void t2_watch_forks(void)
{
    t2_forks_are_watched = pthread_atfork(t2_before_fork, t2_after_fork_in_parent, t2_after_fork_in_child) == 0;
}

/// Counts a thread that writes code, once no fork is under way.
static void t2_begin_writing(void)
{
    for (;;) {
        while (__atomic_load_n(&t2_forking, __ATOMIC_SEQ_CST))
            sched_yield();
        __atomic_fetch_add(&t2_writing, 1, __ATOMIC_SEQ_CST);
        if (!__atomic_load_n(&t2_forking, __ATOMIC_SEQ_CST))
            return;
        __atomic_fetch_sub(&t2_writing, 1, __ATOMIC_SEQ_CST);
    }
}

static void t2_end_writing(void) { __atomic_fetch_sub(&t2_writing, 1, __ATOMIC_SEQ_CST); }

/// Where a view to write is wished: anywhere in a space that is mostly empty, so that no overflow of another memory runs into it.
static void *t2_memory_anywhere(size_t page)
{
    uint64_t random = 0;
    if (syscall(SYS_getrandom, &random, sizeof(random), 0) != sizeof(random))
        return NULL;
    return (void *)(uintptr_t)((0x100000000000 + random % 0x500000000000) & ~(uint64_t)(page - 1));
}

/// Maps a file without a name twice: over the `size` bytes at `at` to run, and at another address to write. NULL if the system does not, and
/// then `at` is ordinary memory as before.
static T2View *t2_memory_views(uint8_t *at, size_t size, size_t page)
{
    enum { CLOSE_ON_EXEC = 1, MAY_RUN = 0x10 };
    pthread_once(&t2_forks_once, t2_watch_forks);
    if (!t2_forks_are_watched || __atomic_load_n(&t2_views_refused, __ATOMIC_RELAXED))
        return NULL;
    T2View *view = malloc(sizeof(T2View));
    if (!view)
        return NULL;
    int file = syscall(SYS_memfd_create, "lokma-jit", CLOSE_ON_EXEC | MAY_RUN);
    if (file < 0 && errno == EINVAL)
        file = syscall(SYS_memfd_create, "lokma-jit", CLOSE_ON_EXEC);
    uint8_t *written = MAP_FAILED;
    if (file >= 0 && ftruncate(file, size) == 0)
        written = mmap(t2_memory_anywhere(page), size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, file, 0);
    bool runs = written != MAP_FAILED && mmap(at, size, PROT_READ | PROT_EXEC, MAP_SHARED | MAP_NORESERVE | MAP_FIXED, file, 0) != MAP_FAILED;
    if (!runs && (errno == ENOSYS || errno == EPERM || errno == EACCES))
        __atomic_store_n(&t2_views_refused, true, __ATOMIC_RELAXED);
    if (file >= 0)
        close(file);
    if (runs)
        runs = madvise(at, size, MADV_DONTFORK) == 0 && madvise(written, size, MADV_DONTFORK) == 0;
    if (!runs) {
        if (written != MAP_FAILED) {
            munmap(written, size);
            (void)mmap(at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
        }
        free(view);
        return NULL;
    }
    madvise(written, size, MADV_DONTDUMP);
    *view = (T2View){ .code = at, .written = written, .size = size };
    pthread_mutex_lock(&t2_views_lock);
    view->next = t2_views;
    if (t2_views)
        t2_views->previous = view;
    t2_views = view;
    pthread_mutex_unlock(&t2_views_lock);
    return view;
}

static void t2_memory_end_view(T2View *view)
{
    pthread_mutex_lock(&t2_views_lock);
    if (view->previous)
        view->previous->next = view->next;
    else
        t2_views = view->next;
    if (view->next)
        view->next->previous = view->previous;
    pthread_mutex_unlock(&t2_views_lock);
    if (view->written)
        munmap(view->written, view->size);
    free(view);
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    size_t size = code_size + data_size, page = sysconf(_SC_PAGESIZE);
    size_t returns;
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
    T2View *view = t2_memory_views(at, code_size, page);
    if (!view && mprotect(at, code_size, PROT_READ | PROT_WRITE) != 0) {
        munmap(at, size);
        return false;
    }
    madvise(at, size, MADV_NOHUGEPAGE);
    *memory = (T2Memory){ .code = at, .data = at + code_size, .code_size = code_size, .data_size = data_size, .page = page, .handle = view };
    return true;
}

static bool t2_memory_protect(const T2Memory *memory, uint8_t *at, size_t size, int rights)
{
    size_t before = (uintptr_t)at % memory->page;
    return mprotect(at - before, before + size, rights) == 0;
}

static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size)
{
    T2View *view = memory->handle;

    if (view)
        t2_begin_writing();
    bool has_two = view && view->written;
    if (has_two) {
        memcpy(view->written + (at - view->code), from, size);
        if ((size_t)(at - view->code) + size > view->used)
            __atomic_store_n(&view->used, (size_t)(at - view->code) + size, __ATOMIC_RELEASE);
    }
    if (view)
        t2_end_writing();
    if (!has_two) {
        if (!t2_memory_protect(memory, at, size, PROT_READ | PROT_WRITE))
            return false;
        memcpy(at, from, size);
    }
    __builtin___clear_cache((char *)at, (char *)at + size);
    if (!has_two && !t2_memory_protect(memory, at, size, PROT_READ | PROT_EXEC))
        abort();
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    if (memory->handle)
        t2_memory_end_view(memory->handle);
    munmap(memory->code, memory->code_size + memory->data_size);
}
