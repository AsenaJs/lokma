/// The exits of FTL while its code is written, and the bytes that stay of them. After ftl/FTLOSRExit.cpp and FTLOSRExitHandle.cpp of JavaScriptCore (two-clause BSD).
#include "FTLOSRExit.h"
#include "thunks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { maxDeadRunLength = 0x40, ownRegisterTag = 0x40, inJSStackTag = 0x44, constantTag = 0x48, materializationTag = 0x49, argumentTag = 0x4a, exitsPerChunk = 16 };
enum { profileOriginTagShift = 2, wasHoistedBit = 1 << 4 };
_Static_assert(FTLExitValue_InJSStackAsInt32 == FTLExitValue_InJSStack + 1 && FTLExitValue_InJSStackAsInt52 == FTLExitValue_InJSStack + 2 && FTLExitValue_InJSStackAsDouble == FTLExitValue_InJSStack + 3, "the tags count on the order");

_Noreturn void FTL_exitFails(const char *rule, const char *file, int line)
{
    fprintf(stderr, "FTL: %s does not hold (%s:%d)\n", rule, file, line);
    abort();
}

typedef struct Bytes { const uint8_t *data; uint32_t size, at; } Bytes;
static uint8_t takeByte(Bytes *b) { FTL_REQUIRE(b->at < b->size); return b->data[b->at++]; }
static uint32_t takeUnsigned(Bytes *b) { return (uint32_t)LEB_getUnsigned(b->data, b->size, &b->at); }
static int64_t takeSigned(Bytes *b) { return LEB_getSigned(b->data, b->size, &b->at); }
static VirtualRegister ownRegister(DFGOperandCounts c, uint32_t index) { return index < c.arguments ? CallFrame_thisArgumentOffset + (int32_t)index : -1 - (int32_t)(index - c.arguments); }

FTLOSRExitDescriptor *FTLJITCode_appendOSRExitDescriptor(FTLState *s, DataFormat profileFormat, const MethodOfGettingAValueProfile *profile)
{
    FTLOSRExitDescriptor *d = Arena_allocate(s->arena, sizeof *d);
    *d = (FTLOSRExitDescriptor){ .index = s->osrExitDescriptors.size, .profileDataFormat = (uint8_t)profileFormat };
    if (profile)
        d->valueProfile = *profile;
    Vector_append(s->arena, &s->osrExitDescriptors, d);
    return d;
}

static uint32_t constantIndex(FTLState *s, JSValue constant)
{
    Vector_for(&s->osrExitConstants, i)
        if (s->osrExitConstants.data[i] == constant)
            return i;
    Vector_append(s->arena, &s->osrExitConstants, constant);
    return s->osrExitConstants.size - 1;
}

void FTLOSRExitDescriptor_encodeValues(FTLState *s, FTLOSRExitDescriptor *d, DFGOperandCounts counts, const FTLExitValue *values)
{
    Arena *arena = s->arena;
    d->numberOfArguments = counts.arguments, d->numberOfLocals = counts.locals, d->numberOfTmps = counts.tmps;
    const uint32_t count = DFGOperandCounts_numberOfOperands(counts), firstTmp = counts.arguments + counts.locals;
    for (uint32_t i = 0; i < count; i++) {
        const FTLExitValue v = values[i];
        switch ((FTLExitValueKind)v.kind) {
        case FTLExitValue_Dead: {
            uint32_t run = 1;
            while (run < maxDeadRunLength && i + run < count && values[i + run].kind == FTLExitValue_Dead)
                run++;
            Vector_append(arena, &d->values, (uint8_t)(run - 1));
            i += run - 1;
            break;
        }
        case FTLExitValue_InJSStack:
        case FTLExitValue_InJSStackAsInt32:
        case FTLExitValue_InJSStackAsInt52:
        case FTLExitValue_InJSStackAsDouble:
            if (i < firstTmp && ownRegister(counts, i) == v.place) {
                Vector_append(arena, &d->values, (uint8_t)(ownRegisterTag + v.kind - FTLExitValue_InJSStack));
                break;
            }
            Vector_append(arena, &d->values, (uint8_t)(inJSStackTag + v.kind - FTLExitValue_InJSStack));
            LEB_putSigned(arena, &d->values, v.place);
            break;
        case FTLExitValue_Constant:
            Vector_append(arena, &d->values, (uint8_t)constantTag);
            LEB_putUnsigned(arena, &d->values, constantIndex(s, v.constant));
            break;
        case FTLExitValue_MaterializeNewObject: {
            uint32_t k = 0;
            while (k < d->materializations.size && d->materializations.data[k] != v.newObject)
                k++;
            FTL_REQUIRE(k < d->materializations.size);
            Vector_append(arena, &d->values, (uint8_t)materializationTag);
            LEB_putUnsigned(arena, &d->values, k);
            break;
        }
        case FTLExitValue_Argument:
            Vector_append(arena, &d->values, (uint8_t)argumentTag);
            Vector_append(arena, &d->values, v.format);
            LEB_putUnsigned(arena, &d->values, v.argument);
            break;
        case FTLExitValue_Invalid: FTL_REQUIRE(false);
        }
    }
}

