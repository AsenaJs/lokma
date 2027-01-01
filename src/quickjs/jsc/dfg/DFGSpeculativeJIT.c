/// The core of the generator: which register holds what, operands, results, checks, slow ways, the walk over the graph and the one switch. Follows dfg/DFGSpeculativeJIT.h, DFGSpeculativeJIT.cpp,
/// DFGSpeculativeJIT64.cpp, DFGGenerationInfo.h, DFGSlowPathGenerator.h (two-clause BSD).
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"
#include "executable.h"
#include "operations.h"
#include "options.h"
#include "testing.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef DFGSpeculativeJIT J;
enum { int52ShiftAmount = 12 };
static const DFGNodeOrigin noOrigin = { .semantic.bytecodeIndex = invalidBytecodeIndex, .forExit.bytecodeIndex = invalidBytecodeIndex };
#define SELF(name) DFGSpeculativeJIT_##name
#define ARENA j->graph->arena
#define T(n) TrustedImm(n)

_Noreturn void SELF(crash)(J *j, const char *why, const char *file, int line)
{
#if defined(LOKMA_DFG_GATE_INTERCEPT_ABORT) && defined(DFG_GATE_H)
    char text[160];
    snprintf(text, sizeof text, "%s at %s, %s", why, j->currentNode ? DFG_nodeNames[j->currentNode->op] : "none", strrchr(file, '/') ? strrchr(file, '/') + 1 : file);
    DFGGate_leave("assertion of the generator", text, line);
#endif
    fprintf(stderr, "DFG ASSERTION FAILED: %s (%s:%d) while handling node %s, D@%u\n", why, file, line, j->currentNode ? DFG_nodeNames[j->currentNode->op] : "none", j->currentNode ? j->currentNode->index : 0);
    abort();
}

static void appendFill(J *j, DFGGenerationInfo *info, DFGVariableEventKind kind)
{
    DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = kind, .id = info->node->index, .format = info->registerFormat, .reg = info->reg });
}
static void appendSpill(J *j, DFGGenerationInfo *info, DFGVariableEventKind kind, VirtualRegister place)
{
    DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = kind, .id = info->node->index, .format = info->spillFormat, .place = place });
}
static void initInfo(DFGGenerationInfo *info, DFGNode *node, Reg reg, DataFormat format)
{
    *info = (DFGGenerationInfo){ .node = node, .useCount = node->refCount, .reg = reg, .registerFormat = (uint8_t)format };
}
static void fillInfo(J *j, DFGGenerationInfo *info, Reg reg, DataFormat format)
{
    info->registerFormat = (uint8_t)format;
    info->reg = reg;
    if (info->bornForOSR)
        appendFill(j, info, VariableEvent_Fill);
}
void SELF(noticeOSRBirth)(J *j, DFGNode *node)
{
    if (!DFGNode_hasVirtualRegister(node))
        return;
    DFGGenerationInfo *info = SELF(generationInfo)(j, node);
    if (info->node != node || !info->useCount || info->bornForOSR)
        return;
    info->bornForOSR = true;
    if (info->isConstant)
        DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = VariableEvent_Birth, .id = node->index });
    else if (info->registerFormat != DataFormatNone)
        appendFill(j, info, VariableEvent_BirthToFill);
    else if (info->spillFormat != DataFormatNone)
        appendSpill(j, info, VariableEvent_BirthToSpill, node->virtualRegister);
}
void SELF(compileMovHintOf)(J *j, DFGNode *node)
{
    DFGNode *child = DFGEdge_node(node->children.child[0]);
    SELF(noticeOSRBirth)(j, child);
    DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = VariableEvent_MovHint, .id = child->index, .operand = DFGNode_unlinkedOperand(node) });
}
void SELF(recordSetLocal)(J *j, DFGOperand operand, VirtualRegister machineLocal, DataFormat format)
{
    DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = VariableEvent_SetLocal, .operand = operand, .place = machineLocal, .format = (uint8_t)format });
}

static DFGRegisterBank *bankOf(J *j, Reg r) { return r >= firstFPRIndex ? &j->fprs : &j->gprs; }
void SELF(lock)(J *j, Reg r) { DFGRegisterBank_lock(bankOf(j, r), r); }
void SELF(unlock)(J *j, Reg r) { DFGRegisterBank_unlock(bankOf(j, r), r); }
bool SELF(canReuse)(J *j, DFGEdge e) { return SELF(generationInfo)(j, DFGEdge_node(e))->useCount == 1; }
bool SELF(canReuseBoth)(J *j, DFGEdge a, DFGEdge b) { return DFGEdge_node(a) == DFGEdge_node(b) && SELF(generationInfo)(j, DFGEdge_node(a))->useCount == 2; }
void SELF(spill)(J *j, VirtualRegister r)
{
    DFGGenerationInfo *info = SELF(infoFor)(j, r);
    DFG_ASSERT(info->registerFormat != DataFormatNone);
    if (!info->canFill) {
        DataFormat format = info->registerFormat;
        switch (format) {
        case DataFormatInt32:
            store32_rm(j->masm, info->reg, addressFor(r));
            break;
        case DataFormatDouble:
            storeDouble_fm(j->masm, info->reg, addressFor(r));
            break;
        case DataFormatStorage: case DataFormatInt52: case DataFormatStrictInt52:
            store64_rm(j->masm, info->reg, addressFor(r));
            break;
        case DataFormatCell: case DataFormatJS: case DataFormatJSInt32: case DataFormatJSDouble: case DataFormatJSCell: case DataFormatJSBoolean:
            store64_rm(j->masm, info->reg, addressFor(r));
            format |= DataFormatJS;
            break;
        case DataFormatNone: case DataFormatBoolean: case DataFormatOSRMarker: case DataFormatDead:
            DFG_CRASH("no form that is spilled");
        }
        info->spillFormat = (uint8_t)format;
        info->canFill = true;
    }
    info->registerFormat = DataFormatNone;
    if (info->bornForOSR)
        appendSpill(j, info, VariableEvent_Spill, r);
}
static Reg allocateFrom(J *j, DFGRegisterBank *bank)
{
    VirtualRegister spillMe;
    const Reg r = DFGRegisterBank_allocate(bank, &spillMe);
    if (spillMe != InvalidVirtualRegister)
        SELF(spill)(j, spillMe);
    return r;
}
Reg SELF(allocate)(J *j) { return allocateFrom(j, &j->gprs); }
Reg SELF(fprAllocate)(J *j) { return allocateFrom(j, &j->fprs); }
Reg SELF(allocateSpecific)(J *j, Reg r)
{
    const VirtualRegister spillMe = DFGRegisterBank_allocateSpecific(bankOf(j, r), r);
    if (spillMe != InvalidVirtualRegister)
        SELF(spill)(j, spillMe);
    return r;
}
void SELF(use)(J *j, DFGEdge e)
{
    DFGNode *node = DFGEdge_node(e);
    if (!(node->flags & NodeResultMask))
        return;
    DFGGenerationInfo *info = SELF(generationInfo)(j, node);
    DFG_ASSERT(info->useCount && info->node == node);
    if (--info->useCount)
        return;
    if (info->bornForOSR)
        DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = VariableEvent_Death, .id = node->index });
    if (info->registerFormat != DataFormatNone)
        DFGRegisterBank_release(bankOf(j, info->reg), info->reg);
}
void SELF(useChildren)(J *j, DFGNode *node)
{
    DFG_DO_TO_CHILDREN(j->graph, node, edge)
        SELF(use)(j, *edge);
}
static void releaseAll(J *j, DFGRegisterBank *bank)
{
    for (uint32_t i = 0; i < bank->count; i++) {
        if (bank->data[i].name != InvalidVirtualRegister) {
            SELF(spill)(j, bank->data[i].name);
            DFGRegisterBank_release(bank, bank->registers[i]);
        }
    }
}
void SELF(flushRegisters)(J *j) { releaseAll(j, &j->gprs); releaseAll(j, &j->fprs); }
bool SELF(isFlushed)(J *j)
{
    for (uint32_t i = 0; i < 32; i++) {
        if (j->gprs.data[i].name != InvalidVirtualRegister || j->fprs.data[i].name != InvalidVirtualRegister)
            return false;
    }
    return true;
}
RegisterSet SELF(usedRegisters)(J *j)
{
    RegisterSet s = RegisterSet_reservedHardwareRegisters();
    for (uint32_t i = 0; i < j->gprs.count; i++)
        s.bits |= DFGRegisterBank_isInUse(&j->gprs, j->gprs.registers[i]) ? RegisterSet_bit(j->gprs.registers[i]) : 0;
    for (uint32_t i = 0; i < j->fprs.count; i++)
        s.bits |= DFGRegisterBank_isInUse(&j->fprs, j->fprs.registers[i]) ? RegisterSet_bit(j->fprs.registers[i]) : 0;
    s.bits |= RegisterSet_bit(callFrameRegister) | RegisterSet_bit(stackPointerRegister) | RegisterSet_bit(jitDataRegister) | RegisterSet_bit(numberTagRegister) | RegisterSet_bit(notCellMaskRegister);
    return s;
}

static DFGAbstractValue *valueOf(J *j, DFGEdge e) { return DFGInPlaceAbstractState_forNode(j->state, DFGNodeFlowProjection_of(DFGEdge_node(e))); }
void SELF(filter)(J *j, DFGEdge e, SpeculatedType passes)
{
    if (DFGAbstractValue_filterType(valueOf(j, e), j->graph, passes) == DFG_Contradiction)
        j->state->isValid = false;
}
bool SELF(needsTypeCheck)(J *j, DFGEdge e, SpeculatedType passes) { return !DFGAbstractValue_isType(valueOf(j, e), passes); }

/// What no register can be: the check always leaves, or nobody comes here.
static bool isContradiction(J *j, DFGEdge e, SpeculatedType passes, SpeculatedType *type)
{
    DFGAbstractValue *value = valueOf(j, e);
    *type = value->type;
    SELF(filter)(j, e, passes);
    if (!DFGAbstractValue_isClear(value))
        return false;
    if (!*type)
        SELF(terminateUnreachableNode)(j);
    else if (DFG_mayHaveTypeCheck(DFGEdge_useKind(e)))
        SELF(terminateSpeculativeExecution)(j, ExitKind_BadType, InvalidReg, NULL);
    return true;
}
static JSValue constantOf(DFGNode *node) { return DFGNode_constant(node)->value; }
static int64_t anyInt(J *j, JSValue v)
{
    if (JSValue_isInt32(v))
        return JSValue_asInt32(v);
    DFG_ASSERT(JSValue_isDouble(v));
    return (int64_t)JSValue_asDouble(v);
}
static double numberOf(J *j, JSValue v)
{
    DFG_ASSERT(JSValue_isNumber(v));
    return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v);
}
static uint64_t doubleBits(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, 8);
    return bits;
}
#define FILL_BEGIN \
    DFGNode *node = DFGEdge_node(e); \
    const VirtualRegister place = node->virtualRegister; \
    DFGGenerationInfo *info = SELF(infoFor)(j, place); \
    DFG_ASSERT(info->node == node && info->useCount)

