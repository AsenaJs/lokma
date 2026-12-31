/// The row of events and the way back from it. Follows dfg/DFGVariableEventStream.cpp, DFGVariableEvent.h, DFGMinifiedGraph.h and DFGValueSource.h (two-clause BSD).
#include "dfg_codegen.h"
#include <stdlib.h>

enum { eventKindMask = 0x0f, operandKindShift = 4 };

void DFGVariableEventStreamBuilder_append(Arena *arena, DFGVariableEventStreamBuilder *b, DFGVariableEvent event)
{
    if (event.kind == VariableEvent_Reset)
        Vector_append(arena, &b->resetOffsets, b->bytes.size);
    const bool hasOperand = event.kind == VariableEvent_MovHint || event.kind == VariableEvent_SetLocal;
    Vector_append(arena, &b->bytes, (uint8_t)(event.kind | (hasOperand ? event.operand.kind << operandKindShift : 0)));
    switch ((DFGVariableEventKind)event.kind) {
    case VariableEvent_Reset:
        return;
    case VariableEvent_Birth:
    case VariableEvent_Death:
        LEB_putUnsigned(arena, &b->bytes, event.id);
        return;
    case VariableEvent_BirthToFill:
    case VariableEvent_Fill:
        LEB_putUnsigned(arena, &b->bytes, event.id);
        Vector_append(arena, &b->bytes, event.format);
        Vector_append(arena, &b->bytes, event.reg);
        return;
    case VariableEvent_BirthToSpill:
    case VariableEvent_Spill:
        LEB_putUnsigned(arena, &b->bytes, event.id);
        Vector_append(arena, &b->bytes, event.format);
        LEB_putSigned(arena, &b->bytes, event.place);
        return;
    case VariableEvent_MovHint:
        LEB_putUnsigned(arena, &b->bytes, event.id);
        LEB_putSigned(arena, &b->bytes, event.operand.value);
        return;
    case VariableEvent_SetLocal:
        LEB_putSigned(arena, &b->bytes, event.place);
        Vector_append(arena, &b->bytes, event.format);
        LEB_putSigned(arena, &b->bytes, event.operand.value);
        return;
    case VariableEvent_InvalidEventKind:
        break;
    }
    abort();
}
DFGVariableEvent DFGVariableEventStream_decode(const uint8_t *bytes, uint32_t size, uint32_t *offset)
{
    const uint8_t tag = bytes[(*offset)++];
    DFGVariableEvent event = { .kind = tag & eventKindMask, .reg = InvalidReg, .place = InvalidVirtualRegister, .operand.kind = tag >> operandKindShift };
    switch ((DFGVariableEventKind)event.kind) {
    case VariableEvent_Reset:
        return event;
    case VariableEvent_Birth:
    case VariableEvent_Death:
        event.id = (uint32_t)LEB_getUnsigned(bytes, size, offset);
        return event;
    case VariableEvent_BirthToFill:
    case VariableEvent_Fill:
        event.id = (uint32_t)LEB_getUnsigned(bytes, size, offset);
        event.format = bytes[(*offset)++];
        event.reg = bytes[(*offset)++];
        return event;
    case VariableEvent_BirthToSpill:
    case VariableEvent_Spill:
        event.id = (uint32_t)LEB_getUnsigned(bytes, size, offset);
        event.format = bytes[(*offset)++];
        event.place = (VirtualRegister)LEB_getSigned(bytes, size, offset);
        return event;
    case VariableEvent_MovHint:
        event.id = (uint32_t)LEB_getUnsigned(bytes, size, offset);
        event.operand.value = (int32_t)LEB_getSigned(bytes, size, offset);
        return event;
    case VariableEvent_SetLocal:
        event.place = (VirtualRegister)LEB_getSigned(bytes, size, offset);
        event.format = bytes[(*offset)++];
        event.operand.value = (int32_t)LEB_getSigned(bytes, size, offset);
        return event;
    case VariableEvent_InvalidEventKind:
        break;
    }
    abort();
}

/// ValueSource: dead, in the node `id`, or on the stack.
typedef struct Source { enum { SourceIsDead, SourceHasNode, SourceIsOnStack } kind; uint32_t id; VirtualRegister place; uint8_t format; } Source;
typedef struct Info { uint32_t id; bool alive, filled; uint8_t format; Reg reg; VirtualRegister place; } Info;