void FTLOSRExitDescriptor_decodeValues(const FTLOSRExitDescriptor *d, const FTLJITCode *code, FTLExitValue *values)
{
    const DFGOperandCounts counts = FTLOSRExitDescriptor_counts(d);
    const uint32_t count = DFGOperandCounts_numberOfOperands(counts);
    Bytes b = { d->values.data, d->values.size, 0 };
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t tag = takeByte(&b);
        if (tag < maxDeadRunLength) {
            FTL_REQUIRE(i + tag < count);
            for (uint32_t k = 0; k <= tag; k++)
                values[i + k] = (FTLExitValue){ .kind = FTLExitValue_Dead };
            i += tag;
            continue;
        }
        if (tag < constantTag) {
            const bool isOwn = tag < inJSStackTag;
            FTLExitValue v = { .kind = (uint8_t)(FTLExitValue_InJSStack + tag - (isOwn ? ownRegisterTag : inJSStackTag)) };
            v.place = isOwn ? ownRegister(counts, i) : (VirtualRegister)takeSigned(&b);
            values[i] = FTLExitValue_withLocalsOffset(v, code->osrExitLocalsOffset);
            continue;
        }
        switch (tag) {
        case constantTag: {
            const uint32_t k = takeUnsigned(&b);
            FTL_REQUIRE(k < code->osrExitConstantCount);
            values[i] = (FTLExitValue){ .kind = FTLExitValue_Constant, .constant = code->osrExitConstants[k] };
            break;
        }
        case materializationTag: {
            const uint32_t k = takeUnsigned(&b);
            FTL_REQUIRE(k < d->materializations.size);
            values[i] = (FTLExitValue){ .kind = FTLExitValue_MaterializeNewObject, .newObject = d->materializations.data[k] };
            break;
        }
        case argumentTag: {
            FTLExitValue v = { .kind = FTLExitValue_Argument, .format = takeByte(&b) };
            v.argument = takeUnsigned(&b);
            values[i] = v;
            break;
        }
        default: FTL_REQUIRE(false);
        }
    }
    FTL_REQUIRE(b.at == b.size);
}

static void encodeValueRep(Arena *arena, LEBBytes *to, B3ValueRep rep)
{
    FTL_REQUIRE(rep.kind == B3ValueRep_Register || rep.kind == B3ValueRep_Stack || rep.kind == B3ValueRep_Constant);
    Vector_append(arena, to, rep.kind);
    if (rep.kind == B3ValueRep_Register)
        Vector_append(arena, to, (uint8_t)rep.reg);
    else
        LEB_putSigned(arena, to, rep.kind == B3ValueRep_Stack ? rep.offset : rep.value);
}
static B3ValueRep decodeValueRep(Bytes *b)
{
    const uint8_t kind = takeByte(b);
    FTL_REQUIRE(kind == B3ValueRep_Register || kind == B3ValueRep_Stack || kind == B3ValueRep_Constant);
    if (kind == B3ValueRep_Register)
        return B3ValueRep_reg((Reg)takeByte(b));
    const int64_t v = takeSigned(b);
    return kind == B3ValueRep_Stack ? B3ValueRep_stack((int32_t)v) : B3ValueRep_constant(v);
}