Reg SELF(fillJSValue)(J *j, DFGEdge e)
{
    FILL_BEGIN;
    switch ((DataFormat)info->registerFormat) {
    case DataFormatNone: {
        const Reg r = SELF(allocate)(j);
        if (DFGNode_hasConstant(node)) {
            moveValue(j->masm, constantOf(node), r, HaveTagRegisters);
            DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderConstant);
            fillInfo(j, info, r, DataFormatJS);
            return r;
        }
        DataFormat format = info->spillFormat;
        DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderSpilled);
        if (format == DataFormatInt32) {
            load32_mr(j->masm, addressFor(place), r);
            boxInt32(j->masm, r, r);
            format = DataFormatJSInt32;
        } else {
            DFG_ASSERT(format & DataFormatJS);
            load64_mr(j->masm, addressFor(place), r);
        }
        fillInfo(j, info, r, format);
        return r;
    }
    case DataFormatInt32: {
        const Reg r = info->reg;
        if (DFGRegisterBank_isLocked(&j->gprs, r)) {
            const Reg result = SELF(allocate)(j);
            boxInt32(j->masm, r, result);
            return result;
        }
        SELF(lock)(j, r);
        boxInt32(j->masm, r, r);
        fillInfo(j, info, r, DataFormatJSInt32);
        return r;
    }
    case DataFormatCell: case DataFormatJS: case DataFormatJSInt32: case DataFormatJSDouble: case DataFormatJSCell: case DataFormatJSBoolean:
        SELF(lock)(j, info->reg);
        return info->reg;
    case DataFormatStorage: case DataFormatDouble: case DataFormatInt52: case DataFormatStrictInt52: case DataFormatBoolean: case DataFormatOSRMarker: case DataFormatDead:
        break;
    }
    DFG_CRASH("Bad data format");
}
static Reg fillInt32(J *j, DFGEdge e, bool strict, DataFormat *returned)
{
    SpeculatedType type;
    if (isContradiction(j, e, SpecInt32Only, &type)) {
        *returned = DataFormatInt32;
        return SELF(allocate)(j);
    }
    FILL_BEGIN;
    if (info->registerFormat == DataFormatNone) {
        const Reg r = SELF(allocate)(j);
        if (DFGNode_hasConstant(node)) {
            DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderConstant);
            DFG_ASSERT(JSValue_isInt32(constantOf(node)));
            move32_ir(j->masm, ScriptImm(JSValue_asInt32(constantOf(node))), r);
            fillInfo(j, info, r, DataFormatInt32);
            *returned = DataFormatInt32;
            return r;
        }
        const DataFormat spilled = info->spillFormat;
        DFG_ASSERT(spilled & DataFormatJS || spilled == DataFormatInt32);
        DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderSpilled);
        if (spilled == DataFormatInt32 || (strict && spilled == DataFormatJSInt32)) {
            load32_mr(j->masm, addressFor(place), r);
            fillInfo(j, info, r, DataFormatInt32);
            *returned = DataFormatInt32;
            return r;
        }
        load64_mr(j->masm, addressFor(place), r);
        fillInfo(j, info, r, spilled == DataFormatJSInt32 ? DataFormatJSInt32 : DataFormatJS);
        SELF(unlock)(j, r);
    }
    const Reg r = info->reg;
    switch ((DataFormat)info->registerFormat) {
    case DataFormatInt32:
        SELF(lock)(j, r);
        *returned = DataFormatInt32;
        return r;
    case DataFormatJS:
        SELF(lock)(j, r);
        if (type & ~SpecInt32Only)
            SELF(speculationCheckJump)(j, ExitKind_BadType, r, node, branchIfNotInt32(j->masm, r));
        fillInfo(j, info, r, DataFormatJSInt32);
        SELF(unlock)(j, r);
        [[fallthrough]];
    case DataFormatJSInt32: {
        if (!strict) {
            SELF(lock)(j, r);
            *returned = DataFormatJSInt32;
            return r;
        }
        Reg result = r;
        if (DFGRegisterBank_isLocked(&j->gprs, r))
            result = SELF(allocate)(j);
        else {
            SELF(lock)(j, r);
            fillInfo(j, info, r, DataFormatInt32);
        }
        zeroExtend32ToWord_rr(j->masm, r, result);
        *returned = DataFormatInt32;
        return result;
    }
    case DataFormatNone: case DataFormatJSDouble: case DataFormatCell: case DataFormatJSCell: case DataFormatJSBoolean: case DataFormatDouble: case DataFormatStorage: case DataFormatInt52:
    case DataFormatStrictInt52: case DataFormatBoolean: case DataFormatOSRMarker: case DataFormatDead:
        break;
    }
    DFG_CRASH("Bad data format");
}
Reg SELF(fillSpeculateInt32)(J *j, DFGEdge e, DataFormat *format) { return fillInt32(j, e, false, format); }
Reg SELF(fillSpeculateInt32Strict)(J *j, DFGEdge e)
{
    DataFormat format;
    const Reg r = fillInt32(j, e, true, &format);
    DFG_ASSERT(format == DataFormatInt32);
    return r;
}
static void shiftInt52(J *j, DataFormat from, DataFormat to, Reg r)
{
    if (from == to)
        return;
    if (to == DataFormatInt52)
        lshift64_ir(j->masm, T(int52ShiftAmount), r);
    else
        rshift64_ir(j->masm, T(int52ShiftAmount), r);
}
Reg SELF(fillSpeculateInt52)(J *j, DFGEdge e, DataFormat wanted)
{
    SpeculatedType type;
    if (isContradiction(j, e, SpecInt52Any, &type))
        return SELF(allocate)(j);
    FILL_BEGIN;
    if (info->registerFormat == DataFormatNone) {
        const Reg r = SELF(allocate)(j);
        if (DFGNode_hasConstant(node)) {
            DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderConstant);
            const int64_t value = anyInt(j, constantOf(node));
            move_ir(j->masm, ScriptImm(wanted == DataFormatInt52 ? (int64_t)((uint64_t)value << int52ShiftAmount) : value), r);
            fillInfo(j, info, r, wanted);
            return r;
        }
        DFG_ASSERT(info->spillFormat == DataFormatInt52 || info->spillFormat == DataFormatStrictInt52);
        DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderSpilled);
        load64_mr(j->masm, addressFor(place), r);
        shiftInt52(j, info->spillFormat, wanted, r);
        fillInfo(j, info, r, wanted);
        return r;
    }
    const DataFormat had = info->registerFormat;
    DFG_ASSERT(had == DataFormatInt52 || had == DataFormatStrictInt52);
    Reg r = info->reg;
    const bool wasLocked = DFGRegisterBank_isLocked(&j->gprs, r);
    SELF(lock)(j, r);
    if (had == wanted)
        return r;
    if (wasLocked) {
        const Reg result = SELF(allocate)(j);
        move_rr(j->masm, r, result);
        SELF(unlock)(j, r);
        r = result;
    } else
        fillInfo(j, info, r, wanted);
    shiftInt52(j, had, wanted, r);
    return r;
}
Reg SELF(fillSpeculateDouble)(J *j, DFGEdge e)
{
    FILL_BEGIN;
    DFG_ASSERT(DFG_isDouble(DFGEdge_useKind(e)) && (node->flags & NodeResultMask) == NodeResultDouble);
    if (info->registerFormat != DataFormatNone) {
        DFG_ASSERT(info->registerFormat == DataFormatDouble);
        SELF(lock)(j, info->reg);
        return info->reg;
    }
    if (DFGNode_hasConstant(node)) {
        const JSValue value = constantOf(node);
        if (!JSValue_isNumber(value)) {
            if (DFG_mayHaveTypeCheck(DFGEdge_useKind(e)))
                SELF(terminateSpeculativeExecution)(j, ExitKind_BadType, InvalidReg, NULL);
            return SELF(fprAllocate)(j);
        }
        const Reg f = SELF(fprAllocate)(j);
        const uint64_t bits = doubleBits(numberOf(j, value));
        if (!bits)
            moveZeroToDouble_f(j->masm, f);
        else {
            const Reg r = SELF(allocate)(j);
            move_ir(j->masm, ScriptImm((int64_t)bits), r);
            move64ToDouble_rf(j->masm, r, f);
            SELF(unlock)(j, r);
        }
        DFGRegisterBank_retain(&j->fprs, f, place, SpillOrderDouble);
        fillInfo(j, info, f, DataFormatDouble);
        return f;
    }
    DFG_ASSERT(info->spillFormat == DataFormatDouble);
    const Reg f = SELF(fprAllocate)(j);
    loadDouble_mf(j->masm, addressFor(place), f);
    DFGRegisterBank_retain(&j->fprs, f, place, SpillOrderDouble);
    fillInfo(j, info, f, DataFormatDouble);
    return f;
}
/// A boolean is tested with the bits of `false` taken out, so the exit has to put them back.
static void checkBoolean(J *j, Reg r, DFGNode *node)
{
    xor64_ir(j->masm, T(ValueFalse), r);
    const DFGSpeculationRecovery recovery = { .type = DFG_BooleanSpeculationCheck, .dest = r, .src = InvalidReg };
    JumpList jumps = { 0 };
    JumpList_append(j->masm, &jumps, branchTest64_cri(j->masm, NonZero, r, T(~1)));
    SELF(speculationCheck)(j, ExitKind_BadType, r, node, &jumps, &recovery);
    xor64_ir(j->masm, T(ValueFalse), r);
}
static Reg fillCellOrBoolean(J *j, DFGEdge e, bool isCell)
{
    const SpeculatedType passes = isCell ? SpecCellCheck : SpecBoolean;
    const DataFormat proved = isCell ? DataFormatJSCell : DataFormatJSBoolean;
    SpeculatedType type;
    if (isContradiction(j, e, passes, &type))
        return SELF(allocate)(j);
    FILL_BEGIN;
    Reg r = info->reg;
    if (info->registerFormat == DataFormatNone) {
        r = SELF(allocate)(j);
        if (DFGNode_hasConstant(node)) {
            DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderConstant);
            move_ir(j->masm, T((int64_t)constantOf(node)), r);
            fillInfo(j, info, r, proved);
            return r;
        }
        DFG_ASSERT(info->spillFormat & DataFormatJS);
        DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderSpilled);
        load64_mr(j->masm, addressFor(place), r);
        fillInfo(j, info, r, DataFormatJS);
    } else {
        SELF(lock)(j, r);
        if (info->registerFormat == proved || (isCell && info->registerFormat == DataFormatCell))
            return r;
        DFG_ASSERT(info->registerFormat == DataFormatJS);
    }
    if (type & ~passes) {
        if (isCell)
            SELF(speculationCheckJump)(j, ExitKind_BadType, r, node, branchIfNotCell(j->masm, r));
        else
            checkBoolean(j, r, node);
    }
    fillInfo(j, info, r, proved);
    return r;
}
Reg SELF(fillSpeculateCell)(J *j, DFGEdge e) { return fillCellOrBoolean(j, e, true); }
Reg SELF(fillSpeculateBoolean)(J *j, DFGEdge e) { return fillCellOrBoolean(j, e, false); }
Reg SELF(fillStorage)(J *j, DFGEdge e)
{
    FILL_BEGIN;
    if (info->registerFormat == DataFormatStorage) {
        SELF(lock)(j, info->reg);
        return info->reg;
    }
    if (info->registerFormat != DataFormatNone || info->spillFormat != DataFormatStorage)
        return SELF(fillSpeculateCell)(j, e);
    const Reg r = SELF(allocate)(j);
    DFGRegisterBank_retain(&j->gprs, r, place, SpillOrderSpilled);
    load64_mr(j->masm, addressFor(place), r);
    fillInfo(j, info, r, DataFormatStorage);
    return r;
}

