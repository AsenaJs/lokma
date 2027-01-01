/// The first bytes of a place of FTL. From the behaviour of bytecode/InlineAccess.cpp of JavaScriptCore (two-clause BSD), without the function that prints the sizes.
#include "InlineAccess.h"
#include "InlineCacheWanted.h"
#include "AssemblyHelpers.h"
#include "LinkBuffer.h"
#include "ScratchRegisterAllocator.h"
#include "StringImpl.h"
#include <stdlib.h>

static RepatchingPropertyInlineCache *repatchingOf(PropertyInlineCache *cache) { return cache->isRepatching && PropertyInlineCache_hasConstantIdentifier(cache->accessType) ? (RepatchingPropertyInlineCache *)cache : NULL; }
static const RepatchingPropertyInlineCache *readRepatching(const PropertyInlineCache *cache) { return cache->isRepatching ? (const RepatchingPropertyInlineCache *)cache : NULL; }

/// The code of `jit` in the place of what stands there; the rest becomes nops. False: it is too long, and nothing has changed.
static bool linkCodeInline(const char *name, MacroAssembler *jit, RepatchingPropertyInlineCache *cache)
{
    LinkBuffer *link = LinkBuffer_newRewriting(jit, cache->startLocation, (size_t)(cache->doneLocation - cache->startLocation), Profile_InlineCache);
    if (!link)
        return false;
    LinkBuffer_finalizeCode(link, name);
    return true;
}
/// A register that nobody has, or InvalidReg.
static GPRReg scratchRegisterOf(const RepatchingPropertyInlineCache *cache)
{
    ScratchRegisterAllocator a = { .usedRegisters = cache->usedRegisters };
    const PropertyInlineCacheRegisters *r = &cache->registers;
    ScratchRegisterAllocator_lock(&a, r->baseGPR), ScratchRegisterAllocator_lock(&a, r->valueGPR), ScratchRegisterAllocator_lock(&a, r->extraGPR);
    ScratchRegisterAllocator_lock(&a, r->extra2GPR), ScratchRegisterAllocator_lock(&a, r->propertyCacheGPR), ScratchRegisterAllocator_lock(&a, r->arrayProfileGPR);
    GPRReg scratch = ScratchRegisterAllocator_allocateScratchGPR(&a);
    return ScratchRegisterAllocator_didReuseRegisters(&a) ? InvalidReg : scratch;
}
static void checkStructure(MacroAssembler *jit, const RepatchingPropertyInlineCache *cache, Structure *structure)
{
    Jump other = patchableBranch32_cmi(jit, NotEqual, (Address){ cache->registers.baseGPR, offsetof(JSCell, structureID) }, TrustedImm((int32_t)StructureID_encode(structure)));
    Jump_linkThunk(jit, other, cache->slowPathStartLocation);
}
static int32_t placeOf(PropertyOffset offset) { return offset < firstOutOfLineOffset ? (int32_t)sizeof(JSObject) + offset * 8 : (firstOutOfLineOffset - 2 - offset) * 8; }

bool InlineAccess_generateSelfPropertyAccess(PropertyInlineCache *c, Structure *structure, PropertyOffset offset)
{
    RepatchingPropertyInlineCache *cache = repatchingOf(c);
    if (!cache)
        return false;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    GPRReg base = cache->registers.baseGPR, value = cache->registers.valueGPR, storage = base;
    checkStructure(jit, cache, structure);
    if (offset >= firstOutOfLineOffset)
        load64_mr(jit, (Address){ base, offsetof(JSObject, butterfly) }, storage = value);
    load64_mr(jit, (Address){ storage, placeOf(offset) }, value);
    bool fits = linkCodeInline("property access", jit, cache);
    Arena_end(&arena);
    return fits;
}

bool InlineAccess_canGenerateSelfPropertyReplace(const PropertyInlineCache *c, PropertyOffset offset)
{
    const RepatchingPropertyInlineCache *cache = readRepatching(c);
    return cache && PropertyInlineCache_hasConstantIdentifier(c->accessType) && (offset < firstOutOfLineOffset || scratchRegisterOf(cache) != InvalidReg);
}
bool InlineAccess_generateSelfPropertyReplace(PropertyInlineCache *c, Structure *structure, PropertyOffset offset)
{
    RepatchingPropertyInlineCache *cache = repatchingOf(c);
    if (!cache)
        return false;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    GPRReg base = cache->registers.baseGPR, storage = base;
    checkStructure(jit, cache, structure);
    if (offset >= firstOutOfLineOffset) {
        if ((storage = scratchRegisterOf(cache)) == InvalidReg)
            abort();
        load64_mr(jit, (Address){ base, offsetof(JSObject, butterfly) }, storage);
    }
    store64_rm(jit, cache->registers.valueGPR, (Address){ storage, placeOf(offset) });
    bool fits = linkCodeInline("property replace", jit, cache);
    Arena_end(&arena);
    return fits;
}

