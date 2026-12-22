#include "harness.h"
#include "../glue/testing.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void tells_how_a_text_is_stored(void)
{
    give("internals", createJSCTestingHelpers(ctx));
    CHECK(holds("Object.keys(internals).join() === 'isUTF16String,isLatin1String,rawCellAddress,collectSyncWithoutSweep,isLiveCellAtRawAddress,jitTierOf'"));
    CHECK(holds("internals.isLatin1String('a\\u00e9') && !internals.isUTF16String('a\\u00e9') && internals.isUTF16String('\\u4e2d') && !internals.isLatin1String('\\u4e2d')"));
    js("internals.isLatin1String(1)");
    CHECK(threw("TypeError") && holds("thrown.message === 'Expected a string'"));
    js("internals.isUTF16String()");
    CHECK(threw("TypeError"));
    CHECK(holds("internals.jitTierOf(() => 1) === 'LLInt' && internals.jitTierOf(Math.max) === undefined && internals.jitTierOf(1) === undefined"));
}

static void knows_which_objects_are_alive(void)
{
    js("globalThis.kept = {}; globalThis.address = internals.rawCellAddress(kept)");
    CHECK(holds("typeof address === 'bigint' && internals.isLiveCellAtRawAddress(address) && internals.rawCellAddress(1) === undefined"));
    CHECK(holds("(() => { const ring = {}; ring.ring = ring; address = internals.rawCellAddress(ring); return internals.isLiveCellAtRawAddress(address) && ring.ring === ring })()"));
    CHECK(holds("internals.collectSyncWithoutSweep() === undefined && !internals.isLiveCellAtRawAddress(address) && !internals.isLiveCellAtRawAddress(0n)"));
    js("internals.isLiveCellAtRawAddress({})");
    CHECK(threw("SyntaxError"));
    js("internals = kept = address = undefined");
}

static void does_nothing(void)
{
    give("noOp", createNoOpForTesting(ctx));
    CHECK(holds("Object.getPrototypeOf(noOp) === null && noOp.function() === undefined && noOp.callback(() => 5) === 5 && noOp.getterSetter === undefined"));
    js("noOp.getterSetter = 1");
    CHECK(holds("noOp.getterSetter === undefined && Object.keys(noOp).join() === 'function,callback,getterSetter'"));
    js("noOp.callback(1)");
    CHECK(threw("TypeError"));
    give("frame", createNativeFrameForTesting(ctx));
    CHECK(holds("frame.name === 'nativeFrameForTesting' && frame.length === 1 && frame(() => 3) === 3"));
    js("frame()");
    CHECK(threw("TypeError") && holds("thrown.message === 'nativeFrameForTesting needs a function to call'"));
    give("sourceType", createIsolatedModuleCacheSourceTypeForTesting(ctx));
    CHECK(holds("sourceType('/a.ts') === null && sourceType() === null"));
    js("sourceType(Symbol('a'))");
    CHECK(threw("TypeError"));
    js("sourceType({ toString() { throw new RangeError('asked') } })");
    CHECK(threw("RangeError") && holds("thrown.message === 'asked'"));
    CHECK(jsFunction_isASANEnabled(ctx, NULL) == LK_TRUE);
}

RUN_TESTS(
    { "tells how a text is stored", tells_how_a_text_is_stored },
    { "knows which objects are alive", knows_which_objects_are_alive },
    { "does nothing", does_nothing })