DFGRegisterOperand DFGRegisterOperand_begin(J *j, DFGRegisterOperandKind kind, DFGEdge e, bool manual)
{
    const DFGUseKind use = DFGEdge_useKind(e);
    if (!manual) {
        switch (kind) {
        case DFG_JSValue: DFG_ASSERT(use == UntypedUse); break;
        case DFG_SpeculateInt32: case DFG_SpeculateStrictInt32: DFG_ASSERT(DFG_isInt32(use)); break;
        case DFG_SpeculateInt52: case DFG_SpeculateStrictInt52: DFG_ASSERT(use == Int52RepUse); break;
        case DFG_SpeculateDouble: DFG_ASSERT(DFG_isDouble(use)); break;
        case DFG_SpeculateCell: DFG_ASSERT(DFG_isCell(use)); break;
        case DFG_SpeculateBoolean: DFG_ASSERT(use == BooleanUse || use == KnownBooleanUse); break;
        case DFG_Storage: DFG_ASSERT(use == UntypedUse || use == KnownCellUse || use == KnownStorageUse || use == CellUse); break;
        case DFG_Temporary: DFG_CRASH("a temporary has no edge");
        }
    }
    DFGRegisterOperand o = { j, e, (uint8_t)kind, InvalidReg, DataFormatNone };
    if (SELF(generationInfo)(j, DFGEdge_node(e))->registerFormat != DataFormatNone)
        DFGRegisterOperand_reg(&o);
    return o;
}
Reg DFGRegisterOperand_reg(DFGRegisterOperand *o)
{
    J *j = o->jit;
    if (o->reg != InvalidReg)
        return o->reg;
    switch ((DFGRegisterOperandKind)o->kind) {
    case DFG_JSValue: o->reg = SELF(fillJSValue)(j, o->edge); break;
    case DFG_SpeculateInt32: o->reg = SELF(fillSpeculateInt32)(j, o->edge, &o->format); break;
    case DFG_SpeculateStrictInt32: o->reg = SELF(fillSpeculateInt32Strict)(j, o->edge); o->format = DataFormatInt32; break;
    case DFG_SpeculateInt52: o->reg = SELF(fillSpeculateInt52)(j, o->edge, DataFormatInt52); break;
    case DFG_SpeculateStrictInt52: o->reg = SELF(fillSpeculateInt52)(j, o->edge, DataFormatStrictInt52); break;
    case DFG_SpeculateDouble: o->reg = SELF(fillSpeculateDouble)(j, o->edge); break;
    case DFG_SpeculateCell: o->reg = SELF(fillSpeculateCell)(j, o->edge); break;
    case DFG_SpeculateBoolean: o->reg = SELF(fillSpeculateBoolean)(j, o->edge); break;
    case DFG_Storage: o->reg = SELF(fillStorage)(j, o->edge); break;
    case DFG_Temporary: DFG_CRASH("a temporary without a register");
    }
    return o->reg;
}
DataFormat DFGRegisterOperand_format(DFGRegisterOperand *o)
{
    DFGRegisterOperand_reg(o);
    return o->format;
}
void DFGRegisterOperand_use(DFGRegisterOperand *o) { SELF(use)(o->jit, o->edge); }
void DFGRegisterOperand_end(DFGRegisterOperand *o)
{
    if (o->reg != InvalidReg)
        SELF(unlock)(o->jit, o->reg);
    o->reg = InvalidReg;
}
static DFGRegisterOperand temporary(J *j, Reg r) { return (DFGRegisterOperand){ j, DFG_NO_EDGE, DFG_Temporary, r, DataFormatNone }; }
DFGRegisterOperand DFGRegisterOperand_temporary(J *j) { return temporary(j, SELF(allocate)(j)); }
DFGRegisterOperand DFGRegisterOperand_fprTemporary(J *j) { return temporary(j, SELF(fprAllocate)(j)); }
DFGRegisterOperand DFGRegisterOperand_specific(J *j, Reg r) { return temporary(j, SELF(allocateSpecific)(j, r)); }
DFGRegisterOperand DFGRegisterOperand_reuse(DFGRegisterOperand *a, DFGRegisterOperand *b)
{
    J *j = a->jit;
    DFGRegisterOperand *of = SELF(canReuse)(j, a->edge) || (b && SELF(canReuseBoth)(j, a->edge, b->edge)) ? a : b && SELF(canReuse)(j, b->edge) ? b : NULL;
    const Reg r = of ? DFGRegisterOperand_reg(of) : InvalidReg;
    const bool isNodesOwn = of && SELF(generationInfo)(j, DFGEdge_node(of->edge))->reg == r && SELF(generationInfo)(j, DFGEdge_node(of->edge))->registerFormat != DataFormatNone;
    if (!of || !isNodesOwn)
        return r != InvalidReg && r >= firstFPRIndex ? DFGRegisterOperand_fprTemporary(j) : a->kind == DFG_SpeculateDouble ? DFGRegisterOperand_fprTemporary(j) : DFGRegisterOperand_temporary(j);
    SELF(lock)(j, r);
    return temporary(j, r);
}

