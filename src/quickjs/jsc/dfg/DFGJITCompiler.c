/// Head and end of a function: entrances, the row of exits, linking, what the finished code keeps. Follows dfg/DFGJITCompiler.cpp and DFGSpeculativeJIT.cpp, compileFunction() (two-clause BSD).
#include "DFGTierUp.h"
#include "dfg_codegen.h"
#include "dfg_abstract.h"
#include "AssemblyHelpers.h"
#include "LinkBuffer.h"
#include "thunks.h"
#include "yarr.h"
#include <stdlib.h>

typedef DFGSpeculativeJIT J;
void DFGSpeculativeJIT_compileBody(J *j), DFGSpeculativeJIT_runSlowPathGenerators(J *j), DFGSpeculativeJIT_setupRegistersForEntry(J *j);

static const void *thunkOfVM(J *j, uint32_t which)
{
    switch ((DFGThunk)which) {
    case DFGThunk_ThrowStackOverflowAtPrologue: return JITThunks_get(j->vm, ThunkID_ThrowStackOverflowAtPrologue);
    case DFGThunk_ThrowOutOfMemoryError: return JITThunks_get(j->vm, ThunkID_ThrowOutOfMemoryError);
    case DFGThunk_HandleException: return JITThunks_get(j->vm, ThunkID_HandleException);
    case DFGThunk_OSRExitGeneration: return JITThunks_getByGenerator(j->vm, DFG_osrExitGenerationThunkGenerator);
    case DFGThunk_ArityFixup: return JITThunks_getByGenerator(j->vm, arityFixupGenerator);
    }
    abort();
}
uint32_t DFGSpeculativeJIT_addPropertyInlineCache(J *j)
{
    Vector_append(j->graph->arena, &j->unlinkedPropertyInlineCaches, (DFGUnlinkedPropertyInlineCache){ 0 });
    return j->unlinkedPropertyInlineCaches.size - 1;
}
void DFGSpeculativeJIT_loadPropertyInlineCache(J *j, uint32_t index, GPRReg to)
{
    addPtr_irr(j->masm, TrustedImm(-(int64_t)((index + 1) * sizeof(HandlerPropertyInlineCache))), jitDataRegister, to);
}
uint32_t DFGSpeculativeJIT_addToConstantPool(J *j, DFGLinkerIRType type, const void *payload)
{
    DFGGraph *g = j->graph;
    bool isNew;
    const uint64_t key = (uint64_t)type << 56 | (uintptr_t)payload;
    const uint32_t index = (uint32_t)*HashMap_add(g->arena, &g->constantPoolMap, key, g->constantPool.size, &isNew);
    if (isNew) {
        DFGLinkerConstant *c = Arena_allocate(g->arena, sizeof *c);
        *c = (DFGLinkerConstant){ (uint8_t)type, payload };
        Vector_append(g->arena, &g->constantPool, c);
    }
    return index;
}
static DFGLinkableConstant constantOf(J *j, DFGLinkerIRType type, const void *pointer, const void *payload)
{
    return j->isUnlinked ? (DFGLinkableConstant){ .index = DFGSpeculativeJIT_addToConstantPool(j, type, payload), .isUnlinked = true } : (DFGLinkableConstant){ .pointer = pointer };
}
DFGLinkableConstant DFGSpeculativeJIT_cellConstant(J *j, JSCell *cell)
{
    DesiredWeakReferences_addLazily(j->graph->arena, &((DFGPlan *)(void *)j->graph->plan)->weakReferences, cell);
    return constantOf(j, LinkerIR_CellPointer, cell, cell);
}
DFGLinkableConstant DFGSpeculativeJIT_nonCellConstant(J *j, const void *pointer) { return constantOf(j, LinkerIR_NonCellPointer, pointer, pointer); }
DFGLinkableConstant DFGSpeculativeJIT_globalObjectConstant(J *j, CodeOrigin at)
{
    return constantOf(j, LinkerIR_GlobalObject, DFGGraph_baselineCodeBlockFor(j->graph, at.inlineCallFrame)->globalObject, NULL);
}
static Address placeOfConstant(uint32_t index) { return (Address){ jitDataRegister, (int32_t)(offsetof(DFGJITData, constants) + index * sizeof(void *)) }; }
void DFGSpeculativeJIT_loadConstant(J *j, uint32_t index, GPRReg to) { load64_mr(j->masm, placeOfConstant(index), to); }
void DFGSpeculativeJIT_loadLinkableConstant(J *j, DFGLinkableConstant c, GPRReg to)
{
    if (c.isUnlinked)
        DFGSpeculativeJIT_loadConstant(j, c.index, to);
    else
        move_ir(j->masm, TrustedImm((int64_t)(uintptr_t)c.pointer), to);
}
void DFGSpeculativeJIT_storeLinkableConstant(J *j, DFGLinkableConstant c, Address to)
{
    if (c.isUnlinked) {
        load64_mr(j->masm, placeOfConstant(c.index), scratchRegister);
        store64_rm(j->masm, scratchRegister, to);
    } else
        store64_im(j->masm, TrustedImm((int64_t)(uintptr_t)c.pointer), to);
}
Jump DFGSpeculativeJIT_branchLinkableConstant(J *j, RelationalCondition cond, GPRReg left, DFGLinkableConstant c)
{
    return c.isUnlinked ? branch64_crm(j->masm, cond, left, placeOfConstant(c.index)) : branch64_cri(j->masm, cond, left, TrustedImm((int64_t)(uintptr_t)c.pointer));
}
Jump DFGSpeculativeJIT_branchLinkableConstantAt(J *j, RelationalCondition cond, Address left, DFGLinkableConstant c)
{
    return c.isUnlinked ? branch64_cmm(j->masm, cond, left, placeOfConstant(c.index)) : branch64_cmi(j->masm, cond, left, TrustedImm((int64_t)(uintptr_t)c.pointer));
}
static void *zeroed(size_t count, size_t size)
{
    void *p = calloc(count, size);
    if (!p)
        abort();
    return p;
}
DFGLinkableConstant DFGSpeculativeJIT_addCallLinkInfo(J *j, CodeOrigin at, CallType type)
{
    if (j->isUnlinked) {
        const DFGUnlinkedCallLinkInfo info = { .codeOrigin = at, .callType = (uint8_t)type };
        Vector_append(j->graph->arena, &j->unlinkedCallLinkInfos, info);
        return constantOf(j, LinkerIR_CallLinkInfo, NULL, (const void *)(uintptr_t)(j->unlinkedCallLinkInfos.size - 1));
    }
    CallLinkInfo *info = zeroed(1, sizeof *info);
    CallLinkInfo_initialize(info, j->vm, j->codeBlock, type, at);
    info->isOptimizing = true;
    Vector_append(j->graph->arena, &j->callLinkInfos, info);
    return DFGSpeculativeJIT_nonCellConstant(j, info);
}
DirectCallLinkInfo *DFGSpeculativeJIT_addDirectCallLinkInfo(J *j, CodeOrigin at, CallType type, JSCell *executable)
{
    DirectCallLinkInfo *info = zeroed(1, sizeof *info);
    *info = (DirectCallLinkInfo){ .base.callSiteType = CallSiteType_DirectCall, .callType = (uint8_t)type, .executable = executable, .codeOrigin = at, .owner = &j->codeBlock->cell };
    const __typeof__(*j->directCalls.data) call = { info, { 0 } };
    Vector_append(j->graph->arena, &j->directCalls, call);
    return info;
}
void DFGSpeculativeJIT_addJSDirectCall(J *j, Label slowPath, DirectCallLinkInfo *info)
{
    Vector_for(&j->directCalls, i) {
        if (j->directCalls.data[i].info == info)
            j->directCalls.data[i].slowPath = slowPath;
    }
}

