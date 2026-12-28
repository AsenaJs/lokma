//! A runtime may move to another thread between calls, and its machine code moves with it: the memory of the code belongs to
//! the runtime and not to the thread that happens to run it. Every function is translated at its first call here.
#ifdef __linux__
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/mman.h>
static int asked_for_memory;
static bool addresses_are_taken;
static void (*when_first_refused)(void);
static void (*when_memory_is_anywhere)(void);
static void (*before_unmapping)(const void *address);
static void *counted_mmap(void *address, size_t size, int rights, int flags, int file, off_t offset)
{
    if (flags & MAP_FIXED_NOREPLACE) {
        __atomic_fetch_add(&asked_for_memory, 1, __ATOMIC_RELAXED);
        if (addresses_are_taken) {
            void (*then)(void) = when_first_refused;
            when_first_refused = NULL;
            if (then)
                then();
            errno = EEXIST;
            return MAP_FAILED;
        }
    } else if (!address && when_memory_is_anywhere) {
        void (*then)(void) = when_memory_is_anywhere;
        when_memory_is_anywhere = NULL;
        then();
    }
    return mmap(address, size, rights, flags, file, offset);
}
static int watched_munmap(void *address, size_t size)
{
    if (before_unmapping)
        before_unmapping(address);
    return munmap(address, size);
}
#define mmap counted_mmap
#define munmap watched_munmap
#endif

#include "harness.h"

#include <pthread.h>
#ifdef __linux__
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char makes[] =
    "globalThis.made = [];"
    "globalThis.make = (from, count) => {"
    "  for (let i = from; i < from + count; i++)"
    "    made[i] = new Function('o', 'let t = 0; for (let n = 0; n < 3; n++) t += o.a + o.b; ' + 't += o.a - o.b;'.repeat(1 + i % 9) + 'return t + ' + i);"
    "};"
    "globalThis.right = (from, count) => {"
    "  for (let i = from; i < from + count; i++)"
    "    if (made[i]({ a: 2, b: 1 }) !== 9 + (1 + i % 9) + i) return false;"
    "  return true;"
    "};"
    "globalThis.drop = (from, count) => { for (let i = from; i < from + count; i++) made[i] = undefined; };"
    "true";

typedef struct Guest {
    JSRuntime *rt;
    JSContext *ctx;
} Guest;

