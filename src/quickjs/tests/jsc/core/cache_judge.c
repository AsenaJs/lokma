/// Does a cache of the interpreter name something dead after a collection? Own list of all fields of the metadata that hold a structure or a cell without keeping it alive (borders/profile.h), written from the
/// structs and not from the functions that empty them. It walks every marked CodeBlock, also one that the collection did not visit. Before the first pass it counts what is about to die, so that a run shows which
/// kinds it has tried: CACHES=<file> takes the counts. It stops the program at the first dead name that is left behind the last pass.
#include "code_block.h"
#include "CodeSpaces.h"
#include "OpcodesWithProfiles.h"
#include "heap.h"
#include "HeapInternals.h"
#include "MarkedSpace.h"
#include "profile.h"
#include <stdio.h>
#include <stdlib.h>

#define FOR_EACH_KIND(V) \
    V(get_by_id) V(get_length) V(get_by_id_proto) V(get_by_id_direct) V(put_by_id_old) V(put_by_id_new) V(put_by_id_chain) V(get_private_name) V(put_private_name_old) V(put_private_name_new) \
    V(private_name_property) V(set_private_brand) V(check_private_brand) V(brand) V(instanceof_method) V(instanceof_prototype) V(iterator_open) V(iterator_next_done) V(iterator_next_value) V(async_iterator_open) \
    V(create_this) V(create_promise) V(create_generator) V(create_async_generator) V(super_construct) V(super_construct_varargs) V(resolve_scope) V(get_from_scope) V(put_to_scope) V(to_this) V(array_profile) \
    V(last_array) V(call_link) V(call_last_seen)
typedef enum Kind {
#define ONE(name) Kind_##name,
    FOR_EACH_KIND(ONE)
#undef ONE
    numberOfKinds
} Kind;
static const char *const names[] = {
#define ONE(name) #name,
    FOR_EACH_KIND(ONE)
#undef ONE
};
static _Atomic uint32_t dying[numberOfKinds], full[numberOfKinds];
static _Thread_local bool isBehind;