struct SimpleJumpTable *DFGSpeculativeJIT_ensureSimpleJumpTable(J *j, DFGSwitchData *data)
{
    struct SimpleJumpTable **to = &j->graph->switchJumpTables.data[data->switchTableIndex];
    const UnlinkedSimpleJumpTable *from = j->graph->unlinkedSwitchJumpTables.data[data->switchTableIndex];
    DFG_ASSERT(!from->isList && from->size);
    if (!*to) {
        *to = Arena_allocate(j->graph->arena, sizeof **to);
        **to = (struct SimpleJumpTable){ .min = from->min, .size = from->size, .ctiOffsets = zeroed(from->size, sizeof(void *)) };
    }
    data->didUseJumpTable = true;
    return *to;
}
struct StringJumpTable *DFGSpeculativeJIT_ensureStringJumpTable(J *j, DFGSwitchData *data)
{
    struct StringJumpTable **to = &j->graph->stringSwitchJumpTables.data[data->switchTableIndex];
    const UnlinkedStringJumpTable *from = j->graph->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
    if (!*to) {
        *to = Arena_allocate(j->graph->arena, sizeof **to);
        **to = (struct StringJumpTable){ .size = from->size + 1, .ctiOffsets = zeroed(from->size + 1, sizeof(void *)) };
    }
    data->didUseJumpTable = true;
    return *to;
}
static uint32_t letterAt(const StringImpl *s, uint32_t i) { return s->hashAndFlags & StringImpl_flagIs8Bit ? ((const uint8_t *)s->data)[i] : ((const uint16_t *)s->data)[i]; }
static bool sameLetters(const StringImpl *a, const StringImpl *b)
{
    if (a == b)
        return true;
    if (a->length != b->length)
        return false;
    for (uint32_t i = 0; i < a->length; i++) {
        if (letterAt(a, i) != letterAt(b, i))
            return false;
    }
    return true;
}
int32_t DFGLazyJSValue_switchLookupValue(const DFGLazyJSValue *v, DFGSwitchKind kind)
{
    switch (kind) {
    case DFG_SwitchImm:
        if (v->kind == DFG_KnownValue)
            return JSValue_asInt32(v->value->value);
        break;
    case DFG_SwitchChar:
        if (v->kind == DFG_KnownStringImpl && v->letters->length == 1)
            return (int32_t)letterAt(v->letters, 0);
        break;
    case DFG_SwitchString: case DFG_SwitchCell:
        break;
    }
    abort();
}
static void linkSwitches(J *j, LinkBuffer *l)
{
    DFGGraph *g = j->graph;
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b] || !g->blocks.data[b]->nodes.size)
            continue;
        const DFGNode *node = DFGBasicBlock_terminal(g->blocks.data[b], NULL);
        if (!node || node->op != DFG_Switch || !DFGNode_switchData(node)->didUseJumpTable)
            continue;
        const DFGSwitchData *data = DFGNode_switchData(node);
        const void *fallThrough = LinkBuffer_locationOf(l, j->blockHeads[data->fallThrough.block->index]);
        const bool isString = data->kind == DFG_SwitchString;
        struct SimpleJumpTable *simple = isString ? NULL : g->switchJumpTables.data[data->switchTableIndex];
        struct StringJumpTable *string = isString ? g->stringSwitchJumpTables.data[data->switchTableIndex] : NULL;
        const void **places = isString ? string->ctiOffsets : simple->ctiOffsets;
        *(isString ? &string->ctiDefault : &simple->ctiDefault) = fallThrough;
        for (uint32_t i = 0; i < (isString ? string->size : simple->size); i++)
            places[i] = fallThrough;
        Vector_for(&data->cases, i) {
            const DFGSwitchCase *c = &data->cases.data[i];
            uint32_t at;
            if (isString) {
                const UnlinkedStringJumpTable *from = g->unlinkedStringSwitchJumpTables.data[data->switchTableIndex];
                uint32_t k = 0;
                while (k < from->size && !sameLetters(from->offsetTable[k].key, c->value.letters))
                    k++;
                DFG_ASSERT(k < from->size);
                at = from->offsetTable[k].indexInTable;
                DFG_ASSERT(at < from->size);
            } else {
                at = (uint32_t)DFGLazyJSValue_switchLookupValue(&c->value, (DFGSwitchKind)data->kind) - (uint32_t)simple->min;
                DFG_ASSERT(at < simple->size);
            }
            places[at] = LinkBuffer_locationOf(l, j->blockHeads[c->target.block->index]);
        }
    }
}
static void freeUnlinked(J *j)
{
    Vector_for(&j->callLinkInfos, i)
        free(j->callLinkInfos.data[i]);
    Vector_for(&j->mathICs, i)
        free(j->mathICs.data[i]);
    YarrBoyerMooreData_free(j->boyerMooreData);
    Vector_for(&j->directCalls, i)
        free(j->directCalls.data[i].info);
    Vector_for(&j->graph->switchJumpTables, i) {
        if (j->graph->switchJumpTables.data[i])
            free(j->graph->switchJumpTables.data[i]->ctiOffsets);
    }
    Vector_for(&j->graph->stringSwitchJumpTables, i) {
        if (j->graph->stringSwitchJumpTables.data[i])
            free(j->graph->stringSwitchJumpTables.data[i]->ctiOffsets);
    }
}
static void nearCallThunk(J *j, DFGThunk which)
{
    __typeof__(*j->calls.data) row = { MacroAssembler_nearCall(j->masm), j->thunk(j, which) };
    Vector_append(j->graph->arena, &j->calls, row);
}
/// Also sets the stack pointer: an entrance of `catch` comes here too.
void DFGSpeculativeJIT_setupRegistersForEntry(J *j)
{
    addPtr_irr(j->masm, TrustedImm(-(int64_t)DFGGraph_frameRegisterCount(j->graph) * 8), callFrameRegister, stackPointerRegister);
    emitSaveCalleeSavesFor(j->masm, RegisterAtOffsetList_dfgCalleeSaveRegisters());
    emitMaterializeTagCheckRegisters(j->masm);
    load64_mr(j->masm, (Address){ callFrameRegister, offsetof(CallFrame, codeBlock) }, jitDataRegister);
    load64_mr(j->masm, (Address){ jitDataRegister, offsetof(CodeBlock, jitData) }, jitDataRegister);
}
static void linkOSRExits(J *j)
{
    MacroAssembler *m = j->masm;
    JumpList dispatch = { 0 }, dispatchWithoutJumps = { 0 };
    Vector_for(&j->exits, i) {
        DFGOSRExitCompilationInfo *info = &j->exitInfo.data[i];
        const bool hasJumps = info->failureJumps.size;
        if (hasJumps)
            JumpList_link(j->masm, &info->failureJumps);
        else
            info->replacementDestination = MacroAssembler_label(j->masm);
        if (j->isUnlinked) {
            move32_ir(m, TrustedImm((int32_t)i), numberTagRegister);
            JumpList_append(m, hasJumps ? &dispatch : &dispatchWithoutJumps, MacroAssembler_jump(m));
            continue;
        }
        j->lastOSRExitEntrance = MacroAssembler_label(j->masm);
        if (!i)
            j->firstOSRExitEntrance = j->lastOSRExitEntrance;
        nearCallThunk(j, DFGThunk_OSRExitGeneration);
    }
    if (!j->isUnlinked || !j->exits.size)
        return;
    if (dispatchWithoutJumps.size) {
        JumpList_link(m, &dispatchWithoutJumps);
        load64_ar(m, (AbsoluteAddress){ &VM_fields(j->vm)->callFrameForCatch }, notCellMaskRegister);
        const Jump hadNoException = branchTest64_crr(m, Zero, notCellMaskRegister, notCellMaskRegister);
        load64_mr(m, (Address){ notCellMaskRegister, offsetof(CallFrame, codeBlock) }, jitDataRegister);
        load64_mr(m, (Address){ jitDataRegister, offsetof(CodeBlock, jitData) }, jitDataRegister);
        Jump_link(m, hadNoException);
    }
    JumpList_link(m, &dispatch);
    load64_mr(m, (Address){ jitDataRegister, offsetof(DFGJITData, exitJumpTable) }, jitDataRegister);
    store32_ra(m, numberTagRegister, (AbsoluteAddress){ &VM_fields(j->vm)->osrExitIndex });
    farJump_x(m, (BaseIndex){ .base = jitDataRegister, .index = numberTagRegister, .scale = TimesEight });
}