uint32_t FTLOSRExitDescriptor_prepareOSRExit(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset)
{
    FTL_REQUIRE(offset <= params->numReps);
    FTLOSRExit exit = { .kind = kind, .codeOrigin = origin.forExit, .codeOriginForExitProfile = origin.semantic, .wasHoisted = origin.wasHoisted, .dfgNodeIndex = dfgNodeIndex,
        .valueRepsOffset = s->osrExitValueReps.size, .descriptor = d };
    LEB_putUnsigned(s->arena, &s->osrExitValueReps, params->numReps - offset);
    for (uint32_t i = offset; i < params->numReps; i++)
        encodeValueRep(s->arena, &s->osrExitValueReps, params->reps[i]);
    if (kind == ExitKind_WillThrowOutOfMemoryError)
        exit.exitCallSite = FTLState_addCodeOrigin(s, origin.semantic);
    Vector_append(s->arena, &s->osrExits, exit);
    Vector_append(s->arena, &s->osrExitEntrances, (Label){ 0 });
    return s->osrExits.size - 1;
}
static void emitExitThunk(FTLState *s, MacroAssembler *jit, uint32_t index)
{
    s->osrExitEntrances.data[index] = MacroAssembler_label(jit);
    FTLState_nearCallThunk(s, jit, JITThunks_getByGenerator(s->graph->vm, FTL_osrExitGenerationThunkGenerator));
}
uint32_t FTLOSRExitDescriptor_emitOSRExit(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, MacroAssembler *jit, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset)
{
    const uint32_t index = FTLOSRExitDescriptor_prepareOSRExit(d, s, kind, origin, params, dfgNodeIndex, offset);
    emitExitThunk(s, jit, index);
    return index;
}
typedef struct LateExit { FTLState *state; uint32_t index; } LateExit;
static void emitLate(MacroAssembler *jit, void *data)
{
    const LateExit *late = data;
    emitExitThunk(late->state, jit, late->index);
}
uint32_t FTLOSRExitDescriptor_emitOSRExitLater(FTLOSRExitDescriptor *d, FTLState *s, ExitKind kind, DFGNodeOrigin origin, const B3StackmapGenerationParams *params, uint32_t dfgNodeIndex, uint32_t offset)
{
    LateExit *late = Arena_allocate(s->arena, sizeof *late);
    *late = (LateExit){ s, FTLOSRExitDescriptor_prepareOSRExit(d, s, kind, origin, params, dfgNodeIndex, offset) };
    B3StackmapGenerationParams_addLatePath(params, emitLate, late);
    return late->index;
}

typedef enum OriginTag { Origin_Same, Origin_SameFrame, Origin_Whole } OriginTag;
static OriginTag originTag(CodeOrigin o, CodeOrigin before)
{
    if (o.inlineCallFrame != before.inlineCallFrame)
        return Origin_Whole;
    return o.bytecodeIndex == before.bytecodeIndex ? Origin_Same : Origin_SameFrame;
}
static void encodeOrigin(Arena *arena, LEBBytes *to, OriginTag tag, CodeOrigin o, CodeOrigin before)
{
    switch (tag) {
    case Origin_Same: return;
    case Origin_SameFrame: LEB_putSigned(arena, to, (int32_t)(o.bytecodeIndex - before.bytecodeIndex)); return;
    case Origin_Whole:
        LEB_putUnsigned(arena, to, (uintptr_t)o.inlineCallFrame);
        LEB_putUnsigned(arena, to, o.bytecodeIndex);
        return;
    }
}
static CodeOrigin decodeOrigin(Bytes *b, OriginTag tag, CodeOrigin before)
{
    switch (tag) {
    case Origin_Same: return before;
    case Origin_SameFrame: return (CodeOrigin){ before.inlineCallFrame, before.bytecodeIndex + (uint32_t)takeSigned(b) };
    case Origin_Whole: {
        InlineCallFrame *frame = (InlineCallFrame *)(uintptr_t)LEB_getUnsigned(b->data, b->size, &b->at);
        return (CodeOrigin){ frame, takeUnsigned(b) };
    }
    }
    FTL_REQUIRE(false);
    return before;
}

static void *keep(const void *data, size_t bytes) { return bytes ? memcpy(FTL_newZeroed(bytes), data, bytes) : NULL; }

