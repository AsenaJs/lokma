/// The program of `shadow.rs` beside this file. `shadow_program list <file>` writes the list for a shadow run of itself.
/// Compiled without optimization, so that every function stays one.
///
/// `LOKMA_SHADOW_ENGINE` is the header that the test writes: the library reads the structures below as those of the engine.
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include LOKMA_SHADOW_ENGINE

typedef struct Atom {
    uint32_t length;
    char text[12];
} Atom;

typedef struct Code {
    uint32_t name;
    uint32_t file;
    int line;
    int column;
} Code;

typedef struct Object {
    uint16_t class_id;
    Code *code;
} Object;

typedef struct Frame {
    struct Frame *before;
    Object *function;
} Frame;

typedef struct Runtime {
    Frame *frame;
    Atom **atoms;
    uint32_t atom_count;
} Runtime;

typedef struct Context {
    Runtime *runtime;
    void *link[2];
} Context;

_Static_assert(offsetof(Context, runtime) == CONTEXT_RUNTIME && offsetof(Context, link) == CONTEXT_LINK, "context");
_Static_assert(offsetof(Runtime, frame) == RUNTIME_FRAME && offsetof(Runtime, atoms) == RUNTIME_ATOMS, "runtime");
_Static_assert(offsetof(Runtime, atom_count) == RUNTIME_ATOM_COUNT && offsetof(Atom, text) == STRING_TEXT, "atoms");
_Static_assert(offsetof(Frame, before) == FRAME_BEFORE && offsetof(Frame, function) == FRAME_FUNCTION, "frame");
_Static_assert(offsetof(Object, class_id) == OBJECT_CLASS && offsetof(Object, code) == OBJECT_CODE, "object");
_Static_assert(offsetof(Code, name) == CODE_NAME && offsetof(Code, file) == CODE_FILE, "code");
_Static_assert(offsetof(Code, line) == CODE_LINE && offsetof(Code, column) == CODE_COLUMN, "position");

extern const char etext;
static const char *volatile module_text = "the text of a module";
static volatile sig_atomic_t traps;
static volatile sig_atomic_t in_handler;
static atomic_bool storm_is_over;

static Atom atoms[] = { { 0, "" }, { 7, "node:fs" }, { 8, "readFile" } };
static Atom *atom_table[] = { &atoms[0], &atoms[1], &atoms[2] };
static Code function_code;
static Object function = { CLASS_FUNCTION, &function_code };
static Frame frame = { NULL, &function };
static Frame no_frame = { &frame, (Object *)1 };
static Runtime runtime = { NULL, atom_table, 3 };
static Context context = { &runtime, { &context.link, &context.link } };

static int gone_inside(int value)
{
    return value + 1;
}

static int gone(int value)
{
    return gone_inside(value) * 2;
}

/// Its first instruction is none that the library does by itself.
__attribute__((naked)) static int gone_with_another_start(void)
{
    __asm__("xorl %eax, %eax\n addl $7, %eax\n ret");
}

static void gone_asked(Context *asking)
{
}

__attribute__((naked)) static void gone_with_a_breakpoint(void)
{
    __asm__("int3\n ret");
}

__attribute__((naked)) static int gone_in_storm(void)
{
    __asm__("movl $1, %eax\n ret");
}

__attribute__((naked)) static int gone_in_handler(void)
{
    __asm__("movl $1, %eax\n ret");
}

static int calls_what_is_gone(void)
{
    int sum = 0;
    int lost = 0;
    for (int i = 0; i < 3; i++) {
        errno = 1234;
        sum += gone(i);
        lost += errno != 1234;
        sum += gone_with_another_start();
    }
    printf("%d times errno was lost\n", lost);
    return sum;
}

static void asks(void)
{
    runtime.frame = &frame;
    function_code = (Code) { .name = 2, .file = 1, .line = 3, .column = 7 };
    gone_asked(&context);
    function_code = (Code) { .file = 1, .line = 1, .column = 2 };
    gone_asked(&context);
    function_code = (Code) { .file = 1, .line = 12, .column = 5 };
    gone_asked(&context);
}

static void note_trap(int number)
{
    traps++;
}

static void note_signal(int number)
{
    gone_in_handler();
    in_handler++;
}

static void *send_signals(void *to)
{
    while (!storm_is_over) {
        pthread_kill(*(pthread_t *)to, SIGUSR1);
        nanosleep(&(struct timespec) { .tv_nsec = 1000 }, NULL);
    }
    return NULL;
}

static int storm(void)
{
    struct sigaction action = { .sa_handler = note_signal, .sa_flags = SA_RESTART };
    sigaction(SIGUSR1, &action, NULL);
    pthread_t self = pthread_self();
    pthread_t sender;
    if (pthread_create(&sender, NULL, send_signals, &self))
        return 1;
    int sum = 0;
    while (sum < 3000 || in_handler < 3000)
        sum += gone_in_storm();
    storm_is_over = 1;
    pthread_join(sender, NULL);
    puts("the storm is over");
    return 0;
}