static void *kept(const void *data, size_t size)
{
    if (!size)
        return NULL;
    void *copy = malloc(size);
    if (!copy)
        abort();
    return memcpy(copy, data, size);
}
#define KEEP(v) kept((v)->data, (size_t)(v)->size * sizeof *(v)->data)
enum { exitsPerChunk = 16 };
typedef struct ExitWriter { Arena *arena; LEBBytes *bytes; const uint8_t *from; uint32_t size, at; } ExitWriter;
static uint64_t number(ExitWriter *w, uint64_t value)
{
    if (!w->from) {
        LEB_putUnsigned(w->arena, w->bytes, value);
        return value;
    }
    return LEB_getUnsigned(w->from, w->size, &w->at);
}
static uint32_t difference(ExitWriter *w, uint32_t value, uint32_t before)
{
    if (!w->from) {
        LEB_putSigned(w->arena, w->bytes, (int64_t)value - before);
        return value;
    }
    return (uint32_t)(before + LEB_getSigned(w->from, w->size, &w->at));
}
static void origin(ExitWriter *w, CodeOrigin *o, const CodeOrigin *before)
{
    o->bytecodeIndex = difference(w, o->bytecodeIndex, before->bytecodeIndex);
    const bool isSame = number(w, o->inlineCallFrame == before->inlineCallFrame);
    o->inlineCallFrame = isSame ? before->inlineCallFrame : (InlineCallFrame *)(uintptr_t)number(w, (uintptr_t)o->inlineCallFrame);
}
/// One description for both ways: writes `e`, or fills it.
static void exitThrough(ExitWriter *w, DFGOSRExit *e, const DFGOSRExit *before)
{
    e->base.kind = (uint8_t)number(w, e->base.kind);
    const uint64_t flags = number(w, e->base.wasHoisted | (uint64_t)e->valueIsAddress << 1);
    e->base.wasHoisted = flags & 1;
    e->valueIsAddress = flags >> 1;
    origin(w, &e->base.codeOrigin, &before->base.codeOrigin);
    origin(w, &e->base.codeOriginForExitProfile, &e->base.codeOrigin);
    e->base.exceptionHandlerCallSiteIndex = (CallSiteIndex)number(w, e->base.exceptionHandlerCallSiteIndex);
    e->base.exitCallSiteIndex = (CallSiteIndex)number(w, e->base.exitCallSiteIndex);
    e->base.dfgNodeIndex = difference(w, e->base.dfgNodeIndex, before->base.dfgNodeIndex);
    e->valueRegister = (Reg)number(w, e->valueRegister);
    e->valueOffset = (int32_t)difference(w, (uint32_t)e->valueOffset, 0);
    e->profile.kind = (uint8_t)number(w, e->profile.kind);
    if (e->profile.kind) {
        origin(w, &e->profile.codeOrigin, &e->base.codeOrigin);
        e->profile.rawOperand = (int32_t)difference(w, (uint32_t)e->profile.rawOperand, 0);
    }
    e->recoveryIndex = (uint32_t)number(w, e->recoveryIndex + UINT64_C(1) & UINT32_MAX) - 1;
    e->streamIndex = difference(w, e->streamIndex, before->streamIndex);
}
DFGOSRExit DFG_exitAt(const DFGOSRExitStream *s, uint32_t index)
{
    if (index >= s->size)
        abort();
    ExitWriter w = { .from = s->bytes, .size = s->byteCount, .at = s->chunkOffsets[index / exitsPerChunk] };
    DFGOSRExit e = { 0 }, before = { 0 };
    for (uint32_t i = 0; i <= index % exitsPerChunk; i++) {
        exitThrough(&w, &e, &before);
        before = e;
    }
    return e;
}
static void keepExits(J *j, DFGOSRExitStream *to)
{
    LEBBytes bytes = { 0 };
    Vector(uint32_t) chunks = { 0 };
    ExitWriter w = { .arena = j->graph->arena, .bytes = &bytes };
    DFGOSRExit before = { 0 };
    Vector_for(&j->exits, i) {
        if (!(i % exitsPerChunk)) {
            Vector_append(w.arena, &chunks, bytes.size);
            before = (DFGOSRExit){ 0 };
        }
        DFGOSRExit e = j->exits.data[i];
        exitThrough(&w, &e, &before);
        before = e;
    }
    to->bytes = KEEP(&bytes);
    to->byteCount = bytes.size;
    to->chunkOffsets = KEEP(&chunks);
    to->size = j->exits.size;
    to->exceptionHandlerExits = kept(j->exceptionHandlerExits.data, j->exceptionHandlerExits.size * sizeof *to->exceptionHandlerExits);
    to->handlerCount = j->exceptionHandlerExits.size;
}
static int byId(const void *a, const void *b)
{
    const uint32_t x = ((const DFGMinifiedNode *)a)->id, y = ((const DFGMinifiedNode *)b)->id;
    return (x > y) - (x < y);
}
enum { explicitValue = 0x80, hasConstant = 1, allArrayModes = 2, someArrayModes = 4, allStructures = 8, structureList = 16 };