void SELF(initResult)(J *j, Reg r, DFGNode *node, DataFormat format, DFGSpillOrder order)
{
    DFG_ASSERT(node->refCount && DFGNode_hasVirtualRegister(node));
    DFGRegisterBank_retain(bankOf(j, r), r, node->virtualRegister, order);
    initInfo(SELF(generationInfo)(j, node), node, r, format);
}
#define DFG_ONE(name, format, order) \
    void SELF(name##Used)(J *j, Reg r, DFGNode *node) { SELF(initResult)(j, r, node, format, order); } \
    void SELF(name)(J *j, Reg r, DFGNode *node) { SELF(useChildren)(j, node); SELF(name##Used)(j, r, node); }
DFG_RESULTS(DFG_ONE)
#undef DFG_ONE
void SELF(unblessedBooleanResult)(J *j, Reg r, DFGNode *node)
{
    or32_ir(j->masm, T(ValueFalse), r);
    SELF(blessedBooleanResult)(j, r, node);
}
void SELF(noResult)(J *j, DFGNode *node) { SELF(useChildren)(j, node); }

static uint32_t appendExit(J *j, ExitKind kind, Reg value, MethodOfGettingAValueProfile profile, const JumpList *jumps, uint32_t streamIndex)
{
    DFGOSRExitCompilationInfo info = { 0 };
    if (jumps) {
        Vector_for(jumps, i)
            JumpList_append(j->masm, &info.failureJumps, jumps->data[i]);
    }
    Vector_append(ARENA, &j->exitInfo, info);
    const DFGOSRExit exit = {
        .base = { .kind = (uint8_t)kind, .wasHoisted = j->origin.wasHoisted, .codeOrigin = j->origin.forExit, .codeOriginForExitProfile = j->origin.semantic, .dfgNodeIndex = j->currentNode ? j->currentNode->index : 0 },
        .valueRegister = value, .profile = profile, .recoveryIndex = UINT32_MAX, .streamIndex = streamIndex,
    };
    if (!j->origin.exitOK && j->currentNode)
        DFG_ASSERT(OSRExitBase_isExceptionHandler(&exit.base) && DFG_mayExit(j->graph, j->currentNode) == DFG_ExitsForExceptions);
    Vector_append(ARENA, &j->exits, exit);
    return j->exits.size - 1;
}
/// doOSRExitFuzzing: each speculation has a number; if the state of Fuzz_OSRExitStatic names one (fireOSRExitFuzzAtStatic), only that one asks.
static bool doOSRExitFuzzing(void)
{
    FuzzState *state = &fuzzStates[Fuzz_OSRExitStatic];
    const uint32_t number = ++state->count;
    return !state->fireAt || number == state->fireAt;
}
#if defined(__x86_64__) || defined(_M_X64)
#define pushToSave_r push_r
#define popToRestore_r pop_r
#endif
/// A check that fails although nothing is wrong, when the code has counted up to fireOSRExitFuzzAt. One with a recovery never does, as in JavaScriptCore: it would take back what was not done. The count is fuzzStates[Fuzz_OSRExit].count.
static void emitOSRExitFuzzCheck(J *j, JumpList *jumps)
{
    if (!Options.useOSRExitFuzz)
        return;
    const CodeBlock *baseline = DFGGraph_baselineCodeBlockFor(j->graph, j->origin.semantic.inlineCallFrame);
    if (!baseline->ownerExecutable->canUseOSRExitFuzzing || !doOSRExitFuzzing())
        return;
    MacroAssembler *m = j->masm;
    const AbsoluteAddress count = { &fuzzStates[Fuzz_OSRExit].count };
    const uint32_t at = Options.fireOSRExitFuzzAt, atOrAfter = Options.fireOSRExitFuzzAtOrAfter;
    pushToSave_r(m, regT0);
    load32_ar(m, count, regT0);
    add32_ir(m, T(1), regT0);
    store32_ra(m, regT0, count);
    if (at || atOrAfter) {
        const Jump ok = branch32_cri(m, atOrAfter ? Below : NotEqual, regT0, T((int32_t)(atOrAfter ? atOrAfter : at)));
        popToRestore_r(m, regT0);
        JumpList_append(m, jumps, MacroAssembler_jump(m));
        Jump_link(m, ok);
    }
    popToRestore_r(m, regT0);
}
void SELF(speculationCheck)(J *j, ExitKind kind, Reg value, DFGNode *node, const JumpList *given, const DFGSpeculationRecovery *recovery)
{
    if (!j->compileOkay)
        return;
    JumpList all = { 0 };
    const JumpList *jumps = given;
    if (Options.useOSRExitFuzz && given && !recovery) {
        Vector_for(given, i)
            JumpList_append(j->masm, &all, given->data[i]);
        emitOSRExitFuzzCheck(j, &all);
        jumps = &all;
    }
    const uint32_t exit = appendExit(j, kind, value, DFGGraph_methodOfGettingAValueProfileFor(j->graph, j->currentNode, node), jumps, SELF(streamIndex)(j));
    if (recovery) {
        j->exits.data[exit].recoveryIndex = j->recoveries.size;
        Vector_append(ARENA, &j->recoveries, *recovery);
    }
}
void SELF(speculationCheckJump)(J *j, ExitKind kind, Reg value, DFGNode *node, Jump jump)
{
    JumpList jumps = { 0 };
    JumpList_append(j->masm, &jumps, jump);
    SELF(speculationCheck)(j, kind, value, node, &jumps, NULL);
}
void SELF(typeCheck)(J *j, Reg value, DFGEdge e, SpeculatedType passes, Jump jump)
{
    DFG_ASSERT(SELF(needsTypeCheck)(j, e, passes));
    SELF(filter)(j, e, passes);
    SELF(speculationCheckJump)(j, ExitKind_BadType, value, DFGEdge_node(e), jump);
}
void SELF(terminateSpeculativeExecution)(J *j, ExitKind kind, Reg value, DFGNode *node)
{
    if (!j->compileOkay)
        return;
    SELF(speculationCheckJump)(j, kind, value, node, MacroAssembler_jump(j->masm));
    j->compileOkay = false;
}
void SELF(terminateUnreachableNode)(J *j)
{
    if (!j->compileOkay)
        return;
    j->compileOkay = false;
    breakpoint(j->masm);
}

static bool typeRangeOf(DFGUseKind use, uint8_t *type)
{
    switch (use) {
#define ONE(kind, jsType) case kind##Use: *type = jsType; return true;
    ONE(Function, JSFunctionType) ONE(FinalObject, FinalObjectType) ONE(RegExpObject, RegExpObjectType) ONE(Array, ArrayType) ONE(ProxyObject, ProxyObjectType) ONE(DerivedArray, DerivedArrayType)
    ONE(PromiseObject, JSPromiseType) ONE(DateObject, JSDateType) ONE(MapObject, JSMapType) ONE(SetObject, JSSetType) ONE(MapIteratorObject, JSMapIteratorType) ONE(SetIteratorObject, JSSetIteratorType)
    ONE(WeakMapObject, JSWeakMapType) ONE(WeakSetObject, JSWeakSetType) ONE(DataViewObject, DataViewType) ONE(Symbol, SymbolType) ONE(HeapBigInt, HeapBigIntType) ONE(StringObject, StringObjectType)
#undef ONE
    default: return false;
    }
}
void SELF(speculateCellKind)(J *j, DFGEdge e, GPRReg cell, DFGUseKind use)
{
    uint8_t type;
    if (typeRangeOf(use, &type))
        DFG_TYPE_CHECK(cell, e, DFG_typeFilterFor(use), branchIfNotType(j->masm, cell, type, type));
    else if (use == ObjectUse)
        DFG_TYPE_CHECK(cell, e, SpecObject, branchIfNotObject(j->masm, cell));
    else if (use == StringUse)
        DFG_TYPE_CHECK(cell, e, SpecString | ~SpecCellCheck, branchIfNotString(j->masm, cell));
    else if (use == StringIdentUse) {
        SELF(speculateCellKind)(j, e, cell, StringUse);
        if (SELF(needsTypeCheck)(j, e, SpecStringIdent)) {
            DFG_GPR_TEMPORARY(temp);
            SELF(speculateStringIdentAndLoadStorage)(j, e, cell, DFG_reg(temp));
        }
    } else if (use == StringOrStringObjectUse) {
        if (!SELF(needsTypeCheck)(j, e, SpecString | SpecStringObject))
            return;
        DFG_GPR_TEMPORARY(temp);
        const Reg type8 = DFG_reg(temp);
        load8_mr(j->masm, (Address){ cell, offsetof(JSCell, type) }, type8);
        const Jump isString = branch32_cri(j->masm, Equal, type8, T(StringType));
        SELF(speculationCheckJump)(j, ExitKind_BadType, cell, DFGEdge_node(e), branch32_cri(j->masm, NotEqual, type8, T(StringObjectType)));
        Jump_link(j->masm, isString);
        SELF(filter)(j, e, SpecString | SpecStringObject);
    } else
        DFG_CRASH("speculateCellKind: this use kind is no cell");
}
void SELF(speculateStringIdentAndLoadStorage)(J *j, DFGEdge e, GPRReg string, GPRReg storage)
{
    load64_mr(j->masm, (Address){ string, offsetof(JSString, fiber) }, storage);
    if (!SELF(needsTypeCheck)(j, e, SpecStringIdent | ~SpecString))
        return;
    const JumpList notIdent = branchIfNotAtomStringImpl(j->masm, string, storage, true);
    SELF(speculationCheck)(j, ExitKind_BadStringType, string, DFGEdge_node(e), &notIdent, NULL);
    SELF(filter)(j, e, SpecStringIdent | ~SpecString);
}
void SELF(convertAnyInt)(J *j, DFGEdge e, GPRReg result, bool canIgnoreNegativeZero)
{
    MacroAssembler *m = j->masm;
    DFG_OPERAND_MANUAL(value, JSValue, e);
    DFG_GPR_TEMPORARY(scratch1);
    DFG_FPR_TEMPORARY(scratch2);
    DFG_FPR_TEMPORARY(scratch3);
    const Reg v = DFG_reg(value);
    JumpList failures = { 0 };
    JumpList_append(m, &failures, branchIfNotNumber(m, v));
    const Jump notInt32 = branchIfNotInt32(m, v);
    signExtend32To64_rr(m, v, result);
    const Jump done = MacroAssembler_jump(m);
    Jump_link(m, notInt32);
    unboxDouble(m, v, result, DFG_reg(scratch2));
    branchConvertDoubleToInt52(m, DFG_reg(scratch2), result, &failures, DFG_reg(scratch1), DFG_reg(scratch3), canIgnoreNegativeZero);
    Jump_link(m, done);
    SELF(filter)(j, e, SpecInt32Only | SpecAnyIntAsDouble | (canIgnoreNegativeZero ? SpecDoubleReal : 0));
    SELF(speculationCheck)(j, ExitKind_BadType, v, DFGEdge_node(e), &failures, NULL);
}
static void speculateOrOther(J *j, DFGEdge e, SpeculatedType cells)
{
    DFG_OPERAND_MANUAL(operand, JSValue, e);
    DFG_GPR_TEMPORARY(temp);
    const Reg r = DFG_reg(operand);
    const Jump notCell = branchIfNotCell(j->masm, r);
    if (cells == SpecObject)
        DFG_TYPE_CHECK(r, e, ~SpecCellCheck | SpecObject, branchIfNotObject(j->masm, r));
    else if (cells == SpecString)
        DFG_TYPE_CHECK(r, e, ~SpecCellCheck | SpecString, branchIfNotString(j->masm, r));
    const Jump done = MacroAssembler_jump(j->masm);
    Jump_link(j->masm, notCell);
    DFG_TYPE_CHECK(r, e, SpecCellCheck | SpecOther, branchIfNotOther(j->masm, r, DFG_reg(temp)));
    Jump_link(j->masm, done);
}
static void speculateNeither(J *j, DFGEdge e, DFGUseKind use)
{
    DFG_OPERAND_MANUAL(operand, JSValue, e);
    const Reg r = DFG_reg(operand);
    JumpList done = { 0 };
    if (SELF(needsTypeCheck)(j, e, ~SpecInt32Only))
        JumpList_append(j->masm, &done, branchIfInt32(j->masm, r));
    DFG_TYPE_CHECK(r, e, ~SpecFullDouble, branchIfNumber(j->masm, r));
    if (use != NotDoubleUse) {
        if (SELF(needsTypeCheck)(j, e, SpecCell))
            JumpList_append(j->masm, &done, branchIfNotCell(j->masm, r));
        const bool texts = use == NeitherDoubleNorHeapBigIntNorStringUse;
        DFG_TYPE_CHECK(r, e, ~(texts ? SpecString | SpecHeapBigInt : SpecHeapBigInt), branchIfType(j->masm, r, texts ? StringType : HeapBigIntType, HeapBigIntType));
    }
    JumpList_link(j->masm, &done);
}
void SELF(speculate)(J *j, DFGEdge e)
{
    const DFGUseKind use = DFGEdge_useKind(e);
    if (DFG_mayHaveTypeCheck(use) && !SELF(needsTypeCheck)(j, e, DFG_typeFilterFor(use)))
        return;
    switch (use) {
    case UntypedUse: case DoubleRepUse: case Int52RepUse:
        return;
    case KnownInt32Use: case KnownBooleanUse: case KnownCellUse: case KnownStorageUse: case KnownStringUse: case KnownPrimitiveUse: case KnownOtherUse:
        DFG_ASSERT(!SELF(needsTypeCheck)(j, e, DFG_typeFilterFor(use)));
        return;
    case Int32Use: { DFG_OPERAND(o, SpeculateInt32, e); (void)DFG_reg(o); return; }
    case BooleanUse: { DFG_OPERAND(o, SpeculateBoolean, e); (void)DFG_reg(o); return; }
    case CellUse: { DFG_OPERAND(o, SpeculateCell, e); (void)DFG_reg(o); return; }
    case NumberUse: { DFG_OPERAND_MANUAL(o, JSValue, e); const Reg r = DFG_reg(o); SELF(typeCheck)(j, r, e, SpecBytecodeNumber, branchIfNotNumber(j->masm, r)); return; }
    case OtherUse: { DFG_OPERAND_MANUAL(o, JSValue, e); DFG_GPR_TEMPORARY(t); const Reg r = DFG_reg(o); SELF(typeCheck)(j, r, e, SpecOther, branchIfNotOther(j->masm, r, DFG_reg(t))); return; }
    case MiscUse: { DFG_OPERAND_MANUAL(o, JSValue, e); const Reg r = DFG_reg(o); SELF(typeCheck)(j, r, e, SpecMisc, branch64_cri(j->masm, Above, r, T(ValueUndefined | BoolTag | 1))); return; }
    case NotCellUse: case NotCellNorBigIntUse: { DFG_OPERAND_MANUAL(o, JSValue, e); const Reg r = DFG_reg(o); SELF(typeCheck)(j, r, e, ~SpecCellCheck, branchIfCell(j->masm, r)); return; }
    case RealNumberUse: {
        DFG_OPERAND_MANUAL(o, JSValue, e);
        DFG_FPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(temp);
        const Reg r = DFG_reg(o);
        unboxDouble(j->masm, r, DFG_reg(temp), DFG_reg(result));
        const Jump done = branchIfNotNaN(j->masm, DFG_reg(result));
        SELF(typeCheck)(j, r, e, SpecBytecodeRealNumber, branchIfNotInt32(j->masm, r));
        Jump_link(j->masm, done);
        return;
    }
    case DoubleRepRealUse: { DFG_OPERAND(o, SpeculateDouble, e); const Reg f = DFG_reg(o); SELF(typeCheck)(j, InvalidReg, e, SpecDoubleReal, branchIfNaN(j->masm, f)); return; }
    case CellOrOtherUse: speculateOrOther(j, e, SpecCellCheck); return;
    case ObjectOrOtherUse: speculateOrOther(j, e, SpecObject); return;
    case StringOrOtherUse: speculateOrOther(j, e, SpecString); return;
    case NotDoubleUse: case NeitherDoubleNorHeapBigIntUse: case NeitherDoubleNorHeapBigIntNorStringUse: speculateNeither(j, e, use); return;
    case NotSymbolUse: {
        DFG_OPERAND_MANUAL(o, JSValue, e);
        const Reg r = DFG_reg(o);
        const bool mayBeNoCell = SELF(needsTypeCheck)(j, e, SpecCell);
        const Jump notCell = mayBeNoCell ? branchIfNotCell(j->masm, r) : (Jump){ 0 };
        SELF(speculationCheckJump)(j, ExitKind_BadType, r, DFGEdge_node(e), branchIfType(j->masm, r, SymbolType, SymbolType));
        if (mayBeNoCell)
            Jump_link(j->masm, notCell);
        SELF(filter)(j, e, ~SpecSymbol);
        return;
    }
    case ObjectUse: case ArrayUse: case FunctionUse: case FinalObjectUse: case PromiseObjectUse: case RegExpObjectUse: case ProxyObjectUse: case DerivedArrayUse: case StringUse: case SymbolUse: case HeapBigIntUse:
    case DateObjectUse: case MapObjectUse: case SetObjectUse: case MapIteratorObjectUse: case SetIteratorObjectUse: case WeakMapObjectUse: case WeakSetObjectUse: case DataViewObjectUse: case StringObjectUse:
    case StringIdentUse: case StringOrStringObjectUse: {
        DFG_OPERAND(o, SpeculateCell, e);
        const Reg r = DFG_reg(o);
        SELF(speculateCellKind)(j, e, r, use);
        return;
    }
    case AnyIntUse: { DFG_GPR_TEMPORARY(t); SELF(convertAnyInt)(j, e, DFG_reg(t), false); return; }
    case DoubleRepAnyIntUse: {
        DFG_OPERAND(o, SpeculateDouble, e);
        DFG_GPR_TEMPORARY(result);
        DFG_GPR_TEMPORARY(scratch1);
        DFG_FPR_TEMPORARY(scratch2);
        JumpList failures = { 0 };
        branchConvertDoubleToInt52(j->masm, DFG_reg(o), DFG_reg(result), &failures, DFG_reg(scratch1), DFG_reg(scratch2), false);
        SELF(filter)(j, e, SpecAnyIntAsDouble);
        SELF(speculationCheck)(j, ExitKind_BadType, InvalidReg, DFGEdge_node(e), &failures, NULL);
        return;
    }
    case NotStringVarUse: {
        DFG_OPERAND_MANUAL(o, JSValue, e);
        DFG_GPR_TEMPORARY(temp);
        const Reg r = DFG_reg(o);
        const Jump notCell = branchIfNotCell(j->masm, r), notString = branchIfNotString(j->masm, r);
        SELF(speculateStringIdentAndLoadStorage)(j, e, r, DFG_reg(temp));
        Jump_link(j->masm, notString);
        Jump_link(j->masm, notCell);
        return;
    }
    case DFG_USE_KIND_COUNT:
        break;
    }
    DFG_CRASH(DFG_useKindNames[use]);
}
void SELF(emitStructureCheck)(J *j, DFGNode *node, GPRReg cell, GPRReg temp)
{
    const StructureSet *set = DFGNode_structureSet(node);
    const Address id = { cell, offsetof(JSCell, structureID) };
    DFG_ASSERT(set->size);
    if (set->size == 1) {
        SELF(speculationCheckJump)(j, ExitKind_BadCache, cell, NULL, branchStructure(j->masm, NotEqual, id, set->list[0]));
        return;
    }
    const Reg structure = temp == InvalidReg ? SELF(allocate)(j) : temp;
    load32_mr(j->masm, id, structure);
    JumpList done = { 0 };
    for (uint32_t i = set->size; --i;)
        JumpList_append(j->masm, &done, branch32_cri(j->masm, Equal, structure, T((int32_t)StructureID_encode(set->list[i]))));
    SELF(speculationCheckJump)(j, ExitKind_BadCache, cell, NULL, branch32_cri(j->masm, NotEqual, structure, T((int32_t)StructureID_encode(set->list[0]))));
    JumpList_link(j->masm, &done);
    if (temp == InvalidReg)
        SELF(unlock)(j, structure);
}

static DFGSilentRegisterSavePlan savePlan(J *j, VirtualRegister name, Reg reg)
{
    DFGGenerationInfo *info = SELF(infoFor)(j, name);
    DFGNode *node = info->node;
    const DataFormat format = info->registerFormat, spilled = info->spillFormat;
    DFG_ASSERT(info->reg == reg && format != DataFormatNone);
    const bool isConstant = DFGNode_hasConstant(node);
    DFGSilentRegisterSavePlan plan = { .node = node, .reg = reg };
    if (format == DataFormatInt32) {
        plan.spillAction = Store32Payload;
        plan.fillAction = isConstant ? SetInt32Constant : Load32Payload;
    } else if (format == DataFormatCell || format == DataFormatStorage) {
        plan.spillAction = StorePtr;
        plan.fillAction = isConstant && format == DataFormatCell ? SetCellConstant : LoadPtr;
    } else if (format == DataFormatDouble) {
        plan.spillAction = StoreDouble;
        plan.fillAction = isConstant ? SetDoubleConstant : LoadDouble;
    } else if (format == DataFormatInt52 || format == DataFormatStrictInt52) {
        plan.spillAction = Store64;
        if (isConstant)
            plan.fillAction = format == DataFormatInt52 ? SetInt52Constant : SetStrictInt52Constant;
        else
            plan.fillAction = spilled == DataFormatNone || spilled == format ? Load64 : format == DataFormatInt52 ? Load64ShiftInt52Left : Load64ShiftInt52Right;
    } else {
        DFG_ASSERT(format & DataFormatJS);
        plan.spillAction = Store64;
        plan.fillAction = isConstant ? SetJSConstant : spilled == DataFormatInt32 ? Load32PayloadBoxInt : Load64;
    }
    if (info->canFill)
        plan.spillAction = DoNothingForSpill;
    return plan;
}
void SELF(silentSavePlans)(J *j, DFGSilentRegisterSavePlans *plans, Reg except)
{
    DFG_ASSERT(!plans->size);
    DFGRegisterBank *banks[] = { &j->gprs, &j->fprs };
    for (uint32_t b = 0; b < 2; b++) {
        for (uint32_t i = 0; i < banks[b]->count; i++) {
            if (banks[b]->data[i].name != InvalidVirtualRegister && banks[b]->registers[i] != except)
                Vector_append(ARENA, plans, savePlan(j, banks[b]->data[i].name, banks[b]->registers[i]));
        }
    }
}
void SELF(silentSpill)(J *j, const DFGSilentRegisterSavePlans *plans)
{
    DFG_ASSERT(!j->isUnderSilentSpill);
    j->isUnderSilentSpill = true;
    Vector_for(plans, i) {
        const DFGSilentRegisterSavePlan *p = &plans->data[i];
        const Address at = addressFor(p->node->virtualRegister);
        switch ((DFGSilentSpillAction)p->spillAction) {
        case DoNothingForSpill: break;
        case Store32Payload: store32_rm(j->masm, p->reg, at); break;
        case StorePtr: case Store64: store64_rm(j->masm, p->reg, at); break;
        case StoreDouble: storeDouble_fm(j->masm, p->reg, at); break;
        }
    }
}
void SELF(silentFill)(J *j, const DFGSilentRegisterSavePlans *plans)
{
    DFG_ASSERT(j->isUnderSilentSpill);
    MacroAssembler *m = j->masm;
    for (uint32_t i = plans->size; i--;) {
        const DFGSilentRegisterSavePlan *p = &plans->data[i];
        const Address at = addressFor(p->node->virtualRegister);
        switch ((DFGSilentFillAction)p->fillAction) {
        case DoNothingForFill: break;
        case SetInt32Constant: move32_ir(m, ScriptImm(JSValue_asInt32(constantOf(p->node))), p->reg); break;
        case SetInt52Constant: move_ir(m, ScriptImm((int64_t)((uint64_t)anyInt(j, constantOf(p->node)) << int52ShiftAmount)), p->reg); break;
        case SetStrictInt52Constant: move_ir(m, ScriptImm(anyInt(j, constantOf(p->node))), p->reg); break;
        case SetCellConstant: case SetJSConstant: moveValue(m, constantOf(p->node), p->reg, HaveTagRegisters); break;
        case SetDoubleConstant:
            move_ir(m, ScriptImm((int64_t)doubleBits(numberOf(j, constantOf(p->node)))), scratchRegister);
            move64ToDouble_rf(m, scratchRegister, p->reg);
            break;
        case Load32Payload: load32_mr(m, at, p->reg); break;
        case Load32PayloadBoxInt: load32_mr(m, at, p->reg); boxInt32(m, p->reg, p->reg); break;
        case LoadPtr: case Load64: load64_mr(m, at, p->reg); break;
        case Load64ShiftInt52Right: load64_mr(m, at, p->reg); rshift64_ir(m, T(int52ShiftAmount), p->reg); break;
        case Load64ShiftInt52Left: load64_mr(m, at, p->reg); lshift64_ir(m, T(int52ShiftAmount), p->reg); break;
        case LoadDouble: loadDouble_mf(m, at, p->reg); break;
        }
    }
    j->isUnderSilentSpill = false;
}
void SELF(silentSpillAllRegisters)(J *j, Reg except)
{
    SELF(silentSavePlans)(j, &j->plans, except);
    SELF(silentSpill)(j, &j->plans);
}
void SELF(silentFillAllRegisters)(J *j)
{
    SELF(silentFill)(j, &j->plans);
    Vector_shrink(&j->plans, 0);
}

uint32_t SELF(addCallSite)(J *j, CodeOrigin origin)
{
    Vector_append(ARENA, &j->codeOrigins, origin);
    return j->codeOrigins.size - 1;
}
static void appendExceptionHandlingOSRExit(J *j, ExitKind kind, uint32_t streamIndex, CodeOrigin catchOrigin, const UnlinkedHandlerInfo *handler, uint32_t callSite, const JumpList *jumps)
{
    const uint32_t exit = appendExit(j, kind, InvalidReg, (MethodOfGettingAValueProfile){ 0 }, jumps, streamIndex);
    j->exits.data[exit].base.codeOrigin = catchOrigin;
    j->exits.data[exit].base.exceptionHandlerCallSiteIndex = callSite;
    __typeof__(*j->exceptionHandlerExits.data) row = { callSite, exit };
    Vector_append(ARENA, &j->exceptionHandlerExits, row);
    Vector_append(ARENA, &j->baselineExceptionHandlers, *handler);
}
void SELF(exceptionCheck)(J *j, GPRReg exceptionReg)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    const Jump hadException = emitExceptionCheck(j->masm, j->vm, exceptionReg);
    if (DFGGraph_willCatchExceptionInMachineFrame(j->graph, j->currentNode->origin.forExit, &catchOrigin, &handler)) {
        DFG_ASSERT(!j->isUnderSilentSpill);
        JumpList jumps = { 0 };
        JumpList_append(j->masm, &jumps, hadException);
        appendExceptionHandlingOSRExit(j, ExitKind_ExceptionCheck, SELF(streamIndex)(j), catchOrigin, handler, j->codeOrigins.size - 1, &jumps);
    } else {
        __typeof__(*j->thunkJumps.data) row = { hadException, j->thunk(j, DFGThunk_HandleException) };
        Vector_append(ARENA, &j->thunkJumps, row);
    }
}
uint32_t SELF(recordCallSite)(J *j, CodeOrigin origin, uint32_t streamIndex)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    const bool willCatch = DFGGraph_willCatchExceptionInMachineFrame(j->graph, origin, &catchOrigin, &handler);
    const uint32_t callSite = SELF(addCallSite)(j, origin);
    if (willCatch)
        appendExceptionHandlingOSRExit(j, ExitKind_GenericUnwind, streamIndex, catchOrigin, handler, callSite, NULL);
    return callSite;
}
static bool canThrow(const void *operation, GPRReg *exception)
{
    const JITOperationInfo *info = JITOperation_find(operation);
    *exception = info ? operationExceptionRegister(info->declaredThrowing, (JITOperationResultKind)info->resultKind) : InvalidReg;
    return !info || info->declaredThrowing;
}
static void appendCall(J *j, const void *operation, uint32_t count, const EmitArg *args)
{
    const uint32_t callSite = SELF(addCallSite)(j, j->origin.semantic);
    store32_im(j->masm, T((int32_t)callSite), (Address){ callFrameRegister, offsetof(CallFrame, callSiteIndex) });
    setupArguments(j->masm, count, args);
    prepareCallOperation(j->masm, j->vm);
    MacroAssembler_callOperation(j->masm, operation);
}
static void setupResult(J *j, Reg result)
{
    if (result != InvalidReg && result < firstFPRIndex && result != returnValueGPR)
        move_rr(j->masm, returnValueGPR, result);
    else if (result != InvalidReg && result >= firstFPRIndex && result != returnValueFPR)
        moveDouble_ff(j->masm, returnValueFPR, result);
}
void SELF(callOperation)(J *j, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    GPRReg exception;
    DFG_ASSERT(SELF(isFlushed)(j));
    appendCall(j, operation, count, args);
    if (canThrow(operation, &exception))
        SELF(exceptionCheck)(j, exception);
    setupResult(j, result);
}
void SELF(callOperationWithoutExceptionCheck)(J *j, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    appendCall(j, operation, count, args);
    setupResult(j, result);
}
bool SELF(tryHandleOrGetExceptionUnderSilentSpill)(J *j, const DFGSilentRegisterSavePlans *plans, const void *operation, Reg result, GPRReg *exception)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    DFG_ASSERT(j->isUnderSilentSpill);
    if (!canThrow(operation, exception))
        return false;
    if (!DFGGraph_willCatchExceptionInMachineFrame(j->graph, j->currentNode->origin.forExit, &catchOrigin, &handler)) {
        SELF(exceptionCheck)(j, *exception);
        return false;
    }
    if (*exception == InvalidReg)
        return true;
    RegisterSet spilled = { RegisterSet_bit(returnValueGPR), 0 };
    if (result != InvalidReg)
        spilled.bits |= RegisterSet_bit(result);
    Vector_for(plans, i)
        spilled.bits |= RegisterSet_bit(plans->data[i].reg);
    if (!(spilled.bits & RegisterSet_bit(*exception)))
        return true;
    const GPRReg from = *exception;
    *exception = InvalidReg;
    for (uint32_t i = 0; i < j->gprs.count; i++) {
        const Reg r = j->gprs.registers[i];
        if (spilled.bits & RegisterSet_bit(r))
            continue;
        move_rr(j->masm, from, r);
        *exception = r;
        break;
    }
    return true;
}
static void callUnderSilentSpill(J *j, const DFGSilentRegisterSavePlans *plans, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    GPRReg exception;
    appendCall(j, operation, count, args);
    const bool isOpen = SELF(tryHandleOrGetExceptionUnderSilentSpill)(j, plans, operation, result, &exception);
    setupResult(j, result);
    SELF(silentFill)(j, plans);
    if (isOpen)
        SELF(exceptionCheck)(j, exception);
}
void SELF(callOperationWithSilentSpill)(J *j, const DFGSilentRegisterSavePlans *plans, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    const bool isAll = !plans;
    if (isAll) {
        SELF(silentSpillAllRegisters)(j, result);
        plans = &j->plans;
    } else
        SELF(silentSpill)(j, plans);
    callUnderSilentSpill(j, plans, operation, result, count, args);
    if (isAll)
        Vector_shrink(&j->plans, 0);
}

