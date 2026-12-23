/// The program of `shadow.rs` beside this file. `shadow_program list <file>` writes the list for a shadow run of itself.
/// Compiled without optimization, so that every function stays one.
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern const char etext;
static const char *volatile module_text = "the text of a module";
static volatile sig_atomic_t traps;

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

static int calls_what_is_gone(void)
{
    int sum = 0;
    for (int i = 0; i < 3; i++)
        sum += gone(i) + gone_with_another_start();
    return sum;
}

static void note_trap(int number)
{
    traps++;
}

static int compare(const void *first, const void *second)
{
    uint32_t left = *(const uint32_t *)first;
    uint32_t right = *(const uint32_t *)second;
    return (left > right) - (left < right);
}

int main(int, char **);

static int write_list(const char *path)
{
    uint32_t gone_ones[] = { (uintptr_t)gone_inside, (uintptr_t)gone, (uintptr_t)gone_with_another_start };
    uint32_t others[] = { (uintptr_t)calls_what_is_gone, (uintptr_t)note_trap, (uintptr_t)compare, (uintptr_t)write_list, (uintptr_t)main };
    printf("%x %x %x %x %lx\n", gone_ones[0], gone_ones[1], gone_ones[2], others[0], (uintptr_t)&module_text);
    uint32_t sections[8];
    for (int i = 0; i < 3; i++)
        sections[i] = gone_ones[i] * 2 + 1;
    for (int i = 0; i < 5; i++)
        sections[3 + i] = others[i] * 2;
    qsort(sections, 8, sizeof(*sections), compare);
    qsort(gone_ones, 3, sizeof(*gone_ones), compare);
    uint32_t list[32];
    memcpy(list, "LOKMASHD", 8);
    int count = 2;
    list[count++] = 1;
    list[count++] = sections[0] / 2;
    list[count++] = (uintptr_t)&etext;
    list[count++] = 8;
    list[count++] = 3;
    list[count++] = 1;
    for (int i = 0; i < 8; i++)
        list[count++] = sections[i];
    for (int i = 0; i < 3; i++)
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
    sigset_t all, before;
    sigfillset(&all);
    sigprocmask(SIG_SETMASK, &all, &before);
    printf("%d\n", calls_what_is_gone());
    sigprocmask(SIG_SETMASK, &before, NULL);
    printf("%.8s\n", module_text);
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
    printf("%s\n", getenv("LD_PRELOAD") || getenv("LOKMA_SHADOW") ? "shown" : "not shown");
    return 0;
}