static void putBytes(Arena *a, LEBBytes *to, const void *from, size_t size)
{
    for (size_t i = 0; i < size; i++)
        Vector_append(a, to, ((const uint8_t *)from)[i]);
}
void DFGOSREntryExpectedValues_encode(Arena *a, LEBBytes *to, const DFGAbstractValue *values, uint32_t count)
{
    for (uint32_t i = 0; i < count; i++) {
        const DFGAbstractValue *v = &values[i];
        if (DFGAbstractValue_isBytecodeTop(v)) {
            uint32_t run = 1;
            while (run < explicitValue && i + run < count && DFGAbstractValue_isBytecodeTop(&values[i + run]))
                run++;
            Vector_append(a, to, (uint8_t)(run - 1));
            i += run - 1;
            continue;
        }
        uint8_t tag = explicitValue;
        if (v->value != ValueEmpty)
            tag |= hasConstant;
        if (v->arrayModes == ALL_ARRAY_MODES)
            tag |= allArrayModes;
        else if (v->arrayModes)
            tag |= someArrayModes;
        if (DFGStructureAbstractValue_isInfinite(&v->structure))
            tag |= allStructures;
        else if (!DFGStructureAbstractValue_isClear(&v->structure))
            tag |= structureList;
        Vector_append(a, to, tag);
        LEB_putUnsigned(a, to, v->type);
        if (tag & someArrayModes)
            LEB_putUnsigned(a, to, v->arrayModes);
        if (tag & structureList) {
            const uint32_t size = DFGStructureAbstractValue_size(&v->structure);
            LEB_putUnsigned(a, to, size);
            for (uint32_t k = 0; k < size; k++) {
                const StructureID id = StructureID_encode(DFGStructureAbstractValue_at(&v->structure, k));
                putBytes(a, to, &id, sizeof id);
            }
        }
        if (tag & hasConstant)
            putBytes(a, to, &v->value, sizeof v->value);
    }
}
static void takeBytes(const LEBBytes *from, uint32_t *at, void *to, uint32_t size)
{
    if (size > from->size - *at)
        abort();
    memcpy(to, from->data + *at, size);
    *at += size;
}
void DFGOSREntryExpectedValues_decode(Arena *a, const LEBBytes *from, DFGAbstractValue *values, uint32_t count)
{
    uint32_t at = 0;
    for (uint32_t i = 0; i < count; i++) {
        DFGAbstractValue *v = &values[i];
        uint8_t tag;
        takeBytes(from, &at, &tag, 1);
        if (!(tag & explicitValue)) {
            if (tag >= count - i)
                abort();
            for (uint32_t k = 0; k <= tag; k++)
                DFGAbstractValue_makeBytecodeTop(&values[i + k]);
            i += tag;
            continue;
        }
        *v = (DFGAbstractValue){ .type = LEB_getUnsigned(from->data, from->size, &at) };
        v->arrayModes = tag & someArrayModes ? (ArrayModes)LEB_getUnsigned(from->data, from->size, &at) : tag & allArrayModes ? ALL_ARRAY_MODES : 0;
        if (tag & structureList) {
            const uint32_t size = (uint32_t)LEB_getUnsigned(from->data, from->size, &at);
            if (!size || size > (from->size - at) / sizeof(StructureID))
                abort();
            DFGStructureList *list = Arena_allocate(a, sizeof *list + size * sizeof *list->list);
            list->length = size;
            for (uint32_t k = 0; k < size; k++) {
                StructureID id;
                takeBytes(from, &at, &id, sizeof id);
                list->list[k] = StructureID_decode(id);
            }
            v->structure = size == 1 ? DFGStructureAbstractValue_of(list->list[0]) : (DFGStructureAbstractValue){ (uintptr_t)list | DFG_STRUCTURE_IS_LIST };
        } else if (tag & allStructures)
            DFGStructureAbstractValue_makeTop(&v->structure);
        if (tag & hasConstant)
            takeBytes(from, &at, &v->value, sizeof v->value);
    }
    if (at != from->size)
        abort();
}
static void noticeCatchEntrypoint(J *j, const DFGBasicBlock *b, const void *machineCode)
{
    DFGGraph *g = j->graph;
    DFGNode **arguments = NULL;
    Vector_for(&g->rootToArguments, i) {
        if (g->rootToArguments.data[i].root == b)
            arguments = g->rootToArguments.data[i].arguments;
    }
    DFG_ASSERT(arguments && b->intersectionOfCFAHasVisited);
    DFGCatchEntrypointData *e = Arena_allocate(g->arena, sizeof *e);
    *e = (DFGCatchEntrypointData){ .machineCode = machineCode, .argumentCount = g->operands.arguments, .bytecodeIndex = b->bytecodeBegin, .argumentFormats = Arena_allocate(g->arena, g->operands.arguments) };
    for (uint32_t i = 0; i < e->argumentCount; i++) {
        e->argumentFormats[i] = arguments[i] ? (uint8_t)DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(arguments[i])) : DeadFlush;
        DFG_ASSERT(e->argumentFormats[i] != FlushedDouble && e->argumentFormats[i] != FlushedInt52);
    }
    Vector_append(g->arena, &g->catchEntrypoints, e);
}
static void noticeOSREntry(J *j, const DFGBasicBlock *b, const void *machineCode, DFGOSREntryData *e)
{
    DFGGraph *g = j->graph;
    Arena *a = g->arena;
    const uint32_t arguments = g->operands.arguments, count = arguments + g->operands.locals;
    DFGAbstractValue *expected = Arena_allocate(a, count * sizeof *expected);
    memcpy(expected, b->intersectionOfPastValuesAtHead, count * sizeof *expected);
    BitVector doubles = { 0 }, anyInts = { 0 }, used = { 0 };
    __typeof__(e->reshufflings) moves = { 0 };
    for (uint32_t i = 0; i < count; i++) {
        const DFGNode *node = b->variablesAtHead[i];
        if (!node || !node->refCount) {
            DFGAbstractValue_makeBytecodeTop(&expected[i]);
            continue;
        }
        if (i < arguments)
            continue;
        DFGVariableAccessData *v = DFGNode_variableAccessData(node);
        const uint32_t local = i - arguments;
        BitVector_set(a, &used, (uint32_t)VirtualRegister_toLocal(v->machineLocal));
        const DFGFlushFormat format = DFGVariableAccessData_flushFormat(v);
        if (format == FlushedDouble)
            BitVector_set(a, &doubles, local);
        else if (format == FlushedInt52)
            BitVector_set(a, &anyInts, local);
        const int32_t from = -1 - (int32_t)local;
        if (from != v->machineLocal) {
            const __typeof__(*moves.data) move = { from, v->machineLocal };
            Vector_append(a, &moves, move);
        }
    }
    LEBBytes bytes = { 0 };
    DFGOSREntryExpectedValues_encode(a, &bytes, expected, arguments + g->operands.locals);
    *e = (DFGOSREntryData){ .bytecodeIndex = b->bytecodeBegin, .machineCode = machineCode, .numberOfArguments = arguments, .numberOfLocals = g->operands.locals };
    e->expectedValues.data = KEEP(&bytes);
    e->expectedValues.size = bytes.size;
    e->reshufflings.data = KEEP(&moves);
    e->reshufflings.size = moves.size;
    const BitVector *from[] = { &doubles, &anyInts, &used };
    BitVector *to[] = { &e->localsForcedDouble, &e->localsForcedAnyInt, &e->machineStackUsed };
    for (uint32_t i = 0; i < 3; i++) {
        *to[i] = *from[i];
        to[i]->words = kept(from[i]->words, (from[i]->bits + 63) / 64 * sizeof *from[i]->words);
    }
}
static int byBytecodeIndex(const void *a, const void *b)
{
    const BytecodeIndex x = ((const DFGOSREntryData *)a)->bytecodeIndex, y = ((const DFGOSREntryData *)b)->bytecodeIndex;
    return (x > y) - (x < y);
}
static void linkOSREntries(J *j, LinkBuffer *l, DFGJITCode *code)
{
    DFGGraph *g = j->graph;
    uint32_t head = 0;
    if (j->osrEntryHeads.size)
        code->osrEntry = zeroed(j->osrEntryHeads.size, sizeof *code->osrEntry);
    Vector_for(&g->blocks, i) {
        const DFGBasicBlock *b = g->blocks.data[i];
        if (!b || (!b->isOSRTarget && !b->isCatchEntrypoint))
            continue;
        const void *machineCode = LinkBuffer_locationOf(l, j->osrEntryHeads.data[head++]);
        if (b->isCatchEntrypoint)
            noticeCatchEntrypoint(j, b, machineCode);
        else if (b->intersectionOfCFAHasVisited)
            noticeOSREntry(j, b, machineCode, &code->osrEntry[code->osrEntryCount++]);
    }
    DFG_ASSERT(head == j->osrEntryHeads.size);
    if (code->osrEntryCount)
        qsort(code->osrEntry, code->osrEntryCount, sizeof *code->osrEntry, byBytecodeIndex);
}
JITMathIC *DFGSpeculativeJIT_addMathIC(J *j, MathICKind kind, ArithProfile *profile)
{
    JITMathIC *ic = calloc(1, sizeof *ic);
    if (!ic)
        abort();
    ic->kind = kind;
    ic->arithProfile = profile;
    Vector_append(j->graph->arena, &j->mathICs, ic);
    return ic;
}
typedef struct DFGLinkTask { void (*run)(LinkBuffer *, void *); void *data; } DFGLinkTask;
static void runLinkTask(LinkBuffer *l, void *data) { const DFGLinkTask *t = data; t->run(l, t->data); }
void DFGSpeculativeJIT_addLinkTask(J *j, void (*task)(LinkBuffer *link, void *data), void *data)
{
    const DFGLinkTask t = { task, data };
    MacroAssembler_addLinkTask(j->masm, runLinkTask, &t, sizeof t);
}
void CodeBlock_appendExceptionHandler(CodeBlock *code, HandlerInfo handler);
/// An exit that generated code jumps to needs no handler: genericUnwind looks for those of calls alone.
static void linkExceptionHandlers(J *j, LinkBuffer *l)
{
    j->codeBlock->exceptionHandlerCount = 0;
    Vector_for(&j->exceptionHandlerExits, i) {
        const uint32_t callSite = j->exceptionHandlerExits.data[i].callSite;
        const DFGOSRExitCompilationInfo *info = &j->exitInfo.data[j->exceptionHandlerExits.data[i].exitIndex];
        const UnlinkedHandlerInfo *baseline = &j->baselineExceptionHandlers.data[i];
        if (!info->failureJumps.size)
            CodeBlock_appendExceptionHandler(j->codeBlock, (HandlerInfo){ callSite, callSite + 1, baseline->target, baseline->type, LinkBuffer_locationOf(l, info->replacementDestination) });
    }
}
static DFGJITCode *linkFunction(J *j, bool isFunction, Label arityCheck)
{
    void DFGGate_codeBytes(uint32_t bytes);
    DFGGate_codeBytes((uint32_t)j->masm->buffer.size);
    LinkBuffer *l = LinkBuffer_new(j->masm, j->vm, Profile_DFG, JITCompilationCanFail);
    if (!l) {
        freeUnlinked(j);
        DFGSpeculativeJIT_freeCode(j->jitCode);
        j->jitCode = NULL;
        return NULL;
    }
    Vector_for(&j->calls, i)
        LinkBuffer_link(l, j->calls.data[i].call, j->calls.data[i].function);
    Vector_for(&j->thunkJumps, i)
        LinkBuffer_linkJump(l, j->thunkJumps.data[i].jump, j->thunkJumps.data[i].function);
    DFGJITCode *code = j->jitCode;
    DFGCommonData *common = &code->common;
    common->frameRegisterCount = DFGGraph_frameRegisterCount(j->graph);
    common->requiredRegisterCountForExit = DFGGraph_requiredRegisterCountForExit(j->graph);
    common->isStillValid = true;
    common->codeOrigins = KEEP(&j->codeOrigins);
    common->codeOriginCount = j->codeOrigins.size;
    code->unlinkedPropertyInlineCaches = KEEP(&j->unlinkedPropertyInlineCaches);
    code->unlinkedPropertyInlineCacheCount = j->unlinkedPropertyInlineCaches.size;
    code->unlinkedCallLinkInfos = KEEP(&j->unlinkedCallLinkInfos);
    code->unlinkedCallLinkInfoCount = j->unlinkedCallLinkInfos.size;
    common->callLinkInfos = KEEP(&j->callLinkInfos);
    common->callLinkInfoCount = j->callLinkInfos.size;
    if ((common->directCallLinkInfoCount = j->directCalls.size))
        common->directCallLinkInfos = zeroed(j->directCalls.size, sizeof *common->directCallLinkInfos);
    Vector_for(&j->directCalls, i) {
        common->directCallLinkInfos[i] = j->directCalls.data[i].info;
        common->directCallLinkInfos[i]->slowPathStart = LinkBuffer_locationOf(l, j->directCalls.data[i].slowPath);
    }
    common->mathICs = KEEP(&j->mathICs);
    common->mathICCount = j->mathICs.size;
    common->boyerMooreData = j->boyerMooreData;
    j->boyerMooreData = NULL;
    DFGGraph *g = j->graph;
    common->concatKeyAtomStringCaches = (void **)KEEP(&g->concatKeyAtomStringCaches);
    common->concatKeyAtomStringCacheCount = g->concatKeyAtomStringCaches.size;
    g->concatKeyAtomStringCaches.size = 0;
    if ((code->linkerIRSize = g->constantPool.size)) {
        code->linkerIR = zeroed(code->linkerIRSize, sizeof *code->linkerIR);
        Vector_for(&g->constantPool, i)
            code->linkerIR[i] = *g->constantPool.data[i];
    }
    linkSwitches(j, l);
    if ((code->switchJumpTableCount = g->switchJumpTables.size)) {
        code->switchJumpTables = zeroed(code->switchJumpTableCount, sizeof *code->switchJumpTables);
        Vector_for(&g->switchJumpTables, i) {
            if (g->switchJumpTables.data[i])
                code->switchJumpTables[i] = *g->switchJumpTables.data[i];
        }
    }
    if ((code->stringSwitchJumpTableCount = g->stringSwitchJumpTables.size)) {
        code->stringSwitchJumpTables = zeroed(code->stringSwitchJumpTableCount, sizeof *code->stringSwitchJumpTables);
        Vector_for(&g->stringSwitchJumpTables, i) {
            if (g->stringSwitchJumpTables.data[i])
                code->stringSwitchJumpTables[i] = *g->stringSwitchJumpTables.data[i];
        }
    }
    uint32_t replacements = 0;
    Vector_for(&j->exitInfo, i)
        replacements += j->exitInfo.data[i].hasReplacement;
    common->jumpReplacements = replacements ? calloc(replacements, sizeof *common->jumpReplacements) : NULL;
    if (replacements && !common->jumpReplacements)
        abort();
    Vector_for(&j->exitInfo, i) {
        const DFGOSRExitCompilationInfo *info = &j->exitInfo.data[i];
        if (!info->hasReplacement)
            continue;
        common->jumpReplacements[common->jumpReplacementCount].source = LinkBuffer_locationOf(l, info->replacementSource);
        common->jumpReplacements[common->jumpReplacementCount++].destination = LinkBuffer_locationOf(l, info->replacementDestination);
    }
    if (j->exits.size && !j->isUnlinked) {
        code->osrExitEntrances = LinkBuffer_locationOf(l, j->firstOSRExitEntrance);
        const uint8_t *last = LinkBuffer_locationOf(l, j->lastOSRExitEntrance);
        const uint32_t entranceSize = sizeof(void *) == 8 && GPRInfo_numberOfRegisters == 10 ? 5 : 4;
        if (last != code->osrExitEntrances + (size_t)(j->exits.size - 1) * entranceSize)
            abort();
    }
    keepExits(j, &code->osrExits);
    code->speculationRecovery = KEEP(&j->recoveries);
    code->speculationRecoveryCount = j->recoveries.size;
    code->variableEventStream = (DFGVariableEventStream){ KEEP(&j->stream.bytes), j->stream.bytes.size, KEEP(&j->stream.resetOffsets), j->stream.resetOffsets.size };
    if (j->minifiedGraph.size)
        qsort(j->minifiedGraph.data, j->minifiedGraph.size, sizeof *j->minifiedGraph.data, byId);
    code->minifiedDFG = KEEP(&j->minifiedGraph);
    code->minifiedDFGSize = j->minifiedGraph.size;
    linkOSREntries(j, l, code);
    linkExceptionHandlers(j, l);
    const void *withArityCheck = isFunction ? LinkBuffer_locationOf(l, arityCheck) : NULL;
    ExecutableMemoryHandle *memory = LinkBuffer_finalizeCode(l, "DFG");
    if (!memory) {
        for (uint32_t i = 0; i < common->callLinkInfoCount; i++)
            free(common->callLinkInfos[i]);
        for (uint32_t i = 0; i < common->mathICCount; i++)
            free(common->mathICs[i]);
        YarrBoyerMooreData_free(common->boyerMooreData);
        common->boyerMooreData = NULL;
        for (uint32_t i = 0; i < common->directCallLinkInfoCount; i++)
            free(common->directCallLinkInfos[i]);
        DFGSpeculativeJIT_freeCode(code);
        return j->jitCode = NULL;
    }
    for (uint32_t i = 0; i < common->directCallLinkInfoCount; i++)
        DirectCallLinkInfo_repatchSpeculatively(common->directCallLinkInfos[i]);
    if (g->catchEntrypoints.size) {
        DFGCatchEntrypointData *entries = Arena_allocate(g->arena, g->catchEntrypoints.size * sizeof *entries);
        Vector_for(&g->catchEntrypoints, i)
            entries[i] = *g->catchEntrypoints.data[i];
        DFGCommonData_finalizeCatchEntrypoints(common, entries, g->catchEntrypoints.size);
    }
    code->base.code = memory;
    code->base.entry.addressForCall = memory->start;
    code->base.entry.addressForCallWithArityCheck = isFunction ? (void *)withArityCheck : memory->start;
    return code;
}
void DFGSpeculativeJIT_freeCode(DFGJITCode *code)
{
    for (uint32_t i = 0; i < code->tierUpEntryCount; i++)
        free(code->tierUpEntries[i].outerLoops);
    free(code->tierUpEntries);
    free(code->common.codeOrigins);
    free(code->common.jumpReplacements);
    free(code->osrExits.bytes);
    free(code->osrExits.chunkOffsets);
    free(code->osrExits.exceptionHandlerExits);
    free(code->speculationRecovery);
    free(code->variableEventStream.bytes);
    free(code->variableEventStream.resetOffsets);
    free(code->minifiedDFG);
    free(code->unlinkedPropertyInlineCaches);
    free(code->unlinkedCallLinkInfos);
    free(code->common.callLinkInfos);
    free(code->common.mathICs);
    free(code->common.directCallLinkInfos);
    free(code->linkerIR);
    for (uint32_t i = 0; i < code->osrEntryCount; i++) {
        DFGOSREntryData *e = &code->osrEntry[i];
        free(e->expectedValues.data);
        free(e->reshufflings.data);
        free(e->localsForcedDouble.words);
        free(e->localsForcedAnyInt.words);
        free(e->machineStackUsed.words);
    }
    free(code->osrEntry);
    for (uint32_t i = 0; i < code->switchJumpTableCount; i++)
        free(code->switchJumpTables[i].ctiOffsets);
    free(code->switchJumpTables);
    for (uint32_t i = 0; i < code->stringSwitchJumpTableCount; i++)
        free(code->stringSwitchJumpTables[i].ctiOffsets);
    free(code->stringSwitchJumpTables);
    free(code);
}
DFGJITCode *DFGSpeculativeJIT_compileFunction(J *j, bool isFunction)
{
    MacroAssembler *m = j->masm;
    if (!j->thunk)
        j->thunk = thunkOfVM;
    j->jitCode = zeroed(1, sizeof *j->jitCode);
    if (j->graph->plan)
        DFGJITCode_initializeTierUp(j->jitCode, (const DFGPlan *)(const void *)j->graph->plan);
    const uint32_t registers = DFGGraph_frameRegisterCount(j->graph), registersForExit = DFGGraph_requiredRegisterCountForExit(j->graph);
    const uint32_t frameSize = (registers > registersForExit ? registers : registersForExit) * 8;
    const uint32_t parameters = j->graph->operands.arguments;
    JumpList stackOverflow = { 0 }, stackOverflowWithEntry = { 0 };
    if (j->graph->hasMaxLocalsForCatchOSREntry)
        j->jitCode->common.catchOSREntryBuffer = j->catchOSREntryBuffer = VM_scratchBufferForSize(j->vm, sizeof(JSValue) * (j->graph->maxLocalsForCatchOSREntry ? j->graph->maxLocalsForCatchOSREntry : 1));
    const Label entry = MacroAssembler_label(m);
    emitFunctionPrologue(m);
    emitStackCheck(m, j->vm, frameSize, regT1, &stackOverflow);
    DFGSpeculativeJIT_setupRegistersForEntry(j);
    if (j->graph->plan && ((const DFGPlan *)(const void *)j->graph->plan)->tierUpAndOSREnterBytecodes.size)
        store8_im(m, TrustedImm(0), (Address){ jitDataRegister, offsetof(DFGJITData, neverExecutedEntry) });
    DFGSpeculativeJIT_compileBody(j);
    Label arityCheck = entry;
    if (isFunction && parameters != 1) {
        arityCheck = MacroAssembler_label(m);
        const int32_t countOffset = (int32_t)offsetof(CallFrame, argumentCountIncludingThis) - (GPRInfo_numberOfRegisters == 10 ? 8 : 16);
        load32_mr(m, (Address){ stackPointerRegister, countOffset }, argumentGPR2);
        Jump_linkTo(m, branch32_cri(m, AboveOrEqual, argumentGPR2, TrustedImm(parameters)), entry);
        getArityPadding(m, j->vm, parameters, argumentGPR2, argumentGPR0, argumentGPR1, argumentGPR3, &stackOverflowWithEntry);
#if defined(__x86_64__) || defined(_M_X64)
        pop_r(m, argumentGPR1);
        nearCallThunk(j, DFGThunk_ArityFixup);
        push_r(m, argumentGPR1);
#else
        move_rr(m, linkRegister, argumentGPR1);
        nearCallThunk(j, DFGThunk_ArityFixup);
        move_rr(m, argumentGPR1, linkRegister);
#endif
        Jump_linkTo(m, MacroAssembler_jump(m), entry);
    }
    JumpList_link(m, &stackOverflowWithEntry);
    if (stackOverflowWithEntry.size)
        emitFunctionPrologue(m);
    JumpList_link(m, &stackOverflow);
    __typeof__(*j->thunkJumps.data) overflow = { MacroAssembler_jump(m), j->thunk(j, DFGThunk_ThrowStackOverflowAtPrologue) };
    Vector_append(j->graph->arena, &j->thunkJumps, overflow);
    DFGSpeculativeJIT_runSlowPathGenerators(j);
    linkOSRExits(j);
    Vector_for(&j->graph->blocks, i) {
        const DFGBasicBlock *b = j->graph->blocks.data[i];
        if (b && (b->isOSRTarget || b->isCatchEntrypoint))
            Vector_append(j->graph->arena, &j->osrEntryHeads, j->blockHeads[i]);
    }
    return linkFunction(j, isFunction, arityCheck);
}