void FTLJITCode_encodeOSRExits(FTLJITCode *code, FTLState *s)
{
    Arena *arena = s->arena;
    LEBBytes to = { 0 };
    const uint32_t count = s->osrExits.size, chunks = (count + exitsPerChunk - 1) / exitsPerChunk;
    uint32_t handlers = 0;
    code->osrExitChunks = chunks ? FTL_newZeroed(chunks * sizeof *code->osrExitChunks) : NULL;
    Vector_for(&s->osrExits, i)
        handlers += FTLOSRExit_isGenericUnwindHandler(&s->osrExits.data[i]);
    code->exceptionHandlerExits = handlers ? FTL_newZeroed(handlers * sizeof *code->exceptionHandlerExits) : NULL;
    FTLOSRExit before = { 0 };
    uint32_t descriptorBefore = 0;
    for (uint32_t i = 0; i < count; i++) {
        const FTLOSRExit *e = &s->osrExits.data[i];
        if (!(i % exitsPerChunk)) {
            code->osrExitChunks[i / exitsPerChunk] = to.size;
            before = (FTLOSRExit){ 0 };
            descriptorBefore = 0;
        }
        const OriginTag tag = originTag(e->codeOrigin, before.codeOrigin), profileTag = originTag(e->codeOriginForExitProfile, e->codeOrigin);
        Vector_append(arena, &to, (uint8_t)e->kind);
        Vector_append(arena, &to, (uint8_t)(tag | profileTag << profileOriginTagShift | (e->wasHoisted ? wasHoistedBit : 0)));
        encodeOrigin(arena, &to, tag, e->codeOrigin, before.codeOrigin);
        encodeOrigin(arena, &to, profileTag, e->codeOriginForExitProfile, e->codeOrigin);
        LEB_putSigned(arena, &to, (int32_t)(e->dfgNodeIndex - before.dfgNodeIndex));
        LEB_putSigned(arena, &to, (int32_t)(e->descriptor->index - descriptorBefore));
        LEB_putSigned(arena, &to, (int32_t)(e->entranceOffset - before.entranceOffset));
        before = *e;
        descriptorBefore = e->descriptor->index;
        if (e->kind == ExitKind_WillThrowOutOfMemoryError)
            LEB_putUnsigned(arena, &to, e->exitCallSite);
        if (FTLOSRExit_isGenericUnwindHandler(e)) {
            code->exceptionHandlerExits[code->exceptionHandlerExitCount].callSite = e->exceptionHandlerCallSite;
            code->exceptionHandlerExits[code->exceptionHandlerExitCount++].offset = to.size;
        }
        const uint32_t end = i + 1 < count ? s->osrExits.data[i + 1].valueRepsOffset : s->osrExitValueReps.size;
        FTL_REQUIRE(e->valueRepsOffset < end);
        for (uint32_t k = e->valueRepsOffset; k < end; k++)
            Vector_append(arena, &to, s->osrExitValueReps.data[k]);
    }
    code->osrExits = keep(to.data, to.size);
    code->osrExitBytes = to.size;
    code->osrExitCount = count;
}

