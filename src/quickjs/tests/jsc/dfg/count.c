/// count <program> <arguments>: runs it and writes instructions, cycles (of the program itself, without the system) and milliseconds of the processor to the file COUNT names. No right is needed for that.
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
static int counter(uint64_t what)
{
    struct perf_event_attr a = { .type = PERF_TYPE_HARDWARE, .size = sizeof a, .config = what, .disabled = 1, .inherit = 1, .enable_on_exec = 1, .exclude_kernel = 1, .exclude_hv = 1 };
    return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
int main(int argc, char **argv)
{
    const int files[2] = { counter(PERF_COUNT_HW_INSTRUCTIONS), counter(PERF_COUNT_HW_CPU_CYCLES) };
    const pid_t child = argc > 1 ? fork() : -1;
    if (!child) {
        execvp(argv[1], argv + 1);
        _exit(127);
    }
    int status = 1;
    waitpid(child, &status, 0);
    uint64_t values[2] = { 0, 0 };
    for (int i = 0; i < 2; i++)
        if (files[i] < 0 || read(files[i], &values[i], sizeof values[i]) != sizeof values[i])
            values[i] = 0;
    struct rusage used;
    getrusage(RUSAGE_CHILDREN, &used);
    FILE *to = fopen(getenv("COUNT") ? getenv("COUNT") : "/dev/stderr", "w");
    fprintf(to, "%llu\t%llu\t%.2f\n", (unsigned long long)values[0], (unsigned long long)values[1], used.ru_utime.tv_sec * 1e3 + used.ru_utime.tv_usec / 1e3);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
