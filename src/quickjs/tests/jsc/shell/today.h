//! For a unit against the quickjs.h of the tree as long as its JSValue is not the one of the borders: what of testing.h names no value. The words mean the same as there. When the new core has its
//! JSValue this file goes, and the unit includes testing.h.
#ifndef LOKMA_TEST_TODAY_H
#define LOKMA_TEST_TODAY_H
#include "quickjs.h"
#include <stdbool.h>
#include <stdint.h>

void Test_add(const char *name, void (*run)(void *a, void *b), void *a, void *b);
int Test_main(int argc, char **argv, void (*addAll)(void));
_Noreturn void Test_fail(const char *file, int line, const char *what);
#define CHECK(x) ((x) ? (void)0 : Test_fail(__FILE__, __LINE__, #x))
int Test_optLevel(void);
JSRuntime *Test_newVM(void);
void Test_installDollarVM(JSContext *ctx);
void Test_setDollarVM(const char *name, const void *function);
void Fuzz_configure(const char *specification);
void Test_setLibrary(const char *name);
#endif