static void appendSlowPath(J *j, DFGSlowPathGenerator *g)
{
    g->currentNode = j->currentNode;
    g->origin = j->origin;
    g->streamIndex = j->stream.bytes.size;
    g->next = NULL;
    *j->lastSlowPath = g;
    j->lastSlowPath = &g->next;
}
void SELF(addSlowPathGenerator)(J *j, void (*generate)(J *j, DFGSlowPathGenerator *self), void *data)
{
    DFGSlowPathGenerator *g = Arena_allocate(ARENA, sizeof *g);
    *g = (DFGSlowPathGenerator){ .generate = generate, .data = data };
    appendSlowPath(j, g);
}
typedef struct SlowCall { DFGSlowPathGenerator base; const void *operation; Reg result; uint32_t count; EmitArg args[8]; DFGSilentRegisterSavePlans plans; } SlowCall;
static void generateSlowCall(J *j, DFGSlowPathGenerator *self)
{
    SlowCall *c = (SlowCall *)self;
    JumpList_link(j->masm, &c->base.from);
    SELF(silentSpill)(j, &c->plans);
    callUnderSilentSpill(j, &c->plans, c->operation, c->result, c->count, c->args);
    Jump_linkTo(j->masm, MacroAssembler_jump(j->masm), c->base.to);
}
void SELF(addSlowPathGeneratorForCall)(J *j, const JumpList *from, const void *operation, Reg result, uint32_t count, const EmitArg *args)
{
    SlowCall *c = Arena_allocate(ARENA, sizeof *c);
    *c = (SlowCall){ .base = { .generate = generateSlowCall, .to = MacroAssembler_label(j->masm) }, .operation = operation, .result = result, .count = count };
    DFG_ASSERT(count <= sizeof c->args / sizeof *args);
    memcpy(c->args, args, count * sizeof *args);
    Vector_for(from, i)
        JumpList_append(j->masm, &c->base.from, from->data[i]);
    SELF(silentSavePlans)(j, &c->plans, result);
    appendSlowPath(j, &c->base);
}
typedef struct OutOfMemory { DFGSlowPathGenerator base; uint32_t callSite; } OutOfMemory;
static void generateOutOfMemory(J *j, DFGSlowPathGenerator *self)
{
    JumpList_link(j->masm, &self->from);
    store32_im(j->masm, T((int32_t)((OutOfMemory *)self)->callSite), (Address){ callFrameRegister, offsetof(CallFrame, callSiteIndex) });
    __typeof__(*j->thunkJumps.data) row = { MacroAssembler_jump(j->masm), j->thunk(j, DFGThunk_ThrowOutOfMemoryError) };
    Vector_append(ARENA, &j->thunkJumps, row);
}
void SELF(speculationCheckOutOfMemory)(J *j, const JumpList *jumps)
{
    CodeOrigin catchOrigin;
    const UnlinkedHandlerInfo *handler;
    if (!j->compileOkay)
        return;
    const uint32_t callSite = SELF(addCallSite)(j, j->currentNode->origin.semantic);
    if (DFGGraph_willCatchExceptionInMachineFrame(j->graph, j->currentNode->origin.forExit, &catchOrigin, &handler)) {
        appendExceptionHandlingOSRExit(j, ExitKind_WillThrowOutOfMemoryError, j->stream.bytes.size, catchOrigin, handler, callSite, jumps);
        return;
    }
    OutOfMemory *o = Arena_allocate(ARENA, sizeof *o);
    *o = (OutOfMemory){ .base = { .generate = generateOutOfMemory }, .callSite = callSite };
    Vector_for(jumps, i)
        JumpList_append(j->masm, &o->base.from, jumps->data[i]);
    appendSlowPath(j, &o->base);
}