static FTLOSRExit decodeExit(const FTLJITCode *code, Bytes *b, FTLOSRExit *before)
{
    FTLOSRExit e = { .kind = (ExitKind)takeByte(b) };
    const uint8_t flags = takeByte(b);
    e.wasHoisted = flags & wasHoistedBit;
    e.codeOrigin = decodeOrigin(b, (OriginTag)(flags & 3), before->codeOrigin);
    e.codeOriginForExitProfile = decodeOrigin(b, (OriginTag)(flags >> profileOriginTagShift & 3), e.codeOrigin);
    e.dfgNodeIndex = before->dfgNodeIndex + (uint32_t)takeSigned(b);
    const uint32_t descriptor = (before->descriptor ? before->descriptor->index : 0) + (uint32_t)takeSigned(b);
    FTL_REQUIRE(descriptor < code->osrExitDescriptorCount);
    e.descriptor = &code->osrExitDescriptors[descriptor];
    e.entranceOffset = before->entranceOffset + (uint32_t)takeSigned(b);
    if (e.kind == ExitKind_WillThrowOutOfMemoryError)
        e.exitCallSite = takeUnsigned(b);
    e.valueRepsOffset = b->at;
    for (uint32_t n = takeUnsigned(b); n--;)
        decodeValueRep(b);
    return *before = e;
}
FTLOSRExit FTLJITCode_osrExit(const FTLJITCode *code, uint32_t index)
{
    FTL_REQUIRE(index < code->osrExitCount);
    Bytes b = { code->osrExits, code->osrExitBytes, code->osrExitChunks[index / exitsPerChunk] };
    FTLOSRExit before = { 0 };
    for (uint32_t i = index % exitsPerChunk; i--;)
        decodeExit(code, &b, &before);
    return decodeExit(code, &b, &before);
}
uint32_t FTLJITCode_osrExitIndexForEntranceOffset(const FTLJITCode *code, uintptr_t offset)
{
    Bytes b = { code->osrExits, code->osrExitBytes, 0 };
    FTLOSRExit before = { 0 };
    for (uint32_t i = 0; i < code->osrExitCount; i++) {
        if (!(i % exitsPerChunk))
            before = (FTLOSRExit){ 0 };
        if (decodeExit(code, &b, &before).entranceOffset == offset)
            return i;
    }
    FTL_exitFails("the return address is that of an exit", __FILE__, __LINE__);
}
uint32_t FTLJITCode_valueReps(const FTLJITCode *code, uint32_t valueRepsOffset, B3ValueRep *reps)
{
    Bytes b = { code->osrExits, code->osrExitBytes, valueRepsOffset };
    const uint32_t count = takeUnsigned(&b);
    for (uint32_t i = 0; reps && i < count; i++)
        reps[i] = decodeValueRep(&b);
    return count;
}

static FTLExitTimeObjectMaterialization *objectIn(const FTLOSRExitDescriptor *from, const FTLOSRExitDescriptor *to, const FTLExitTimeObjectMaterialization *object)
{
    Vector_for(&from->materializations, i)
        if (from->materializations.data[i] == object)
            return to->materializations.data[i];
    FTL_exitFails("an object that is a field was noted", __FILE__, __LINE__);
}
void FTLJITCode_takeDescriptors(FTLJITCode *code, FTLState *s)
{
    code->osrExitConstants = keep(s->osrExitConstants.data, s->osrExitConstants.size * sizeof(JSValue));
    code->osrExitConstantCount = s->osrExitConstants.size;
    code->osrExitDescriptorCount = s->osrExitDescriptors.size;
    code->osrExitDescriptors = code->osrExitDescriptorCount ? FTL_newZeroed(code->osrExitDescriptorCount * sizeof *code->osrExitDescriptors) : NULL;
    Vector_for(&s->osrExitDescriptors, i) {
        const FTLOSRExitDescriptor *from = s->osrExitDescriptors.data[i];
        FTLOSRExitDescriptor *to = &code->osrExitDescriptors[i];
        *to = *from;
        to->values.data = keep(from->values.data, from->values.size);
        const uint32_t count = from->materializations.size;
        to->materializations.data = count ? FTL_newZeroed(count * sizeof *to->materializations.data) : NULL;
        for (uint32_t k = 0; k < count; k++)
            to->materializations.data[k] = keep(from->materializations.data[k], sizeof **from->materializations.data);
        for (uint32_t k = 0; k < count; k++) {
            FTLExitTimeObjectMaterialization *object = to->materializations.data[k];
            object->properties.data = keep(object->properties.data, object->properties.size * sizeof *object->properties.data);
            Vector_for(&object->properties, n) {
                FTLExitValue *v = &object->properties.data[n].value;
                if (v->kind == FTLExitValue_MaterializeNewObject)
                    v->newObject = objectIn(from, to, v->newObject);
            }
        }
    }
}
void FTLJITCode_freeDescriptors(FTLJITCode *code)
{
    for (uint32_t i = 0; i < code->osrExitDescriptorCount; i++) {
        FTLOSRExitDescriptor *d = &code->osrExitDescriptors[i];
        Vector_for(&d->materializations, k) {
            free(d->materializations.data[k]->properties.data);
            free(d->materializations.data[k]);
        }
        free(d->materializations.data);
        free(d->values.data);
    }
    free(code->osrExitDescriptors);
    free(code->osrExitConstants);
    free(code->osrExits);
    free(code->osrExitChunks);
    free(code->exceptionHandlerExits);
}
