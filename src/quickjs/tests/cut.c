#include "harness.h"
#include "../glue/cut.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static uint8_t *compile(const char *source, size_t *size, char *error, size_t error_size)
{
    size_t length = strlen(source);
    char *text = strdup(source);
    uint8_t *bytes = lokma_cut_compile(text, length, "node:test", size, error, error_size);
    free(text);
    return bytes;
}

static void a_text_becomes_bytes_that_the_engine_runs(void)
{
    char error[128] = "";
    size_t size = 0;
    uint8_t *bytes = compile("(function () { return 6 * 7; })", &size, error, sizeof(error));
    CHECK(bytes != NULL);
    CHECK(error[0] == '\0');
    if (!bytes)
        return;
    JSValue code = JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_BYTECODE);
    free(bytes);
    CHECK(!JS_IsException(code));
    give("made", lk_own(ctx, JS_EvalFunction(ctx, code)));
    CHECK(holds("made() === 42"));
}

static void a_text_that_does_not_compile_gives_the_reason(void)
{
    char error[128] = "";
    size_t size = 0;
    CHECK(compile("(function (", &size, error, sizeof(error)) == NULL);
    CHECK(strstr(error, "SyntaxError") != NULL);
}

static void the_reason_is_cut_off_at_the_size_given(void)
{
    char error[8];
    size_t size = 0;
    memset(error, 'x', sizeof(error));
    CHECK(compile("(function (", &size, error, 4) == NULL);
    CHECK(strlen(error) == 3);
    CHECK(!memcmp(error + 4, "xxxx", 4));
}

static void what_was_left_out_throws_with_its_name(void)
{
    CutThrown thrown = lokma_cut_throw(ctx, NULL, "Bun.serve");
    CHECK(thrown.value == LK_EMPTY && thrown.tag == JS_TAG_EXCEPTION);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'Bun.serve was left out of this executable'"));
    CHECK(lokma_cut_throw(ctx, NULL, "Bun.serve\tp:Bun.serve").value == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(holds("thrown.message === 'Bun.serve was left out of this executable. To keep it, build with --keep=p:Bun.serve'"));
}

RUN_TESTS({ "a text becomes bytes that the engine runs", a_text_becomes_bytes_that_the_engine_runs },
          { "a text that does not compile gives the reason", a_text_that_does_not_compile_gives_the_reason },
          { "the reason is cut off at the size given", the_reason_is_cut_off_at_the_size_given },
          { "what was left out throws with its name", what_was_left_out_throws_with_its_name })