bool InlineAccess_isCacheableArrayLength(const PropertyInlineCache *c, const JSObject *array)
{
    if (!PropertyInlineCache_hasConstantIdentifier(c->accessType))
        return false;
    const RepatchingPropertyInlineCache *cache = readRepatching(c);
    if (!cache)
        return c->preconfiguredCacheType == CacheType_ArrayLength;
    const uint8_t shape = array->cell.indexingTypeAndMisc & IndexingShapeMask;
    return scratchRegisterOf(cache) != InvalidReg && shape != ArrayStorageShape && shape != SlowPutArrayStorageShape && shape != NoIndexingShape;
}
bool InlineAccess_generateArrayLength(PropertyInlineCache *c, const JSObject *array)
{
    RepatchingPropertyInlineCache *cache = repatchingOf(c);
    if (!cache)
        return false;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    GPRReg base = cache->registers.baseGPR, value = cache->registers.valueGPR, scratch = scratchRegisterOf(cache);
    load8_mr(jit, (Address){ base, offsetof(JSCell, indexingTypeAndMisc) }, scratch);
    and32_ir(jit, TrustedImm(IsArray | IndexingShapeMask), scratch);
    Jump_linkThunk(jit, patchableBranch32_cri(jit, NotEqual, scratch, TrustedImm(array->cell.indexingTypeAndMisc & (IsArray | IndexingShapeMask))), cache->slowPathStartLocation);
    load64_mr(jit, (Address){ base, offsetof(JSObject, butterfly) }, value);
    load32_mr(jit, (Address){ value, -(int32_t)sizeof(IndexingHeader) + (int32_t)offsetof(IndexingHeader, publicLength) }, value);
    boxInt32(jit, value, value);
    bool fits = linkCodeInline("array length", jit, cache);
    Arena_end(&arena);
    return fits;
}

bool InlineAccess_isCacheableStringLength(const PropertyInlineCache *c)
{
    if (!PropertyInlineCache_hasConstantIdentifier(c->accessType))
        return false;
    const RepatchingPropertyInlineCache *cache = readRepatching(c);
    return cache ? scratchRegisterOf(cache) != InvalidReg : c->preconfiguredCacheType == CacheType_StringLength;
}
bool InlineAccess_generateStringLength(PropertyInlineCache *c)
{
    RepatchingPropertyInlineCache *cache = repatchingOf(c);
    if (!cache)
        return false;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    GPRReg base = cache->registers.baseGPR, value = cache->registers.valueGPR, scratch = scratchRegisterOf(cache);
    Jump_linkThunk(jit, patchableBranch8_cmi(jit, NotEqual, (Address){ base, offsetof(JSCell, type) }, TrustedImm(StringType)), cache->slowPathStartLocation);
    load64_mr(jit, (Address){ base, offsetof(JSString, fiber) }, scratch);
    Jump isRope = branchIfRopeStringImpl(jit, scratch);
    load32_mr(jit, (Address){ scratch, offsetof(StringImpl, length) }, value);
    Jump done = MacroAssembler_jump(jit);
    Jump_link(jit, isRope);
    load32_mr(jit, (Address){ base, offsetof(JSRopeString, length) }, value);
    Jump_link(jit, done);
    boxInt32(jit, value, value);
    bool fits = linkCodeInline("string length", jit, cache);
    Arena_end(&arena);
    return fits;
}

bool InlineAccess_generateSelfInAccess(PropertyInlineCache *c, Structure *structure)
{
    RepatchingPropertyInlineCache *cache = repatchingOf(c);
    if (!cache)
        return false;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    checkStructure(jit, cache, structure);
    move_ir(jit, TrustedImm((int64_t)ValueTrue), cache->registers.valueGPR);
    bool fits = linkCodeInline("in access", jit, cache);
    Arena_end(&arena);
    return fits;
}