static bool is_true_in(const Guest *guest, const char *source)
{
    JSValue result = JS_Eval(guest->ctx, source, strlen(source), "moved.js", JS_EVAL_TYPE_GLOBAL);
    bool is_right = JS_VALUE_GET_TAG(result) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(result);
    if (JS_IsException(result)) {
        JSValue error = JS_GetException(guest->ctx);
        const char *text = JS_ToCString(guest->ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(guest->ctx, text);
        JS_FreeValue(guest->ctx, error);
    }
    JS_FreeValue(guest->ctx, result);
    return is_right;
}

static bool runs(const Guest *guest, const char *statement)
{
    char source[256];
    snprintf(source, sizeof(source), "%s; true", statement);
    return is_true_in(guest, source);
}

static void take_over(const Guest *guest)
{
    JS_UpdateStackTop(guest->rt);
}

static Guest born(void)
{
    Guest guest;
    guest.rt = JS_NewRuntime();
    JS_SetMaxStackSize(guest.rt, 1 << 20);
    guest.ctx = JS_NewContext(guest.rt);
    CHECK(is_true_in(&guest, makes));
    return guest;
}

static void ends(Guest *guest)
{
    JS_FreeContext(guest->ctx);
    JS_FreeRuntime(guest->rt);
}

static void run_thread(void *(*body)(void *), void *argument)
{
    pthread_t thread;
    int made = pthread_create(&thread, NULL, body, argument);
    int joined = made ? made : pthread_join(thread, NULL);
    CHECK(made == 0 && joined == 0);
}

static void *is_born_and_translates(void *argument)
{
    Guest *guest = argument;
    *guest = born();
    CHECK(runs(guest, "make(0, 40)"));
    CHECK(is_true_in(guest, "right(0, 40)"));
    return NULL;
}

static void *takes_over_frees_and_goes_on(void *argument)
{
    Guest *moved = argument, own = born();
    CHECK(runs(&own, "make(0, 40)"));
    CHECK(is_true_in(&own, "right(0, 40)"));
    take_over(moved);
    CHECK(is_true_in(moved, "right(0, 40)"));
    CHECK(runs(moved, "drop(0, 20); make(40, 20)"));
    JS_RunGC(moved->rt);
    CHECK(is_true_in(moved, "right(20, 40)"));
    CHECK(is_true_in(&own, "right(0, 40)"));
    CHECK(runs(&own, "drop(0, 40); make(40, 40)"));
    JS_RunGC(own.rt);
    CHECK(is_true_in(&own, "right(40, 40)"));
    ends(moved);
    CHECK(is_true_in(&own, "right(40, 40)"));
    ends(&own);
    return NULL;
}

static void the_first_thread_has_gone(void)
{
    Guest moved;
    run_thread(is_born_and_translates, &moved);
    run_thread(takes_over_frees_and_goes_on, &moved);
}

enum { TURNS = 40 };

typedef struct Exchange {
    pthread_mutex_t lock;
    pthread_cond_t turned;
    int turn;
    Guest moving;
} Exchange;

typedef struct Side {
    Exchange *exchange;
    int number;
} Side;

static void *takes_turns(void *argument)
{
    Side *side = argument;
    Exchange *exchange = side->exchange;
    pthread_mutex_lock(&exchange->lock);
    Guest own = born();
    CHECK(runs(&own, "make(0, 8)"));
    pthread_mutex_unlock(&exchange->lock);
    for (int turn = side->number; turn < TURNS; turn += 2) {
        char statement[128];
        pthread_mutex_lock(&exchange->lock);
        while (exchange->turn != turn)
            pthread_cond_wait(&exchange->turned, &exchange->lock);
        take_over(&exchange->moving);
        snprintf(statement, sizeof(statement), "make(%d, 4); drop(%d, 4)", 8 + turn * 4, turn * 4);
        CHECK(runs(&exchange->moving, statement));
        JS_RunGC(exchange->moving.rt);
        snprintf(statement, sizeof(statement), "right(%d, 8)", turn * 4 + 4);
        CHECK(is_true_in(&exchange->moving, statement));
        CHECK(is_true_in(&own, "right(0, 8)"));
        exchange->turn++;
        pthread_cond_broadcast(&exchange->turned);
        pthread_mutex_unlock(&exchange->lock);
    }
    pthread_mutex_lock(&exchange->lock);
    ends(&own);
    pthread_mutex_unlock(&exchange->lock);
    return NULL;
}

static void two_threads_hand_a_runtime_to_each_other(void)
{
    Exchange exchange = { .lock = PTHREAD_MUTEX_INITIALIZER, .turned = PTHREAD_COND_INITIALIZER };
    Side sides[2] = { { &exchange, 0 }, { &exchange, 1 } };
    pthread_t threads[2];
    exchange.moving = born();
    CHECK(runs(&exchange.moving, "make(0, 8)"));
    int joined = 0;
    for (int i = 0; i < 2; i++)
        if (pthread_create(&threads[i], NULL, takes_turns, &sides[i])) {
            printf("FAIL no thread for side %d\n", i);
            exit(1);
        }
    for (int i = 0; i < 2; i++)
        joined |= pthread_join(threads[i], NULL);
    CHECK(joined == 0);
    take_over(&exchange.moving);
    CHECK(is_true_in(&exchange.moving, "right(160, 8)"));
    ends(&exchange.moving);
}

static void a_host_says_how_much_code_a_runtime_holds(void)
{
    size_t before = JS_GetJITReservedBytes();
    Guest small = born(), none;
    JS_SetJITCodeSize(small.rt, 1);
    CHECK(runs(&small, "make(0, 400)"));
    CHECK(is_true_in(&small, "right(0, 400)"));
    size_t held = JS_GetJITReservedBytes() - before;
    CHECK(held > (256 << 10) && held <= (384 << 10));
    CHECK(t2_is_on(small.rt));
    JS_SetJITCodeSize(small.rt, 0);
    CHECK(!t2_is_on(small.rt));
    JS_SetJITCodeSize(small.rt, 1);
    small.rt->t2_native_off = true;
    CHECK(!t2_is_on(small.rt));
    small.rt->t2_native_off = false;
    CHECK(runs(&small, "drop(0, 400); make(400, 400)"));
    JS_RunGC(small.rt);
    CHECK(is_true_in(&small, "right(400, 400)"));
    ends(&small);
    CHECK(JS_GetJITReservedBytes() == before);
    none = born();
    JS_SetJITCodeSize(none.rt, 0);
    before = JS_GetJITReservedBytes();
    CHECK(runs(&none, "make(0, 40)"));
    CHECK(is_true_in(&none, "right(0, 40)"));
    CHECK(JS_GetJITReservedBytes() == before);
    ends(&none);
}

static void a_runtime_over_the_limit_stays_with_the_interpreter(void)
{
    size_t before = JS_GetJITReservedBytes();
    Guest first, second;
    first = born();
    JS_SetJITCodeSize(first.rt, 1);
    CHECK(runs(&first, "make(0, 4)") && is_true_in(&first, "right(0, 4)"));
    size_t taken = JS_GetJITReservedBytes();
    CHECK(taken > before);
    JS_SetJITProcessLimit(taken);
    second = born();
    JS_SetJITCodeSize(second.rt, 1);
    CHECK(runs(&second, "make(0, 40)"));
    CHECK(is_true_in(&second, "right(0, 40)"));
    CHECK(JS_GetJITReservedBytes() == taken);
    CHECK(!t2_is_on(second.rt));
    JS_SetJITProcessLimit(taken + (1 << 20));
    CHECK(t2_is_on(second.rt));
    JS_SetJITCodeSize(second.rt, SIZE_MAX);
    CHECK(!t2_is_on(second.rt));
    JS_SetJITCodeSize(second.rt, 1);
    CHECK(JS_GetJITReservedBytes() == taken);
    JS_SetJITProcessLimit(SIZE_MAX);
    CHECK(runs(&second, "make(40, 4)"));
    CHECK(is_true_in(&second, "right(40, 4)"));
    CHECK(JS_GetJITReservedBytes() > taken);
    ends(&second);
    ends(&first);
    CHECK(JS_GetJITReservedBytes() == before);
}

static int calls_answer(const Guest *guest, JSValueConst function, int times)
{
    JSValue one = JS_NewInt32(guest->ctx, 1);
    int right = 0;
    for (int i = 0; i < times; i++) {
        JSValue answer = JS_Call(guest->ctx, function, JS_UNDEFINED, 1, vc(&one));
        right += JS_VALUE_GET_TAG(answer) == JS_TAG_INT && JS_VALUE_GET_INT(answer) == 2;
        JS_FreeValue(guest->ctx, answer);
    }
    return right;
}

static void a_function_that_the_limit_refused_is_asked_again(void)
{
    static const char source[] = "n => n + 1";
    size_t before = JS_GetJITReservedBytes();
    JS_SetJITProcessLimit(before);
    Guest guest = born();
    JS_SetJITCodeSize(guest.rt, 1);
    JSValue function = JS_Eval(guest.ctx, source, strlen(source), "later.js", JS_EVAL_TYPE_GLOBAL);
    const JSFunctionBytecode *b = JS_VALUE_GET_OBJ(function)->u.func.function_bytecode;
    CHECK(calls_answer(&guest, function, 200) == 200);
    CHECK(!b->t2 && JS_GetJITReservedBytes() == before);
    JS_SetJITProcessLimit(SIZE_MAX);
    CHECK(calls_answer(&guest, function, 200) == 200);
    CHECK(b->t2 && JS_GetJITReservedBytes() > before);
    CHECK(calls_answer(&guest, function, 10) == 10);
    JS_FreeValue(guest.ctx, function);
    ends(&guest);
    CHECK(JS_GetJITReservedBytes() == before);
}

#ifdef __linux__
static bool lies_near(const uint8_t *code)
{
    uintptr_t at = (uintptr_t)code, home = (uintptr_t)t2_gave_back_at;
    return code && (at < home ? home - at : at - home) < T2_REACH;
}

static bool is_near(const Guest *guest)
{
    return guest->rt->t2_region && lies_near(guest->rt->t2_region->memory.code);
}

/// A runtime with a region of the largest size, and how often the system was asked for memory at an exact address on the way to it.
static Guest holds_a_large_region(int *asked)
{
    Guest guest;
    guest.rt = JS_NewRuntime();
    JS_SetJITCodeSize(guest.rt, SIZE_MAX - 1);
    guest.ctx = JS_NewContext(guest.rt);
    int before = asked_for_memory;
    CHECK(is_true_in(&guest, "globalThis.kept = n => n + 1; kept(1) === 2"));
    *asked = asked_for_memory - before;
    CHECK(guest.rt->t2_region != NULL);
    return guest;
}
#endif

static void the_search_for_near_space_is_not_made_again_once_it_is_full(void)
{
#ifdef __linux__
    enum { MOST = 100 };
    static Guest guests[MOST];
    size_t before = JS_GetJITReservedBytes();
    int count = 0, asked = 0;
    do
        guests[count] = holds_a_large_region(&asked);
    while (guests[count].rt->t2_region && is_near(&guests[count]) && ++count < MOST - 3);
    CHECK(count < MOST - 3);
    t2_regions_without_search = 0;
    for (int i = 1; i <= 2; i++) {
        guests[count + i] = holds_a_large_region(&asked);
        CHECK(asked == 0 && !is_near(&guests[count + i]));
    }
    if (count > 0) {
        ends(&guests[0]);
        guests[0] = holds_a_large_region(&asked);
        CHECK(is_near(&guests[0]));
    }
    for (int i = 0; i <= count + 2; i++)
        ends(&guests[i]);
    CHECK(JS_GetJITReservedBytes() == before);
#endif
}

#ifdef __linux__
/// What /proc/self/smaps says about the mapping that begins at `address`: its rights and its flags.
static bool mapping_of(const void *address, char rights[8], char flags[256])
{
    FILE *maps = fopen("/proc/self/smaps", "r");
    char line[512];
    bool there = false, done = false;
    while (maps && !done && fgets(line, sizeof(line), maps)) {
        unsigned long from, to;
        char found[8];
        if (sscanf(line, "%lx-%lx %7s", &from, &to, found) == 3) {
            there = from == (uintptr_t)address;
            if (there)
                strcpy(rights, found);
        } else if (there && !strncmp(line, "VmFlags:", 8)) {
            snprintf(flags, 256, "%s", line + 8);
            done = true;
        }
    }
    if (maps)
        fclose(maps);
    return done;
}

static int failures_of_a_child(void (*does)(void *), void *argument)
{
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        int before = failures;
        does(argument);
        fflush(stdout);
        _exit(failures == before ? 0 : 1);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
}

static void goes_on_in_a_child(void *argument)
{
    Guest *guest = argument;
    CHECK(is_true_in(guest, "right(0, 40)"));
    CHECK(runs(guest, "drop(0, 20); make(40, 40)"));
    JS_RunGC(guest->rt);
    CHECK(is_true_in(guest, "right(20, 60)"));
}

static void forks_once_more(void *argument)
{
    goes_on_in_a_child(argument);
    Guest *guest = argument;
    CHECK(runs(guest, "drop(20, 20); make(80, 20)"));
    CHECK(is_true_in(guest, "right(40, 60)"));
}

static void goes_on_and_forks(void *argument)
{
    CHECK(failures_of_a_child(forks_once_more, argument) == 0);
    goes_on_in_a_child(argument);
}
#endif

static void the_code_has_one_address_unless_the_host_asks(void)
{
#ifdef __linux__
    Guest guest = born();
    CHECK(runs(&guest, "make(0, 4)") && is_true_in(&guest, "right(0, 4)"));
    const T2Memory *memory = &guest.rt->t2_region->memory;
    char rights[8] = "", flags[256] = "";
    CHECK(!memory->handle);
    CHECK(mapping_of(memory->code, rights, flags) && !strcmp(rights, "r-xp"));
    CHECK(!JS_UseTwoJITAddresses());
    ends(&guest);
#endif
}

static void a_child_of_fork_goes_on(void)
{
#ifdef __linux__
    Guest guest = born();
    CHECK(runs(&guest, "make(0, 40)"));
    CHECK(is_true_in(&guest, "right(0, 40)"));
    CHECK(failures_of_a_child(goes_on_and_forks, &guest) == 0);
    CHECK(is_true_in(&guest, "right(0, 40)"));
    ends(&guest);
#endif
}

/// The units that came before run once more with two addresses. The choice of the process is made long ago, so it is taken back by hand.
static void two_addresses_from_here_on(void)
{
#ifdef __linux__
    js_jit_addresses = JS_JIT_UNDECIDED;
    CHECK(JS_UseTwoJITAddresses() && JS_UseTwoJITAddresses());
    js_jit_addresses = JS_JIT_ONE_ADDRESS;
    CHECK(!JS_UseTwoJITAddresses());
    js_jit_addresses = JS_JIT_TWO_ADDRESSES;
#endif
}

static void the_code_has_an_address_to_run_and_another_to_write(void)
{
#ifdef __linux__
    Guest guest = born();
    JS_SetJITCodeSize(guest.rt, 1 << 20);
    CHECK(runs(&guest, "make(0, 4)") && is_true_in(&guest, "right(0, 4)"));
    const T2Memory *memory = &guest.rt->t2_region->memory;
    CHECK(memory->handle || t2_views_refused);
    if (memory->handle) {
        char rights[8] = "", flags[256] = "";
        CHECK(mapping_of(memory->code, rights, flags) && !strcmp(rights, "r-xs") && strstr(flags, " dc"));
        CHECK(mapping_of(memory->handle, rights, flags) && !strcmp(rights, "rw-s") && strstr(flags, " dc") && strstr(flags, " dd"));
    }
    ends(&guest);
#endif
}

#ifdef __linux__
static void ends_on_a_fault(int number)
{
    _exit(number == SIGSEGV ? 3 : 4);
}

static void has_no_region_of_its_own(void *argument)
{
    Guest own = born();
    CHECK(runs(&own, "make(0, 4)") && is_true_in(&own, "right(0, 4)"));
    CHECK(!own.rt->t2_region);
}
#endif

/// What a child does that runs a script against the promise of the host: it ends at its first call of a translated function.
static void a_child_that_runs_a_script_all_the_same_ends(void)
{
#ifdef __linux__
    Guest guest = born();
    CHECK(runs(&guest, "make(0, 4)") && is_true_in(&guest, "right(0, 4)"));
    if (guest.rt->t2_region->memory.handle) {
        fflush(stdout);
        pid_t child = fork();
        if (child == 0) {
            signal(SIGSEGV, ends_on_a_fault);
            is_true_in(&guest, "right(0, 4)");
            _exit(0);
        }
        int status = 0;
        CHECK(child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 3);
        CHECK(failures_of_a_child(has_no_region_of_its_own, NULL) == 0);
    }
    CHECK(is_true_in(&guest, "right(0, 4)"));
    ends(&guest);
#endif
}

#ifdef __linux__
static void runs_with_one_address(void)
{
    t2_views_owner = 0;
    Guest guest = born();
    CHECK(runs(&guest, "make(0, 40)") && is_true_in(&guest, "right(0, 40)"));
    CHECK(guest.rt->t2_region && !guest.rt->t2_region->memory.handle);
    CHECK(runs(&guest, "drop(0, 40); make(40, 40)") && is_true_in(&guest, "right(40, 40)"));
    ends(&guest);
}

static void may_not_make_large_files(void *argument)
{
    CHECK(setrlimit(RLIMIT_FSIZE, &(struct rlimit){ 64 << 10, 64 << 10 }) == 0);
    runs_with_one_address();
}

static void has_no_file_for_its_code(void *argument)
{
    struct sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_memfd_create, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
    struct sock_fprog program = { .len = countof(filter), .filter = filter };
    CHECK(prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == 0 && prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0);
    t2_views_refused = false;
    runs_with_one_address();
    CHECK(t2_views_refused);
}
#endif

static void where_two_addresses_are_refused_one_does(void)
{
#ifdef __linux__
    CHECK(failures_of_a_child(may_not_make_large_files, NULL) == 0);
    CHECK(failures_of_a_child(has_no_file_for_its_code, NULL) == 0);
#endif
}

#ifdef __linux__
enum { MOST_REGIONS = 100 };
static T2Region near_ones[MOST_REGIONS];
static int near_count;

static bool reserves_a_large(T2Region *region)
{
    *region = (T2Region){ 0 };
    return t2_reserve_near(region, (uintptr_t)t2_reserve, SIZE_MAX - 1);
}

static void forgets_what_searches_have_learnt(void)
{
    t2_no_near_room = SIZE_MAX;
    t2_regions_without_search = 0;
}

/// Regions until the space near the code is full, none far among them.
static void fills_the_near_space(void)
{
    forgets_what_searches_have_learnt();
    T2Region region;
    for (near_count = 0; near_count < MOST_REGIONS && reserves_a_large(&region); near_count++) {
        if (!lies_near(region.memory.code)) {
            t2_give_memory(&region);
            break;
        }
        near_ones[near_count] = region;
    }
    CHECK(near_count < MOST_REGIONS);
}

static void gives_back_the_near_ones(void)
{
    for (int i = 0; i < near_count; i++)
        if (near_ones[i].memory.code)
            t2_give_memory(&near_ones[i]);
}

static bool the_next_one_is_near(void)
{
    T2Region region;
    bool near = reserves_a_large(&region) && lies_near(region.memory.code);
    if (region.memory.code)
        t2_give_memory(&region);
    return near;
}

static const void *going;

static void asks_while_a_region_goes(const void *address)
{
    if (address != going)
        return;
    before_unmapping = NULL;
    T2Region other;
    if (reserves_a_large(&other))
        t2_give_memory(&other);
}

static void a_search_between_the_report_and_the_unmapping(void)
{
    fills_the_near_space();
    if (!near_count)
        return;
    forgets_what_searches_have_learnt();
    T2Region far;
    CHECK(reserves_a_large(&far) && !lies_near(far.memory.code));
    going = near_ones[0].memory.code;
    before_unmapping = asks_while_a_region_goes;
    t2_give_memory(&near_ones[0]);
    CHECK(!before_unmapping && the_next_one_is_near());
    t2_give_memory(&far);
    gives_back_the_near_ones();
}

static void all_near_ones_go_during_a_search(void)
{
    fills_the_near_space();
    if (!near_count)
        return;
    forgets_what_searches_have_learnt();
    addresses_are_taken = true;
    when_first_refused = gives_back_the_near_ones;
    T2Region far;
    CHECK(reserves_a_large(&far) && !lies_near(far.memory.code));
    addresses_are_taken = false;
    CHECK(the_next_one_is_near());
    t2_give_memory(&far);
}

static void mappings_of_others_fill_the_near_space_and_go(void)
{
    forgets_what_searches_have_learnt();
    if (!the_next_one_is_near())
        return;
    addresses_are_taken = true;
    T2Region far;
    CHECK(reserves_a_large(&far) && !lies_near(far.memory.code));
    t2_give_memory(&far);
    addresses_are_taken = false;
    bool found = false;
    for (int i = 0; i < 2 * T2_SEARCHES_AGAIN && !found; i++)
        found = the_next_one_is_near();
    CHECK(found);
}

static void another_search_has_found_room(void) { t2_no_near_room = SIZE_MAX; }

static void a_skipped_search_says_nothing(void)
{
    forgets_what_searches_have_learnt();
    t2_no_near_room = 1;
    when_memory_is_anywhere = another_search_has_found_room;
    T2Region region;
    CHECK(reserves_a_large(&region));
    CHECK(!when_memory_is_anywhere && t2_no_near_room == SIZE_MAX);
    t2_give_memory(&region);
}

/// Small regions find room near where large ones do not. Their finding it says nothing about the large ones, which go on without a search.
static void small_ones_that_find_room_say_nothing_about_large_ones(void)
{
    enum { EACH = 5 };
    fills_the_near_space();
    if (!near_count)
        return;
    t2_give_memory(&near_ones[0]);
    T2Region small[EACH] = { 0 }, large;
    forgets_what_searches_have_learnt();
    CHECK(t2_reserve_near(&small[0], (uintptr_t)t2_reserve, 1) && lies_near(small[0].memory.code));
    int further = 0;
    T2Region more[MOST_REGIONS];
    while (further < MOST_REGIONS && reserves_a_large(&more[further]) && lies_near(more[further].memory.code))
        further++;
    CHECK(further < MOST_REGIONS);
    t2_give_memory(&more[further]);
    t2_regions_without_search = 0;
    for (int i = 1; i < EACH; i++)
        CHECK(t2_reserve_near(&small[i], (uintptr_t)t2_reserve, 1) && lies_near(small[i].memory.code));
    int before = asked_for_memory;
    for (int i = 0; i < EACH; i++) {
        CHECK(reserves_a_large(&large) && !lies_near(large.memory.code));
        t2_give_memory(&large);
    }
    CHECK(asked_for_memory == before);
    for (int i = 0; i < EACH; i++)
        t2_give_memory(&small[i]);
    for (int i = 0; i < further; i++)
        t2_give_memory(&more[i]);
    gives_back_the_near_ones();
}
#endif

static void what_searches_have_learnt_does_not_stick(void)
{
#ifdef __linux__
    a_search_between_the_report_and_the_unmapping();
    all_near_ones_go_during_a_search();
    mappings_of_others_fill_the_near_space_and_go();
    a_skipped_search_says_nothing();
    small_ones_that_find_room_say_nothing_about_large_ones();
    forgets_what_searches_have_learnt();
#endif
}

RUN_TESTS({ "the first thread has gone", the_first_thread_has_gone },
          { "two threads hand a runtime to each other", two_threads_hand_a_runtime_to_each_other },
          { "a host says how much code a runtime holds", a_host_says_how_much_code_a_runtime_holds },
          { "a runtime over the limit stays with the interpreter", a_runtime_over_the_limit_stays_with_the_interpreter },
          { "a function that the limit refused is asked again", a_function_that_the_limit_refused_is_asked_again },
          { "the search for near space is not made again once it is full", the_search_for_near_space_is_not_made_again_once_it_is_full },
          { "what searches have learnt does not stick", what_searches_have_learnt_does_not_stick },
          { "the code has one address unless the host asks", the_code_has_one_address_unless_the_host_asks },
          { "a child of fork goes on", a_child_of_fork_goes_on },
          { "two addresses from here on", two_addresses_from_here_on },
          { "the first thread has gone, with two addresses", the_first_thread_has_gone },
          { "two threads hand a runtime to each other, with two addresses", two_threads_hand_a_runtime_to_each_other },
          { "a host says how much code a runtime holds, with two addresses", a_host_says_how_much_code_a_runtime_holds },
          { "a runtime over the limit stays with the interpreter, with two addresses", a_runtime_over_the_limit_stays_with_the_interpreter },
          { "a function that the limit refused is asked again, with two addresses", a_function_that_the_limit_refused_is_asked_again },
          { "the search for near space is not made again once it is full, with two addresses", the_search_for_near_space_is_not_made_again_once_it_is_full },
          { "what searches have learnt does not stick, with two addresses", what_searches_have_learnt_does_not_stick },
          { "the code has an address to run and another to write", the_code_has_an_address_to_run_and_another_to_write },
          { "a child that runs a script all the same ends", a_child_that_runs_a_script_all_the_same_ends },
          { "where two addresses are refused one does", where_two_addresses_are_refused_one_does })
