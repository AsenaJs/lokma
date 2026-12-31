//! What the files of the unit shell ask of each other. A test includes testing.h alone.
#ifndef LOKMA_TEST_SHELL_PRIVATE_H
#define LOKMA_TEST_SHELL_PRIVATE_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>

#define SHELL_STAND_IN_EXIT 70

bool Shell_wait(pid_t process, int *status);
void Shell_temporaryFile(char *path, size_t size);
const char *Shell_executable(const char *argument);
bool Shell_runsBesideOthers(void);
/// Kept until the test that made it has passed; a VM of a failed test is left alone.
void Shell_keep(void *vm, void (*release)(void *vm));
_Noreturn void Shell_standInDied(int operation);
_Noreturn void Shell_dollarVMStandInDied(const char *name, int number);
_Noreturn void Shell_refuse(const char *format, ...) __attribute__((format(printf, 1, 2)));

extern const char *const Shell_dollarVMNames[];
extern const int Shell_dollarVMCount;
int Shell_fuzzPoints(void);
const char *Shell_fuzzName(int point);
uint32_t Shell_fuzzCount(int point);
#endif