static void look(Kind kind, const CodeBlock *code, const void *cell)
{
    if (!cell)
        return;
    full[kind] += isBehind;
    if (Heap_isMarked(cell))
        return;
    dying[kind] += !isBehind;
    if (!isBehind)
        return;
    fprintf(stderr, "a cache of the interpreter names something dead: %s in the CodeBlock %p\n", names[kind], (const void *)code);
    abort();
}
static void lookAt(Kind kind, const CodeBlock *code, StructureID id) { look(kind, code, id ? StructureID_decode(id) : NULL); }
static void lookAtMode(Kind kind, const CodeBlock *code, const GetByIdModeMetadata *m)
{
    if (m->mode == GetByIdMode_ArrayLength)
        return;
    lookAt(kind, code, m->defaultMode.structureID);
    if (m->mode == GetByIdMode_ProtoLoad && m->defaultMode.structureID)
        look(Kind_get_by_id_proto, code, (const void *)(uintptr_t)(m->protoLoadMode.cachedSlot & ((UINT64_C(1) << 48) - 1)));
}
typedef struct OneLink { const CodeBlock *code; } OneLink;
static void lookAtLink(void *opaque, CallLinkInfo *info)
{
    const CodeBlock *code = ((OneLink *)opaque)->code;
    look(Kind_call_last_seen, code, info->lastSeenCallee);
    if (info->callee && !(info->callee & 1) && info->callee > 4096)
        look(Kind_call_link, code, (const void *)info->callee);
}
#define EACH(name, Type) for (struct { Type *at; uint32_t left; } each = { 0 }, *once = &each; once; once = NULL) for (each.at = MetadataTable_records(code->metadata, op_##name, &each.left); each.left; each.left--, each.at++)
static bool lookAtCode(void *opaque, void *cell, uint8_t cellKind)
{
    (void)opaque, (void)cellKind;
    CodeBlock *code = cell;
    if (!code->metadata || !JITCode_isBaselineCode(CodeBlock_jitType(code)))
        return false;
    EACH(get_by_id, OpGetById_Metadata) lookAtMode(Kind_get_by_id, code, each.at);
    EACH(get_length, OpGetLength_Metadata) lookAtMode(Kind_get_length, code, &each.at->modeMetadata);
    EACH(get_by_id_direct, OpGetByIdDirect_Metadata) lookAt(Kind_get_by_id_direct, code, each.at->structureID);
    EACH(put_by_id, OpPutById_Metadata) lookAt(Kind_put_by_id_old, code, each.at->oldStructureID), lookAt(Kind_put_by_id_new, code, each.at->newStructureID), look(Kind_put_by_id_chain, code, each.at->structureChain);
    EACH(get_private_name, OpGetPrivateName_Metadata) lookAt(Kind_get_private_name, code, each.at->structureID), look(Kind_private_name_property, code, each.at->property);
    EACH(put_private_name, OpPutPrivateName_Metadata)
        lookAt(Kind_put_private_name_old, code, each.at->oldStructureID), lookAt(Kind_put_private_name_new, code, each.at->newStructureID), look(Kind_private_name_property, code, each.at->property);
    EACH(set_private_brand, OpSetPrivateBrand_Metadata)
        lookAt(Kind_set_private_brand, code, each.at->oldStructureID), lookAt(Kind_set_private_brand, code, each.at->newStructureID), look(Kind_brand, code, each.at->brand);
    EACH(check_private_brand, OpCheckPrivateBrand_Metadata) lookAt(Kind_check_private_brand, code, each.at->structureID), look(Kind_brand, code, each.at->brand);
    EACH(instanceof, OpInstanceof_Metadata) lookAtMode(Kind_instanceof_method, code, &each.at->hasInstanceModeMetadata), lookAtMode(Kind_instanceof_prototype, code, &each.at->prototypeModeMetadata);
    EACH(iterator_open, OpIteratorOpen_Metadata) lookAtMode(Kind_iterator_open, code, &each.at->modeMetadata);
    EACH(async_iterator_open, OpAsyncIteratorOpen_Metadata) lookAtMode(Kind_async_iterator_open, code, &each.at->modeMetadata);
    EACH(iterator_next, OpIteratorNext_Metadata) lookAtMode(Kind_iterator_next_done, code, &each.at->doneModeMetadata), lookAtMode(Kind_iterator_next_value, code, &each.at->valueModeMetadata);
#define CALLEE(name) EACH(name, CachedCallee_Metadata) look(Kind_##name, code, each.at->cachedCallee == JSCell_seenMultipleCalleeObjects ? NULL : each.at->cachedCallee);
    CALLEE(create_this) CALLEE(create_promise) CALLEE(create_generator) CALLEE(create_async_generator)
#undef CALLEE
    EACH(super_construct, OpSuperConstruct_Metadata) look(Kind_super_construct, code, each.at->cachedCallee == JSCell_seenMultipleCalleeObjects ? NULL : each.at->cachedCallee);
    EACH(super_construct_varargs, OpSuperConstruct_Metadata) look(Kind_super_construct_varargs, code, each.at->cachedCallee == JSCell_seenMultipleCalleeObjects ? NULL : each.at->cachedCallee);
    EACH(resolve_scope, OpResolveScope_Metadata) look(Kind_resolve_scope, code, each.at->symbolTable);
#define SCOPE(name) \
    EACH(name, OpGetFromScope_Metadata) \
        switch ((ResolveType)(each.at->getPutInfo & GetPutInfo_typeBits)) { \
        case GlobalProperty: case GlobalPropertyWithVarInjectionChecks: lookAt(Kind_##name, code, each.at->structureID); break; \
        case GlobalVar: case GlobalLexicalVar: case ClosureVar: case ResolvedClosureVar: case ModuleVar: case GlobalVarWithVarInjectionChecks: case GlobalLexicalVarWithVarInjectionChecks: \
        case ClosureVarWithVarInjectionChecks: case UnresolvedProperty: case UnresolvedPropertyWithVarInjectionChecks: case Dynamic: break; \
        }
    SCOPE(get_from_scope) SCOPE(put_to_scope)
#undef SCOPE
    EACH(to_this, OpToThis_Metadata) lookAt(Kind_to_this, code, each.at->cachedStructureID);
#define ARRAY(name, Type, field) EACH(name, Type) lookAt(Kind_array_profile, code, each.at->field.lastSeenStructureID);
    FOR_EACH_OPCODE_WITH_ARRAY_PROFILE_IN(ARRAY)
#undef ARRAY
    EACH(new_array, ArrayAllocationProfile) look(Kind_last_array, code, ArrayAllocationProfile_lastArray(each.at));
    EACH(new_array_with_size, ArrayAllocationProfile) look(Kind_last_array, code, ArrayAllocationProfile_lastArray(each.at));
    EACH(new_array_with_species, OpNewArrayWithSpecies_Metadata) look(Kind_last_array, code, ArrayAllocationProfile_lastArray(&each.at->arrayAllocationProfile));
    EACH(new_array_buffer, ArrayAllocationProfile) look(Kind_last_array, code, ArrayAllocationProfile_lastArray(each.at));
    MetadataTable_forEachCallLinkInfo(code->metadata, lookAtLink, &(OneLink){ code });
    return false;
}
static void judge(VM *vm, bool behind)
{
    isBehind = behind;
    if (!*VM_codeSpaces(vm))
        return;
    Subspace_forEachMarkedCell(&CodeSpaces_codeBlocks(vm)->base, lookAtCode, NULL);
}
static void before(VM *vm, CollectionScope scope) { (void)scope, judge(vm, false); }
static void behind(VM *vm, CollectionScope scope) { (void)scope, judge(vm, true); }

/// Before the first runtime.
void CacheJudge_register(void)
{
    Heap_registerEndOfCollectionPass(End_reconcileCodeBlockOwnData, before);
    Heap_registerEndOfCollectionPass(End_barrierForExecutingCodeBlocks, behind);
}
/// kind, how often a name died in a cache, how often a living one stayed.
void CacheJudge_say(void)
{
    const char *file = getenv("CACHES");
    FILE *to = file ? fopen(file, "a") : NULL;
    for (uint32_t i = 0; to && i < numberOfKinds; i++) {
        if (dying[i] || full[i])
            fprintf(to, "%s\t%u\t%u\n", names[i], dying[i], full[i]);
    }
    if (to)
        fclose(to);
}