static int compare(const void *first, const void *second)
{
    uint32_t left = *(const uint32_t *)first;
    uint32_t right = *(const uint32_t *)second;
    return (left > right) - (left < right);
}

int main(int, char **);

/// Every function of the program is in the list: a call from one that is not would count as one from the function in front
/// of it.
static int write_list(const char *path)
{
    uint32_t gone_ones[] = { (uintptr_t)gone_inside, (uintptr_t)gone, (uintptr_t)gone_with_another_start, (uintptr_t)gone_asked, (uintptr_t)gone_with_a_breakpoint, (uintptr_t)gone_in_storm, (uintptr_t)gone_in_handler };
    uint32_t others[] = { (uintptr_t)calls_what_is_gone, (uintptr_t)asks, (uintptr_t)note_trap, (uintptr_t)note_signal, (uintptr_t)send_signals, (uintptr_t)storm, (uintptr_t)compare, (uintptr_t)write_list, (uintptr_t)main };
    enum { GONE = sizeof(gone_ones) / 4, ALL = GONE + sizeof(others) / 4 };
    printf("%x %x %x %x %x %lx %x\n", gone_ones[0], gone_ones[1], gone_ones[2], others[0], gone_ones[3], (uintptr_t)&module_text, gone_ones[4]);
    uint32_t sections[ALL];
    for (int i = 0; i < GONE; i++)
        sections[i] = gone_ones[i] * 2 + 1;
    for (int i = GONE; i < ALL; i++)
        sections[i] = others[i - GONE] * 2;
    qsort(sections, ALL, sizeof(*sections), compare);
    qsort(gone_ones, GONE, sizeof(*gone_ones), compare);
    uint32_t list[64];
    memcpy(list, "LOKMASHD", 8);
    int count = 2;
    list[count++] = 1;
    list[count++] = sections[0] / 2;
    list[count++] = (uintptr_t)&etext;
    list[count++] = ALL;
    list[count++] = GONE;
    list[count++] = 1;
    for (int i = 0; i < ALL; i++)
        list[count++] = sections[i];
    for (int i = 0; i < GONE; i++)
        list[count++] = gone_ones[i];
    list[count++] = (uintptr_t)&module_text;
    list[count++] = strlen(module_text);
    FILE *file = fopen(path, "wb");
    return !file || fwrite(list, 4, count, file) != (size_t)count || fclose(file);
}

int main(int argument_count, char **arguments)
{
    if (argument_count == 3 && !strcmp(arguments[1], "list"))
        return write_list(arguments[2]);
    if (argument_count == 2 && !strcmp(arguments[1], "storm"))
        return storm();
    if (argument_count == 2 && !strcmp(arguments[1], "early")) {
        printf("%d\n", gone_with_another_start());
        return 0;
    }
    if (argument_count == 5 && !strcmp(arguments[1], "blocked")) {
        sigset_t trap;
        sigemptyset(&trap);
        sigaddset(&trap, SIGTRAP);
        sigprocmask(SIG_BLOCK, &trap, NULL);
        setenv("LD_PRELOAD", arguments[2], 1);
        setenv("LOKMA_SHADOW", arguments[3], 1);
        setenv("LOKMA_SHADOW_OUT", arguments[4], 1);
        execv(arguments[0], (char *[]) { arguments[0], "early", NULL });
        return 1;
    }
    sigset_t all, before;
    sigfillset(&all);
    sigprocmask(SIG_SETMASK, &all, &before);
    printf("%d\n", calls_what_is_gone());
    sigprocmask(SIG_SETMASK, &before, NULL);
    asks();
    if (chdir("/"))
        return 1;
    runtime.frame = &no_frame;
    errno = 1234;
    char first = module_text[0];
    int lost = errno != 1234;
    printf("%c%.7s\n%d times errno was lost\n", first, module_text + 1, lost);
    signal(SIGTRAP, note_trap);
    raise(SIGTRAP);
    printf("%d of 1 signals\n", traps);
    fflush(stdout);
    pid_t child = vfork();
    if (!child) {
        signal(SIGTRAP, SIG_DFL);
        execve("/bin/true", (char *[]) { "true", NULL }, (char *[]) { NULL });
        _exit(1);
    }
    waitpid(child, NULL, 0);
    raise(SIGTRAP);
    printf("%d of 2 signals\n", traps);
    gone_with_a_breakpoint();
    printf("%d of 3 signals\n", traps);
    struct sigaction once = { .sa_handler = note_trap, .sa_flags = SA_RESETHAND };
    sigaction(SIGTRAP, &once, NULL);
    raise(SIGTRAP);
    struct sigaction now;
    sigaction(SIGTRAP, NULL, &now);
    printf("%d of 4 signals, %s\n", traps, now.sa_handler == SIG_DFL ? "then the default" : "the handler stays");
    printf("%s\n", getenv("LD_PRELOAD") || getenv("LOKMA_SHADOW") ? "shown" : "not shown");
    return 0;
}
