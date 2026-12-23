/// Lokma has no ahead-of-time compiler and makes no JavaScriptCore bytecode. These are the answers Bun's code gets where it asks for one: there is
/// no image, no table of built-ins and no bytecode of Bun's modules, so Bun goes the way that it goes without them. They stand where
/// src/jsc/bindings/BunCompiledModules.cpp, the bytecode functions of src/jsc/bindings/ZigSourceProvider.cpp and InternalModuleRegistry.cpp and
/// the functions of InternalForTesting.cpp about the compiler stood.

#include "../builtins.h"

#include <stdio.h>
#include <sys/resource.h>

/// `bun_core::ffi::FfiSlice`, and `Bytes` of src/jsc/compiled_program.rs.
typedef struct AbsentCompilerSlice {
    const void *data;
    size_t length;
} AbsentCompilerSlice;

size_t Bun__AOT__addressOfOffsetInCode(size_t offset)
{
    return 0;
}

bool Bun__AOT__admitsUnknownJavaScript(AbsentCompilerSlice image)
{
    return false;
}

/// False: the bytes have no header of an image.
bool Bun__AOT__admittedCode(AbsentCompilerSlice image, uint32_t *admitted)
{
    return false;
}

/// Nothing is written: no address lies in compiled code.
size_t Bun__AOT__describeAddresses(const size_t *addresses, size_t count, uint8_t *buffer, size_t capacity)
{
    return 0;
}

void Bun__AOT__didRunPreloads(JSContext *ctx)
{
}

bool Bun__AOT__entryPointIsCommonJS(JSContext *ctx)
{
    return false;
}

LkValue Bun__AOT__errorIfCodeOutsideImageIsRefused(JSContext *ctx, uint16_t code, const BunString *path)
{
    return LK_EMPTY;
}

LkValue Bun__AOT__errorIfCompiledFileChangedOutOfSight(JSContext *ctx, uint16_t code, const BunString *path)
{
    return LK_EMPTY;
}

LkValue Bun__AOT__errorIfHostObjectOutsideImageIsRefused(JSContext *ctx, uint16_t code, const BunString *path)
{
    return LK_EMPTY;
}

void Bun__AOT__finishOrderRecording(void)
{
}

void Bun__AOT__forEachCountedFile(JSRuntime *rt, void *context, void *each)
{
}

void Bun__AOT__forEachFilePathStartingWith(AbsentCompilerSlice start, void *context, void *each)
{
}

void Bun__AOT__forEachFirstLoad(JSRuntime *rt, void *context, void *each)
{
}

AbsentCompilerSlice Bun__AOT__imageCode(void)
{
    return (AbsentCompilerSlice){ "", 0 };
}

bool Bun__AOT__isLeftToCodeOutsideImage(const BunString *specifier, const BunString *directory_of_importer)
{
    return false;
}

bool Bun__AOT__letsTestRunLoadAddon(JSContext *ctx, const BunString *path)
{
    return false;
}

void Bun__AOT__listRefusedChanges(void)
{
}

bool Bun__AOT__loadsCodeOutsideImage(AbsentCompilerSlice image)
{
    return false;
}

bool Bun__AOT__mayHoldPathStartingWith(AbsentCompilerSlice start)
{
    return false;
}

void Bun__AOT__noteFirstLoadInEarlierProcess(JSContext *ctx, AbsentCompilerSlice path, bool was_synchronous)
{
}

bool Bun__AOT__omitsFunctionSource(AbsentCompilerSlice image)
{
    return false;
}

void Bun__AOT__openNameWithoutImage(uint32_t holder, const uint8_t *name, size_t length)
{
}

size_t Bun__AOT__peakResidentMegabytesOfProcess(void)
{
    struct rusage usage;
    return getrusage(RUSAGE_SELF, &usage) == 0 ? (size_t)usage.ru_maxrss / 1024 : 0;
}

void Bun__AOT__recordWorkerRunFromSource(JSContext *ctx, const BunString *path)
{
}

bool Bun__AOT__recordsOrder(void)
{
    return false;
}

void Bun__AOT__relocateImage(uint8_t *image, size_t size, uint64_t address)
{
}

void Bun__AOT__setVerbose(bool is_verbose)
{
}

/// The sentence why nothing is recorded.
AbsentCompilerSlice Bun__AOT__startOrderRecording(const char *path)
{
    static const char sentence[] = "Lokma has no ahead-of-time compiler";
    return (AbsentCompilerSlice){ sentence, sizeof(sentence) - 1 };
}

void Bun__AOT__takePagesForTablesOfFirstThread(void)
{
}

/// 0 is `ImageVerdict::Unsupported`: an executable that holds compiled code ends with the sentence for it.
uint32_t Bun__AOT__useImage(AbsentCompilerSlice image, const void *file, const uint8_t *identity)
{
    return 0;
}

bool Bun__AOT__useNoImageOnThisThread(AbsentCompilerSlice specifier)
{
    return false;
}

void Bun__AOT__willReevaluateEntryPoint(JSContext *ctx, const BunString *path)
{
}