static ValueRecovery displaced(VirtualRegister place, uint8_t format)
{
    ValueRecovery r = { .source.virtualReg = place };
    switch ((DataFormat)format) {
    case DataFormatInt32: r.technique = Int32DisplacedInJSStack; return r;
    case DataFormatInt52: r.technique = Int52DisplacedInJSStack; return r;
    case DataFormatStrictInt52: r.technique = StrictInt52DisplacedInJSStack; return r;
    case DataFormatDouble: r.technique = DoubleDisplacedInJSStack; return r;
    case DataFormatCell: r.technique = CellDisplacedInJSStack; return r;
    case DataFormatBoolean: r.technique = BooleanDisplacedInJSStack; return r;
    case DataFormatJS: case DataFormatJSInt32: case DataFormatJSDouble: case DataFormatJSCell: case DataFormatJSBoolean: r.technique = DisplacedInJSStack; return r;
    case DataFormatNone: case DataFormatStorage: case DataFormatOSRMarker: case DataFormatDead: break;
    }
    abort();
}
static ValueRecovery inRegister(Reg reg, uint8_t format)
{
    ValueRecovery r = { .source.gpr = reg };
    switch ((DataFormat)format) {
    case DataFormatInt32: r.technique = UnboxedInt32InGPR; return r;
    case DataFormatInt52: r.technique = UnboxedInt52InGPR; return r;
    case DataFormatStrictInt52: r.technique = UnboxedStrictInt52InGPR; return r;
    case DataFormatCell: r.technique = UnboxedCellInGPR; return r;
    case DataFormatDouble: r.technique = UnboxedDoubleInFPR; r.source.fpr = reg; return r;
    case DataFormatJS: case DataFormatJSInt32: case DataFormatJSDouble: case DataFormatJSCell: case DataFormatJSBoolean: r.technique = InGPR; return r;
    case DataFormatNone: case DataFormatBoolean: case DataFormatStorage: case DataFormatOSRMarker: case DataFormatDead: break;
    }
    abort();
}
static const DFGMinifiedNode *minifiedNode(const DFGMinifiedNode *nodes, uint32_t count, uint32_t id)
{
    uint32_t low = 0;
    while (low < count) {
        const uint32_t middle = low + (count - low) / 2;
        if (nodes[middle].id == id)
            return &nodes[middle];
        if (nodes[middle].id < id)
            low = middle + 1;
        else
            count = middle;
    }
    return NULL;
}
static bool tryToSetConstantRecovery(ValueRecovery *r, const DFGMinifiedNode *node)
{
    if (!node)
        return false;
    switch ((DFGMinifiedNodeKind)node->kind) {
    case MinifiedNode_Constant: *r = (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = node->constant }; return true;
    case MinifiedNode_PhantomDirectArguments: *r = (ValueRecovery){ .technique = DirectArgumentsThatWereNotCreated, .source.nodeID = node->id }; return true;
    case MinifiedNode_PhantomClonedArguments: *r = (ValueRecovery){ .technique = ClonedArgumentsThatWereNotCreated, .source.nodeID = node->id }; return true;
    case MinifiedNode_Other: return false;
    }
    abort();
}
static bool hasOperand(DFGOperandCounts c, DFGOperand o)
{
    return o.value >= 0 && (uint32_t)o.value < (o.kind == DFG_OPERAND_ARGUMENT ? c.arguments : o.kind == DFG_OPERAND_LOCAL ? c.locals : c.tmps);
}
void DFGVariableEventStream_reconstruct(const DFGVariableEventStream *s, const DFGMinifiedNode *nodes, uint32_t nodeCount, uint32_t index, DFGOperandCounts counts, ValueRecovery *recoveries)
{
    const uint32_t count = DFGOperandCounts_numberOfOperands(counts);
    if (!index) {
        for (uint32_t i = 0; i < count; i++) {
            const bool isArgument = i < counts.arguments;
            recoveries[i] = i >= counts.arguments + counts.locals ? (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = ValueUndefined }
                : displaced(isArgument ? CallFrame_thisArgumentOffset + (int32_t)i : -1 - (int32_t)(i - counts.arguments), DataFormatJS);
        }
        return;
    }
    uint32_t offset = UINT32_MAX;
    for (uint32_t i = 0; i < s->resetCount && s->resetOffsets[i] < index; i++)
        offset = s->resetOffsets[i];
    if (offset == UINT32_MAX)
        abort();
    Arena arena;
    Arena_begin(&arena);
    Source *sources = Arena_allocate(&arena, (count + 1) * sizeof *sources);
    memset(sources, 0, (count + 1) * sizeof *sources);
    Vector(Info) infos = { 0 };
    while (offset < index) {
        const DFGVariableEvent event = DFGVariableEventStream_decode(s->bytes, s->byteCount, &offset);
        Info *info = NULL;
        switch ((DFGVariableEventKind)event.kind) {
        case VariableEvent_Reset:
        case VariableEvent_InvalidEventKind:
            continue;
        case VariableEvent_MovHint:
            if (hasOperand(counts, event.operand))
                sources[DFGOperandCounts_operandIndex(counts, event.operand)] = (Source){ .kind = SourceHasNode, .id = event.id };
            continue;
        case VariableEvent_SetLocal:
            if (hasOperand(counts, event.operand))
                sources[DFGOperandCounts_operandIndex(counts, event.operand)] = (Source){ .kind = event.format == DataFormatDead ? SourceIsDead : SourceIsOnStack, .place = event.place, .format = event.format };
            continue;
        case VariableEvent_BirthToFill:
        case VariableEvent_BirthToSpill:
        case VariableEvent_Birth:
            Vector_append(&arena, &infos, (Info){ .id = event.id });
            info = &Vector_last(&infos);
            break;
        case VariableEvent_Fill:
        case VariableEvent_Spill:
        case VariableEvent_Death:
            for (uint32_t i = infos.size; i-- && !info;)
                info = infos.data[i].id == event.id ? &infos.data[i] : NULL;
            if (!info)
                abort();
            break;
        }
        info->alive = event.kind != VariableEvent_Death;
        info->filled = event.kind == VariableEvent_BirthToFill || event.kind == VariableEvent_Fill;
        info->format = event.format;
        info->reg = event.reg;
        info->place = event.place;
    }
    if (offset != index)
        abort();
    for (uint32_t i = 0; i < count; i++) {
        const Source *source = &sources[i];
        recoveries[i] = (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = ValueUndefined };
        if (source->kind == SourceIsOnStack)
            recoveries[i] = displaced(source->place, source->format);
        if (source->kind != SourceHasNode)
            continue;
        const Info *info = NULL;
        for (uint32_t k = infos.size; k-- && !info;)
            info = infos.data[k].id == source->id ? &infos.data[k] : NULL;
        if (!info || !info->alive || tryToSetConstantRecovery(&recoveries[i], minifiedNode(nodes, nodeCount, source->id)))
            continue;
        recoveries[i] = info->filled ? inRegister(info->reg, info->format) : displaced(info->place, info->format);
    }
    Arena_end(&arena);
}