DFGBasicBlock *SELF(nextBlock)(J *j)
{
    for (uint32_t i = j->block->index + 1; i < j->graph->blocks.size; i++) {
        if (j->graph->blocks.data[i])
            return j->graph->blocks.data[i];
    }
    return NULL;
}
void SELF(addBranch)(J *j, Jump jump, DFGBasicBlock *destination)
{
    __typeof__(*j->branches.data) row = { jump, destination };
    Vector_append(ARENA, &j->branches, row);
}
void SELF(jumpTo)(J *j, DFGBasicBlock *destination)
{
    if (destination != SELF(nextBlock)(j))
        SELF(addBranch)(j, MacroAssembler_jump(j->masm), destination);
}
uint32_t SELF(detectPeepHoleBranch)(J *j)
{
    for (uint32_t i = j->indexInBlock + 1; i < j->block->nodes.size - 1; i++) {
        DFGNode *node = j->block->nodes.data[i];
        if (!node->refCount || (node->op == DFG_Phantom && !node->children.child[0].word))
            continue;
        return UINT32_MAX;
    }
    DFGNode *last = Vector_last(&j->block->nodes);
    return last->op == DFG_Branch && DFGEdge_node(last->children.child[0]) == j->currentNode ? j->block->nodes.size - 1 : UINT32_MAX;
}

