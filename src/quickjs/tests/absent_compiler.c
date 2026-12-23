#include "harness.h"
#include "../glue/absent_compiler.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkCallFrame nothing;

static void there_is_no_image(void)
{
    AbsentCompilerSlice image = { "image", 5 }, empty = { "", 0 };
    uint32_t admitted = 7;
    CHECK(!Bun__AOT__admittedCode(image, &admitted) && admitted == 7);
    CHECK(!Bun__AOT__admitsUnknownJavaScript(image) && !Bun__AOT__loadsCodeOutsideImage(image));
    CHECK(!Bun__AOT__omitsFunctionSource(image) && Bun__AOT__useImage(image, NULL, NULL) == 0);
    CHECK(!Bun__AOT__useNoImageOnThisThread(empty) && !Bun__AOT__mayHoldPathStartingWith(image));
    AbsentCompilerSlice code = Bun__AOT__imageCode();
    CHECK(code.data != NULL && code.length == 0);
    Bun__AOT__relocateImage(NULL, 0, 0);
    Bun__AOT__takePagesForTablesOfFirstThread();
    Bun__AOT__openNameWithoutImage(1, (const uint8_t *)"a", 1);
}

static void no_program_runs_compiled(void)
{
    static const uint8_t text[] = "/a.js";
    BunString path = { 0 };
    AbsentCompilerSlice start = { text, 5 };
    size_t addresses[2] = { 1, 2 };
    uint8_t buffer[8] = { 9 };
    CHECK(Bun__AOT__addressOfOffsetInCode(1) == 0);
    CHECK(Bun__AOT__describeAddresses(addresses, 2, buffer, sizeof(buffer)) == 0 && buffer[0] == 9);
    CHECK(!Bun__AOT__entryPointIsCommonJS(ctx) && !Bun__AOT__letsTestRunLoadAddon(ctx, &path));
    CHECK(!Bun__AOT__isLeftToCodeOutsideImage(&path, &path) && !Bun__isCompiledProgramFileInSomeForm(&path));
    CHECK(Bun__AOT__errorIfCodeOutsideImageIsRefused(ctx, 1, &path) == LK_EMPTY);
    CHECK(Bun__AOT__errorIfCompiledFileChangedOutOfSight(ctx, 1, &path) == LK_EMPTY);
    CHECK(Bun__AOT__errorIfHostObjectOutsideImageIsRefused(ctx, 1, &path) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    Bun__AOT__willRunPreloads(ctx);
    Bun__AOT__didRunPreloads(ctx);
    Bun__AOT__willReevaluateEntryPoint(ctx, &path);
    Bun__AOT__recordWorkerRunFromSource(ctx, &path);
    Bun__AOT__noteFirstLoadInEarlierProcess(ctx, start, true);
    Bun__AOT__forEachCountedFile(rt, NULL, NULL);
    Bun__AOT__forEachFilePathStartingWith(start, NULL, NULL);
    Bun__AOT__forEachFirstLoad(rt, NULL, NULL);
    Bun__AOT__listRefusedChanges();
    JSC__AOT__noteGlobalObjectStoodInForReceiverOfEvents(ctx);
    Bun__compiledProgramWillRunTextOfFile(ctx, &path);
}

static void nothing_is_recorded_for_the_compiler(void)
{
    CHECK(!Bun__AOT__recordsOrder());
    AbsentCompilerSlice sentence = Bun__AOT__startOrderRecording("/order");
    CHECK(sentence.length == strlen("Lokma has no ahead-of-time compiler") && !memcmp(sentence.data, "Lokma", 5));
    Bun__AOT__finishOrderRecording();
    Bun__AOT__setVerbose(true);
    CHECK(Bun__AOT__peakResidentMegabytesOfProcess() > 0);
}

static void no_bytecode_of_javascriptcore_is_made(void)
{
    uint8_t *bytecode = NULL;
    size_t size = 0, length = 9;
    void *handle = NULL;
    uint32_t numbers[4] = { 0 };
    uint64_t digest = 0;
    const uint8_t *text = (const uint8_t *)"x";
    BunString source = { 0 };
    CHECK(!Bun__generateInternalModuleBytecode(0, 0, &bytecode, &size, &handle, NULL));
    CHECK(!Bun__generateInternalModuleBytecodeFromSource(text, 1, text, 1, text, 1, 0, 0, &bytecode, &size, &handle, NULL));
    CHECK(Bun__builtinsSection(&length) != NULL && length == 0);
    CHECK(!Bun__BytecodeLinkEncoder__addInternalModule(NULL, 0, 0, NULL));
    CHECK(!Bun__BytecodeLinkEncoder__addInternalModuleFromSource(NULL, text, 1, text, 1, text, 1, 0, 0, NULL));
    CHECK(!Bun__BytecodeLinkEncoder__finish(NULL, &bytecode, &size, &handle, numbers, 1, numbers, numbers, numbers, numbers));
    Bun__BytecodeLinkEncoder__destroy(NULL);
    Bun__EncoderStringTable__serialize(NULL, &digest, 1, NULL, NULL);
    Bun__EncoderStringTable__destroy(NULL);
    Bun__DecoderStringTable__install(rt, text, 1);
    Bun__BytecodeOrder__enableRecording(rt);
    Bun__BytecodeOrder__enableRecording(rt);
    Bun__BytecodeOrder__setLinkedPayload(rt, text, 1, numbers, 1);
    Bun__BytecodeOrder__takeRecording(NULL, NULL);
    CHECK(!Bun__BytecodeOrder__digestInternalModule(rt, 0, (uint8_t *)numbers, 1, 0, &digest, numbers));
    CHECK(!Bun__BytecodeOrder__digestModule(rt, &source, &source, false, (uint8_t *)numbers, 1, 0, &digest, numbers));
    CHECK(bytecode == NULL && size == 0 && digest == 0);
}

static bool throws_the_sentence(LkValue result, const char *start)
{
    if (result != LK_EMPTY || !JS_HasException(ctx))
        return false;
    JSValue error = JS_GetException(ctx);
    give("thrown", lk_peek(error));
    JS_FreeValue(ctx, error);
    give("start", lk_own(ctx, JS_NewString(ctx, start)));
    return holds("thrown instanceof Error && thrown.message.startsWith(start)");
}

static void the_natives_of_the_compiler_throw(void)
{
    const char *none = "Lokma has no ahead-of-time compiler";
    CHECK(throws_the_sentence(jsFunction_aotBuiltinEntries(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsFunction_aotBuiltinMismatches(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsFunction_aotBuiltinValue(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsFunction_aotNameClass(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsFunction_aotRunEveryLibraryModule(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsFunction_describeRejectedValuesWithoutScript(ctx, &nothing), none));
    CHECK(throws_the_sentence(jsInternalModuleBytecode(ctx, &nothing), "Lokma compiles Bun's modules when it is built"));
}

RUN_TESTS(
    { "there is no image", there_is_no_image },
    { "no program runs compiled", no_program_runs_compiled },
    { "nothing is recorded for the compiler", nothing_is_recorded_for_the_compiler },
    { "no bytecode of JavaScriptCore is made", no_bytecode_of_javascriptcore_is_made },
    { "the natives of the compiler throw", the_natives_of_the_compiler_throw })
