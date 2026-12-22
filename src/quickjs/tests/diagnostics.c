#include "harness.h"
#include "../glue/diagnostics.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkValue hook = LK_EMPTY;
static int asked;

LkValue Bun__diagnosticsHook(JSContext *context, uint8_t which)
{
    CHECK(context == ctx);
    asked = which;
    return hook;
}

static uint32_t type;
static LkValue printed[DIAGNOSTICS_PRINTED_LIMIT];
static size_t printed_count;

static bool publish(uint32_t given, uint32_t level, const char *arguments)
{
    LkValue array = js(arguments);
    LkValue values[8];
    int64_t count;
    JS_GetLength(ctx, lk_decode(array), &count);
    for (int i = 0; i < count; i++)
        values[i] = lk_own(ctx, JS_GetPropertyUint32(ctx, lk_decode(array), i));
    type = given;
    printed_count = 1000;
    asked = -1;
    return publishConsoleCall(ctx, &type, level, values, count, printed, &printed_count);
}

static void without_subscribers(void)
{
    hook = LK_EMPTY;
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]") && asked == 0);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_INFO, "[1]") && asked == 1);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_DEBUG, "[1]") && asked == 2);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_WARNING, "[1]") && asked == 3);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_ERROR, "[1]") && asked == 4);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_ASSERT, DIAGNOSTICS_LEVEL_ERROR, "[1]") && asked == 3);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TRACE, DIAGNOSTICS_LEVEL_LOG, "[1]") && asked == 4);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_DIR, DIAGNOSTICS_LEVEL_LOG, "[1]") && asked == -1);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_START_GROUP, DIAGNOSTICS_LEVEL_LOG, "[]") && asked == -1);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TABLE, DIAGNOSTICS_LEVEL_LOG, "[{}]") && asked == -1);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TABLE, DIAGNOSTICS_LEVEL_LOG, "[]") && asked == -1);
}

static void tells_what_was_called(void)
{
    hook = js("(function (...all) { globalThis.heard = all; })");
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1, '\\u4e16']"));
    CHECK(holds("heard.length === 2 && Array.isArray(heard[0]) && heard[0].join() === '1,\\u4e16' && heard[1] === undefined"));
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TABLE, DIAGNOSTICS_LEVEL_LOG, "['a', 'b']"));
    CHECK(holds("heard[0].join() === 'a' && heard[1] === 'table'"));
    CHECK(!publish(DIAGNOSTICS_MESSAGE_ASSERT, DIAGNOSTICS_LEVEL_LOG, "[]"));
    CHECK(holds("heard[0].length === 0 && heard[1] === 'assert'"));
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TRACE, DIAGNOSTICS_LEVEL_LOG, "[7]"));
    CHECK(holds("heard.length === 3 && heard[1] === 'trace' && heard[2] === undefined"));
    CHECK(!JS_HasException(ctx));
}

static LkValue trace_here(JSContext *context, LkCallFrame *frame)
{
    CHECK(context == ctx && frame->argc == 0);
    CHECK(!publish(DIAGNOSTICS_MESSAGE_TRACE, DIAGNOSTICS_LEVEL_LOG, "[7]"));
    return LK_UNDEFINED;
}

static void trace_tells_which_function_was_called(void)
{
    hook = js("(function (...all) { globalThis.heard = all; })");
    give("traceHere", lk_own(ctx, lk_new_host_function(ctx, "traceHere", 0, trace_here, false)));
    CHECK(holds("(function caller() { traceHere(); })(), heard.length === 3 && heard[2] === traceHere"));
    CHECK(!JS_HasException(ctx));
}

static void prints_what_a_subscriber_made(void)
{
    hook = js("(function (values, method) { values.push(method ?? 'x'); return values; })");
    CHECK(publish(DIAGNOSTICS_MESSAGE_START_GROUP, DIAGNOSTICS_LEVEL_LOG, "[1]"));
    CHECK(type == DIAGNOSTICS_MESSAGE_START_GROUP && printed_count == 2);
    give("second", printed[1]);
    CHECK(holds("second === 'x'"));
    CHECK(publish(DIAGNOSTICS_MESSAGE_TRACE, DIAGNOSTICS_LEVEL_LOG, "[{}]"));
    CHECK(type == DIAGNOSTICS_MESSAGE_LOG && printed_count == 2);

    hook = js("(function () { return []; })");
    CHECK(publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]") && printed_count == 1);
    give("empty", printed[0]);
    CHECK(holds("empty === ''"));
    CHECK(publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[]") && printed_count == 0);

    hook = js("(function () { return Array(300).fill(0); })");
    CHECK(publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]") && printed_count == DIAGNOSTICS_PRINTED_LIMIT);
}

static void reads_the_length_before_every_element(void)
{
    hook = js("(function () { return Object.defineProperty(['a', 'b', 'c'], 0, { get() { this.length = 1; return 'a'; } }); })");
    CHECK(publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]") && printed_count == 1);
    hook = js("(function () { return Object.defineProperty(['a', 'b', 'c'], 0, { get() { this.push('d'); return 'a'; } }); })");
    CHECK(publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]") && printed_count == 4);
    give("pushed", printed[3]);
    CHECK(holds("pushed === 'd'"));
}

static void a_subscriber_fails(void)
{
    hook = js("(function () { throw new TypeError('no'); })");
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]"));
    CHECK(threw("TypeError"));
    hook = js("(function () { return { length: 2, 0: 1, get 1() { throw new RangeError('no'); } }; })");
    CHECK(!publish(DIAGNOSTICS_MESSAGE_LOG, DIAGNOSTICS_LEVEL_LOG, "[1]"));
    CHECK(threw("RangeError"));
}

RUN_TESTS(
    { "without subscribers", without_subscribers },
    { "tells what was called", tells_what_was_called },
    { "trace tells which function was called", trace_tells_which_function_was_called },
    { "prints what a subscriber made", prints_what_a_subscriber_made },
    { "reads the length before every element", reads_the_length_before_every_element },
    { "a subscriber fails", a_subscriber_fails })