void SELF(compileNode)(J *j, DFGNode *node)
{
    switch ((DFGNodeType)node->op) {
#define DFG_NODE(name, flags) case DFG_##name: DFGSpeculativeJIT_compile##name(j, node); break;
#include "dfg_nodes.def"
#undef DFG_NODE
    case DFG_NODE_TYPE_COUNT:
        DFG_CRASH("no kind of node");
    }
    if (j->compileOkay && j->currentNode == node && node->flags & NodeResultMask && node->flags & NodeMustGenerate)
        SELF(use)(j, DFGEdge_make(node, UntypedUse));
}

static DataFormat dataFormatFor(J *j, DFGFlushFormat format)
{
    switch (format) {
    case DeadFlush: case ConflictingFlush: return DataFormatDead;
    case FlushedJSValue: return DataFormatJS;
    case FlushedDouble: return DataFormatDouble;
    case FlushedInt32: return DataFormatInt32;
    case FlushedInt52: return DataFormatInt52;
    case FlushedCell: return DataFormatCell;
    case FlushedBoolean: return DataFormatBoolean;
    }
    DFG_CRASH("Bad flush format");
}
static void setMinified(J *j, DFGNode *node)
{
    DFGMinifiedNode m = { .id = node->index };
    if (node->op == DFG_JSConstant || node->op == DFG_Int52Constant || node->op == DFG_DoubleConstant) {
        m.kind = MinifiedNode_Constant;
        m.constant = constantOf(node);
    } else if (node->op == DFG_PhantomDirectArguments || node->op == DFG_PhantomClonedArguments) {
        m.kind = node->op == DFG_PhantomDirectArguments ? MinifiedNode_PhantomDirectArguments : MinifiedNode_PhantomClonedArguments;
        m.frame = node->origin.semantic.inlineCallFrame;
    } else
        return;
    Vector_append(ARENA, &j->minifiedGraph, m);
}
static void clearGenerationInfo(J *j)
{
    memset(j->generationInfo, 0, j->generationInfoCount * sizeof *j->generationInfo);
    DFGRegisterBank_init(&j->gprs, (Reg[32]){ 0 }, 0);
    Reg registers[32];
    const uint32_t gprs = j->gprLimit ? j->gprLimit : GPRInfo_numberOfRegisters, fprs = j->fprLimit ? j->fprLimit : FPRInfo_numberOfRegisters;
    for (uint32_t i = 0; i < gprs; i++)
        registers[i] = GPRInfo_toRegister(i);
    DFGRegisterBank_init(&j->gprs, registers, gprs);
    for (uint32_t i = 0; i < fprs; i++)
        registers[i] = FPRInfo_toRegister(i);
    DFGRegisterBank_init(&j->fprs, registers, fprs);
}
static void bail(J *j)
{
    j->compileOkay = true;
    breakpoint(j->masm);
    clearGenerationInfo(j);
}
void DFGSpeculativeJIT_setupRegistersForEntry(J *j);
static void compileCurrentBlock(J *j)
{
    DFG_ASSERT(j->compileOkay);
    j->blockHeads[j->block->index] = MacroAssembler_label(j->masm);
    if (!j->block->intersectionOfCFAHasVisited) {
        breakpoint(j->masm);
        return;
    }
    if (j->block->isCatchEntrypoint)
        DFGSpeculativeJIT_setupRegistersForEntry(j);
    DFGVariableEventStreamBuilder_append(ARENA, &j->stream, (DFGVariableEvent){ .kind = VariableEvent_Reset });
    DFGInPlaceAbstractState_reset(j->state);
    DFGInPlaceAbstractState_beginBasicBlock(j->state, j->block);
    const DFGOperandCounts counts = j->graph->operands;
    for (uint32_t i = DFGOperandCounts_numberOfOperands(counts); i--;) {
        DFGNode *node = j->block->variablesAtHead[i];
        if (!node || !node->refCount)
            continue;
        DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
        SELF(recordSetLocal)(j, variable->operand, variable->machineLocal, dataFormatFor(j, DFGVariableAccessData_flushFormat(variable)));
    }
    j->origin = noOrigin;
    for (j->indexInBlock = 0; j->indexInBlock < j->block->nodes.size; j->indexInBlock++) {
        j->currentNode = j->block->nodes.data[j->indexInBlock];
        if (!j->state->isValid) {
            bail(j);
            return;
        }
        DFGAbstractInterpreter_startExecuting(j->state);
        DFGAbstractInterpreter_executeKnownEdgeTypes(j->state, j->currentNode);
        j->origin = j->currentNode->origin;
        j->lastGeneratedNode = j->currentNode->op;
        DFG_ASSERT(j->currentNode->refCount);
        DFGNode *node = j->currentNode;
        SELF(compileNode)(j, node);
        setMinified(j, node);
        if (!j->compileOkay) {
            bail(j);
            return;
        }
        DFG_ASSERT(!DFGRegisterBank_lockedCount(&j->gprs) && !DFGRegisterBank_lockedCount(&j->fprs));
        DFGAbstractInterpreter_executeEffects(j->state, j->indexInBlock, j->currentNode);
    }
    for (uint32_t i = 0; i < j->generationInfoCount; i++)
        DFG_ASSERT(!j->generationInfo[i].useCount);
}
static void checkArgumentTypes(J *j)
{
    if (!j->graph->rootToArguments.size)
        return;
    const CodeOrigin zero = { .bytecodeIndex = BytecodeIndex_make(0, 0) };
    j->origin = (DFGNodeOrigin){ zero, zero, true, false };
    DFGNode **arguments = j->graph->rootToArguments.data[0].arguments;
    for (uint32_t i = 0; i < j->graph->operands.arguments; i++) {
        if (!arguments[i])
            continue;
        const DFGFlushFormat format = DFGVariableAccessData_flushFormat(DFGNode_variableAccessData(arguments[i]));
        if (format == FlushedJSValue)
            continue;
        const Address at = addressFor(CallFrame_thisArgumentOffset + (int32_t)i);
        Reg r = SELF(allocate)(j);
        load64_mr(j->masm, at, r);
        Jump jump;
        if (format == FlushedInt32)
            jump = branchIfNotInt32(j->masm, r);
        else if (format == FlushedCell)
            jump = branchIfNotCell(j->masm, r);
        else {
            DFG_ASSERT(format == FlushedBoolean);
            xor64_ir(j->masm, T(ValueFalse), r);
            jump = branchTest64_cri(j->masm, NonZero, r, T(~1));
        }
        SELF(unlock)(j, r);
        SELF(speculationCheckJump)(j, ExitKind_BadType, InvalidReg, arguments[i], jump);
        DFGOSRExit *exit = &Vector_last(&j->exits);
        exit->valueIsAddress = true;
        exit->valueRegister = callFrameRegister;
        exit->valueOffset = at.offset;
    }
    j->origin = noOrigin;
}
void DFGSpeculativeJIT_compileBody(J *j)
{
    checkArgumentTypes(j);
    Vector_for(&j->graph->blocks, i) {
        if ((j->block = j->graph->blocks.data[i]))
            compileCurrentBlock(j);
    }
    Vector_for(&j->branches, i)
        Jump_linkTo(j->masm, j->branches.data[i].jump, j->blockHeads[j->branches.data[i].destination->index]);
}
void DFGSpeculativeJIT_runSlowPathGenerators(J *j)
{
    for (DFGSlowPathGenerator *g = j->slowPaths; g; g = g->next) {
        j->currentNode = g->currentNode;
        j->origin = g->origin;
        j->outOfLineStreamIndex = g->streamIndex;
        g->generate(j, g);
        DFG_ASSERT(!j->isUnderSilentSpill);
        j->outOfLineStreamIndex = UINT32_MAX;
    }
}
void SELF(init)(J *j, DFGGraph *g, DFGInPlaceAbstractState *state)
{
    uint32_t slots = 0;
    Vector_for(&g->blocks, b) {
        if (!g->blocks.data[b])
            continue;
        Vector_for(&g->blocks.data[b]->nodes, i) {
            const DFGNode *node = g->blocks.data[b]->nodes.data[i];
            if (DFGNode_hasVirtualRegister(node) && VirtualRegister_toLocal(node->virtualRegister) >= slots)
                slots = VirtualRegister_toLocal(node->virtualRegister) + 1;
        }
    }
    *j = (J){ .masm = MacroAssembler_new(g->arena), .graph = g, .vm = g->vm, .codeBlock = g->codeBlock, .state = state, .generationInfoCount = slots, .compileOkay = true, .outOfLineStreamIndex = UINT32_MAX, .thunk = j->thunk, .isUnlinked = g->plan && g->plan->mode == JITCompilationMode_UnlinkedDFG, .gprLimit = j->gprLimit, .fprLimit = j->fprLimit };
    j->generationInfo = Arena_allocate(g->arena, (slots + 1) * sizeof *j->generationInfo);
    j->blockHeads = Arena_allocate(g->arena, (g->blocks.size + 1) * sizeof *j->blockHeads);
    memset(j->blockHeads, 0, (g->blocks.size + 1) * sizeof *j->blockHeads);
    j->lastSlowPath = &j->slowPaths;
    j->origin = noOrigin;
    clearGenerationInfo(j);
}

