//! The half of the unit shell that needs an engine: Test_newVM and $vm. It is compiled against the quickjs.h of the tree, whose JSValue is not yet the one of the borders, so it does not
//! include testing.h. run.sh takes it and the engine in for a unit that names one of these functions.
#include "quickjs.h"
#include "private.h"

#include <string.h>

#define MOST_FUNCTIONS 64
static JSCFunction *given[MOST_FUNCTIONS];

static void freeVM(void *vm) { JS_FreeRuntime(vm); }

JSRuntime *Test_newVM(void)
{
    JSRuntime *vm = JS_NewRuntime();
    if (!vm)
        Shell_refuse("no memory for a VM");
    Shell_keep(vm, freeVM);
    return vm;
}

static JSValue fuzzCounts(JSContext *ctx)
{
    JSValue result = JS_NewObject(ctx);
    for (int i = 0; i < Shell_fuzzPoints() && !JS_IsException(result); i++) {
        if (JS_SetPropertyStr(ctx, result, Shell_fuzzName(i), JS_NewInt64(ctx, Shell_fuzzCount(i))) < 0) {
            JS_FreeValue(ctx, result);
            return JS_EXCEPTION;
        }
    }
    return result;
}

static JSValue call(JSContext *ctx, JSValueConst thisValue, int argc, JSValueConst *argv, int number)
{
    const char *name = Shell_dollarVMNames[number];
    if (given[number])
        return given[number](ctx, thisValue, argc, argv);
    if (!strcmp(name, "gc")) {
        JS_RunGC(JS_GetRuntime(ctx));
        return JS_UNDEFINED;
    }
    if (!strcmp(name, "fuzzCounts"))
        return fuzzCounts(ctx);
    if (!strcmp(name, "dfgTrue") || !strcmp(name, "ftlTrue"))
        return JS_FALSE;
    Shell_dollarVMStandInDied(name, number);
}

void Test_setDollarVM(const char *name, const void *function)
{
    if (Shell_dollarVMCount > MOST_FUNCTIONS)
        Shell_refuse("$vm has more functions than vm.c has room for");
    if (Shell_runsBesideOthers())
        Shell_refuse("$vm.%s: functions are of the whole process. Give them in addAll, or run with TEST_THREADS=1", name);
    for (int i = 0; i < Shell_dollarVMCount; i++) {
        if (!strcmp(Shell_dollarVMNames[i], name)) {
            given[i] = (JSCFunction *)function;
            return;
        }
    }
    Shell_refuse("$vm has no function \"%s\": DOLLAR_VM of testing.h names them", name);
}

void Test_installDollarVM(JSContext *ctx)
{
    if (Shell_dollarVMCount > MOST_FUNCTIONS)
        Shell_refuse("$vm has more functions than vm.c has room for");
    JSValue dollar = JS_NewObject(ctx), global = JS_GetGlobalObject(ctx);
    if (JS_IsException(dollar) || JS_IsException(global))
        Shell_refuse("$vm cannot be made");
    for (int i = 0; i < Shell_dollarVMCount; i++) {
        const char *name = Shell_dollarVMNames[i];
        JSValue fn = JS_NewCFunctionMagic(ctx, call, name, 0, JS_CFUNC_generic_magic, i);
        if (JS_IsException(fn) || JS_SetPropertyStr(ctx, dollar, name, fn) < 0)
            Shell_refuse("$vm.%s cannot be made", name);
    }
    if (JS_SetPropertyStr(ctx, global, "$vm", dollar) < 0)
        Shell_refuse("$vm cannot be put on the global object");
    JS_FreeValue(ctx, global);
}
