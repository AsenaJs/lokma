#include "harness.h"
#include "../glue/absent_natives.c"

#include <sys/wait.h>
#include <unistd.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

JSValue lk_test_module(JSContext *realm, JSValueConst filename)
{
    JSValue module = JS_NewObject(realm);
    JS_SetPropertyStr(realm, module, "file", JS_DupValue(realm, filename));
    return module;
}

static LkValue call(LkHostFunction *native, LkValue argument)
{
    LkCallFrame frame = { .ctx = ctx, .callee = LK_UNDEFINED, .this_value = LK_UNDEFINED, .new_target = LK_UNDEFINED, .argc = 1, .argv = &argument };
    return native(ctx, &frame);
}

static LkCallFrame nothing;

static void require_of_bun_test_answers_the_test_module(void)
{
    give("made", call(jsFunctionRequireTestModule, js("'/a.test.js'")));
    CHECK(holds("made.file === '/a.test.js'"));
    give("made", jsFunctionRequireTestModule(ctx, &nothing));
    CHECK(holds("made.file === undefined"));
}

static void a_function_of_javascript_knows_its_lines(void)
{
    CHECK(call(jsSourceHasLineStarts, js("(function () {})")) == LK_TRUE);
    CHECK(call(jsSourceHasLineStarts, js("(async () => 1)")) == LK_TRUE);
    CHECK(call(jsSourceHasLineStarts, js("(function* () {})")) == LK_TRUE);
    CHECK(call(jsSourceHasLineStarts, js("Math.max")) == LK_UNDEFINED);
    CHECK(call(jsSourceHasLineStarts, js("(function () {}).bind(null)")) == LK_UNDEFINED);
    CHECK(call(jsSourceHasLineStarts, js("({})")) == LK_UNDEFINED);
    CHECK(jsSourceHasLineStarts(ctx, &nothing) == LK_UNDEFINED);
}

static void the_sanitizer_reports_the_read_of_freed_memory(void)
{
#if __has_feature(address_sanitizer)
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        freopen("/dev/null", "w", stderr);
        jsFunction_readFreedStringUnderASAN(ctx, &nothing);
        _exit(0);
    }
    int status = 0;
    CHECK(child > 0 && waitpid(child, &status, 0) == child && status != 0);
#else
    CHECK(jsFunction_readFreedStringUnderASAN(ctx, &nothing) == LK_UNDEFINED);
#endif
}

static void there_are_no_domains_of_memory(void)
{
    CHECK(call(jsFunction_bytesAreInDedicatedRange, js("new Uint8Array(4)")) == LK_FALSE);
    CHECK(call(jsFunction_nativeBlockIsInDedicatedRange, js("64")) == LK_FALSE);
    CHECK(call(jsFunction_nativeBlockIsInDedicatedRange, js("-1")) == LK_EMPTY && threw("RangeError"));
    CHECK(jsFunction_nativeBlockIsInDedicatedRange(ctx, &nothing) == LK_EMPTY && threw("RangeError"));
    CHECK(call(jsFunction_nativeBlockIsInDedicatedRange, js("({ valueOf() { throw new TypeError('no') } })")) == LK_EMPTY && threw("TypeError"));
    give("made", jsFunction_domainsOfAllocators(ctx, &nothing));
    CHECK(holds("Object.keys(made).length === 0"));
    CHECK(jsFunction_cellsAmongOtherKinds(ctx, &nothing) == LK_UNDEFINED);
    CHECK(jsFunction_domainOfBytes(ctx, &nothing) == LK_EMPTY && threw("Error"));
    CHECK(jsFunction_addressOfPart(ctx, &nothing) == LK_EMPTY && threw("Error"));
    JSC__SourceProvider__deref(NULL);
}

RUN_TESTS(
    { "require of bun:test answers the test module", require_of_bun_test_answers_the_test_module },
    { "a function of JavaScript knows its lines", a_function_of_javascript_knows_its_lines },
    { "the sanitizer reports the read of freed memory", the_sanitizer_reports_the_read_of_freed_memory },
    { "there are no domains of memory", there_are_no_domains_of_memory })