#define NODE(name) void DFGSpeculativeJIT_compile##name(J *j, DFGNode *node)
static void constant(J *j, DFGNode *node)
{
    *SELF(generationInfo)(j, node) = (DFGGenerationInfo){ .node = node, .useCount = node->refCount, .reg = InvalidReg, .canFill = true, .isConstant = true };
}
NODE(JSConstant) { constant(j, node); }
NODE(DoubleConstant) { constant(j, node); }
NODE(Int52Constant) { constant(j, node); }
NODE(PhantomDirectArguments) { constant(j, node); }
NODE(PhantomClonedArguments) { constant(j, node); }
NODE(MovHint) { SELF(compileMovHintOf)(j, node); SELF(noResult)(j, node); }
NODE(ZombieHint) { DFGSpeculativeJIT_compileMovHint(j, node); }
NODE(ExitOK) { SELF(noResult)(j, node); }
NODE(PhantomLocal) { SELF(noResult)(j, node); }
NODE(LoopHint) { SELF(noResult)(j, node); }
NODE(Flush) { (void)j; (void)node; }
NODE(Phantom)
{
    DFG_DO_TO_CHILDREN(j->graph, node, edge)
        SELF(speculate)(j, *edge);
    SELF(noResult)(j, node);
}
NODE(Check) { DFGSpeculativeJIT_compilePhantom(j, node); }
NODE(CheckVarargs) { DFGSpeculativeJIT_compilePhantom(j, node); }
NODE(SetArgumentDefinitely)
{
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    SELF(recordSetLocal)(j, variable->operand, variable->machineLocal, dataFormatFor(j, DFGVariableAccessData_flushFormat(variable)));
}
NODE(SetArgumentMaybe) { DFGSpeculativeJIT_compileSetArgumentDefinitely(j, node); }
NODE(GetLocal)
{
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    const DFGAbstractValue *value = DFGInPlaceAbstractState_operand(j->state, variable->operand);
    if (DFGAbstractValue_isClear(value)) {
        j->compileOkay = false;
        return;
    }
    const Address at = addressFor(variable->machineLocal);
    const DFGFlushFormat format = DFGVariableAccessData_flushFormat(variable);
    if (format == FlushedDouble) {
        DFG_FPR_TEMPORARY(result);
        loadDouble_mf(j->masm, at, DFG_reg(result));
        SELF(initResult)(j, DFG_reg(result), node, DataFormatDouble, SpillOrderDouble);
        return;
    }
    DFG_GPR_TEMPORARY(result);
    if (format == FlushedInt32) {
        load32_mr(j->masm, at, DFG_reg(result));
        SELF(initResult)(j, DFG_reg(result), node, DataFormatInt32, SpillOrderInteger);
        return;
    }
    load64_mr(j->masm, at, DFG_reg(result));
    SELF(initResult)(j, DFG_reg(result), node, format == FlushedInt52 ? DataFormatInt52 : value->type && !(value->type & ~SpecCell) ? DataFormatJSCell : value->type && !(value->type & ~SpecBoolean) ? DataFormatJSBoolean : DataFormatJS, SpillOrderJS);
}
NODE(SetLocal)
{
    DFGVariableAccessData *variable = DFGNode_variableAccessData(node);
    const DFGFlushFormat format = DFGVariableAccessData_flushFormat(variable);
    const DFGRegisterOperandKind kinds[] = { [FlushedInt32] = DFG_SpeculateInt32, [FlushedInt52] = DFG_SpeculateInt52, [FlushedDouble] = DFG_SpeculateDouble, [FlushedCell] = DFG_SpeculateCell, [FlushedBoolean] = DFG_SpeculateBoolean, [FlushedJSValue] = DFG_JSValue };
    DFG_ASSERT(format != DeadFlush && format != ConflictingFlush);
    const Address at = addressFor(variable->machineLocal);
    DFG_SCOPED value = DFGRegisterOperand_begin(j, kinds[format], node->children.child[0], false);
    const Reg r = DFG_reg(value);
    if (format == FlushedDouble)
        storeDouble_fm(j->masm, r, at);
    else if (format == FlushedInt32)
        store32_rm(j->masm, r, at);
    else
        store64_rm(j->masm, r, at);
    SELF(noResult)(j, node);
    SELF(recordSetLocal)(j, variable->operand, variable->machineLocal, dataFormatFor(j, format));
}
NODE(InvalidationPoint)
{
    if (!j->compileOkay)
        return;
    if (j->isUnlinked) {
        SELF(speculationCheckJump)(j, ExitKind_UncountableInvalidation, InvalidReg, NULL, branchTest8_cmi(j->masm, NonZero, (Address){ jitDataRegister, offsetof(DFGJITData, isInvalidated) }, T(-1)));
        SELF(noResult)(j, node);
        return;
    }
    appendExit(j, ExitKind_UncountableInvalidation, InvalidReg, (MethodOfGettingAValueProfile){ 0 }, NULL, j->stream.bytes.size);
    Vector_last(&j->exitInfo).replacementSource = MacroAssembler_watchpointLabel(j->masm);
    Vector_last(&j->exitInfo).hasReplacement = true;
    SELF(noResult)(j, node);
}
#define REG(r) ((EmitArg){ .kind = Arg_Reg, .reg = (r) })
#define POINTER(p) ((EmitArg){ .kind = Arg_BigImm, .value = (int64_t)(uintptr_t)(p) })
typedef struct BarrierSlowPath { DFGSilentRegisterSavePlans plans; Jump from; Label done; GPRReg cell; bool isFenced; } BarrierSlowPath;
static void generateBarrierSlowPath(J *j, DFGSlowPathGenerator *self)
{
    const BarrierSlowPath *b = self->data;
    MacroAssembler *m = j->masm;
    Jump_link(m, b->from);
    if (b->isFenced) {
        const Jump noFence = jumpIfMutatorFenceNotNeeded(m, j->vm);
        memoryFence(m);
        Jump_linkTo(m, barrierBranchWithoutFence(m, b->cell, false), b->done);
        Jump_link(m, noFence);
    }
    SELF(silentSpill)(j, &b->plans);
    SELF(callOperationWithoutExceptionCheck)(j, (const void *)operationWriteBarrierSlowPath, InvalidReg, 2, (EmitArg[]){ POINTER(j->vm), REG(b->cell) });
    SELF(silentFill)(j, &b->plans);
    Jump_linkTo(m, MacroAssembler_jump(m), b->done);
}
static void storeBarrier(J *j, DFGNode *node, bool isFenced)
{
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    const Reg cell = DFG_reg(base);
    BarrierSlowPath *b = Arena_allocate(ARENA, sizeof *b);
    *b = (BarrierSlowPath){ .cell = cell, .isFenced = isFenced };
    if (isFenced) {
        DFG_GPR_TEMPORARY(scratch);
        b->from = barrierBranch_reverse(j->masm, j->vm, cell, DFG_reg(scratch));
    } else
        b->from = barrierBranchWithoutFence(j->masm, cell, true);
    b->done = MacroAssembler_label(j->masm);
    SELF(silentSavePlans)(j, &b->plans, InvalidReg);
    SELF(addSlowPathGenerator)(j, generateBarrierSlowPath, b);
    SELF(noResult)(j, node);
}
NODE(StoreBarrier) { storeBarrier(j, node, false); }
NODE(FencedStoreBarrier) { storeBarrier(j, node, true); }
typedef struct TrapsSlowPath { DFGSilentRegisterSavePlans plans; Jump from; Label done; GPRReg unused; DFGLinkableConstant realm; } TrapsSlowPath;
static void generateTrapsSlowPath(J *j, DFGSlowPathGenerator *self)
{
    const TrapsSlowPath *t = self->data;
    Jump_link(j->masm, t->from);
    SELF(loadLinkableConstant)(j, t->realm, t->unused);
    SELF(silentSpill)(j, &t->plans);
    callUnderSilentSpill(j, &t->plans, (const void *)operationHandleTraps, t->unused, 1, (EmitArg[]){ REG(t->unused) });
    Jump_linkTo(j->masm, MacroAssembler_jump(j->masm), t->done);
}
NODE(CheckTraps)
{
    DFG_GPR_TEMPORARY(unused);
    TrapsSlowPath *t = Arena_allocate(ARENA, sizeof *t);
    *t = (TrapsSlowPath){ .unused = DFG_reg(unused), .realm = SELF(globalObjectConstant)(j, node->origin.semantic) };
    t->from = branchTest32_cai(j->masm, NonZero, (AbsoluteAddress){ (const void *)&VM_fields(j->vm)->trapBits }, T(VMTraps_AsyncEvents));
    t->done = MacroAssembler_label(j->masm);
    SELF(silentSavePlans)(j, &t->plans, t->unused);
    SELF(addSlowPathGenerator)(j, generateTrapsSlowPath, t);
    SELF(noResult)(j, node);
}
NODE(Unreachable) { (void)node; j->compileOkay = false; breakpoint(j->masm); }
NODE(Jump) { SELF(jumpTo)(j, DFGNode_targetBlock(node)); SELF(noResult)(j, node); }
NODE(Return)
{
    DFG_OPERAND(op1, JSValue, node->children.child[0]);
    move_rr(j->masm, DFG_reg(op1), returnValueGPR);
    emitRestoreCalleeSavesFor(j->masm, RegisterAtOffsetList_dfgCalleeSaveRegisters());
    emitFunctionEpilogue(j->masm);
    ret(j->masm);
    SELF(noResult)(j, node);
}