void Bun__AOT__willRunPreloads(JSContext *ctx)
{
}

void JSC__AOT__noteGlobalObjectStoodInForReceiverOfEvents(JSContext *ctx)
{
}

void Bun__compiledProgramWillRunTextOfFile(JSContext *ctx, const BunString *path)
{
}

bool Bun__isCompiledProgramFileInSomeForm(const BunString *path)
{
    return false;
}

/// The bundler asks for these only to make JavaScriptCore bytecode of Bun's modules, which it does not do with quickjs-ng. False is its "no
/// bytecode could be made".
bool Bun__generateInternalModuleBytecode(uint32_t id, uint32_t depth, uint8_t **bytecode, size_t *size, void **handle, void *external_strings)
{
    return false;
}

bool Bun__generateInternalModuleBytecodeFromSource(const uint8_t *text, size_t text_length, const uint8_t *name, size_t name_length,
    const uint8_t *url, size_t url_length, uint32_t source_stamp, uint32_t depth, uint8_t **bytecode, size_t *size, void **handle,
    void *external_strings)
{
    return false;
}

/// No bytes: this executable carries no table of Bun's modules for another build to read.
const uint8_t *Bun__builtinsSection(size_t *length)
{
    *length = 0;
    return (const uint8_t *)"";
}

bool Bun__BytecodeLinkEncoder__addInternalModule(void *encoder, uint32_t id, uint32_t depth, const void *names)
{
    return false;
}

bool Bun__BytecodeLinkEncoder__addInternalModuleFromSource(void *encoder, const uint8_t *text, size_t text_length, const uint8_t *name,
    size_t name_length, const uint8_t *url, size_t url_length, uint32_t source_stamp, uint32_t depth, const void *names)
{
    return false;
}

void Bun__BytecodeLinkEncoder__destroy(void *encoder)
{
}

bool Bun__BytecodeLinkEncoder__finish(void *encoder, uint8_t **bytecode, size_t *size, void **handle, uint32_t *entry_offsets, size_t entry_offset_count,
    uint32_t *region_ends, uint32_t *named_hot_functions, uint32_t *placed_hot_functions, uint32_t *functions_without_name)
{
    return false;
}

void Bun__EncoderStringTable__destroy(void *table)
{
}

/// The table is empty: quickjs bytecode holds its own strings.
void Bun__EncoderStringTable__serialize(void *table, const uint64_t *hot_string_hashes, size_t hot_string_hash_count, void *context, void *append)
{
}

void Bun__DecoderStringTable__install(JSRuntime *rt, const uint8_t *bytes, size_t length)
{
}

/// `BUN_BYTECODE_ORDER_OUT` in a compiled program: quickjs-ng does not tell which functions of the bytecode ran.
void Bun__BytecodeOrder__enableRecording(JSRuntime *rt)
{
    static bool said;
    if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED))
        fputs("warn: BUN_BYTECODE_ORDER_OUT: Lokma records no order of bytecode\n", stderr);
}

void Bun__BytecodeOrder__setLinkedPayload(JSRuntime *rt, const uint8_t *payload, size_t size, const uint32_t *region_ends, size_t region_count)
{
}

/// The receiver is not called: nothing was recorded.
void Bun__BytecodeOrder__takeRecording(void *context, void *take)
{
}

bool Bun__BytecodeOrder__digestInternalModule(JSRuntime *rt, uint32_t id, uint8_t *bytecode, size_t size, uint32_t entry_offset, uint64_t *digest,
    uint32_t *code_blocks)
{
    return false;
}

bool Bun__BytecodeOrder__digestModule(JSRuntime *rt, const BunString *source, const BunString *origin_path, bool is_module, uint8_t *bytecode,
    size_t size, uint32_t entry_offset, uint64_t *digest, uint32_t *code_blocks)
{
    return false;
}

static LkValue absent_compiler_throw(JSContext *ctx, const char *sentence)
{
    JS_ThrowPlainError(ctx, "%s", sentence);
    return LK_EMPTY;
}

#define ABSENT_COMPILER_NATIVE(name)                                                     \
    LkValue name(JSContext *ctx, LkCallFrame *frame)                                     \
    {                                                                                    \
        return absent_compiler_throw(ctx, "Lokma has no ahead-of-time compiler");        \
    }

ABSENT_COMPILER_NATIVE(jsFunction_aotBuiltinEntries)
ABSENT_COMPILER_NATIVE(jsFunction_aotBuiltinMismatches)
ABSENT_COMPILER_NATIVE(jsFunction_aotBuiltinValue)
ABSENT_COMPILER_NATIVE(jsFunction_aotNameClass)
ABSENT_COMPILER_NATIVE(jsFunction_aotRunEveryLibraryModule)
ABSENT_COMPILER_NATIVE(jsFunction_describeRejectedValuesWithoutScript)

/// `internalModuleBytecode` of `bun:internal-for-testing`.
LkValue jsInternalModuleBytecode(JSContext *ctx, LkCallFrame *frame)
{
    return absent_compiler_throw(ctx, "Lokma compiles Bun's modules when it is built, it makes no bytecode of them at run time");
}
