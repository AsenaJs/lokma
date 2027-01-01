/// Baseline: jumps by the truth of a value, `switch`, and what `typeof x == "…"` asks. After jit/JITOpcodes.cpp and jit/AssemblyHelpers.cpp of JavaScriptCore (two-clause BSD).
#include "JITEmitters.h"
#include "BinarySwitch.h"
#include "JSString.h"
#include "LinkBuffer.h"

enum { fpRegT0 = firstFPRIndex, fpRegT1 };

/// The value comes in regT2, the answer goes out in regT0. Called from the middle of an instruction: it leaves nothing on the stack and calls nobody.
static ExecutableMemoryHandle *valueIs(VM *vm, bool isFalsey)
{
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *masm = MacroAssembler_new(&arena);
    move_ir(masm, imm(1), regT0);
    JumpList is = branchIfValue(masm, vm, regT2, regT1, regT3, fpRegT0, fpRegT1, true, NULL, InvalidReg, isFalsey);
    move_ir(masm, imm(0), regT0);
    JumpList_link(masm, &is);
    ret(masm);
    ExecutableMemoryHandle *code = LinkBuffer_finalizeCode(LinkBuffer_new(masm, vm, Profile_ExtraCTIThunk, JITCompilationMustSucceed), isFalsey ? "valueIsFalsey" : "valueIsTruthy");
    Arena_end(&arena);
    return code;
}
static ExecutableMemoryHandle *valueIsTruthyGenerator(VM *vm) { return valueIs(vm, false); }
static ExecutableMemoryHandle *valueIsFalseyGenerator(VM *vm) { return valueIs(vm, true); }

static void emitJumpIfValue(JIT *jit, const JSInstruction *i, bool jumpsIfTrue)
{
    MacroAssembler *masm = jit->masm;
    int32_t target = JIT_jumpTarget(jit, i);
    ResultCondition taken = jumpsIfTrue ? NonZero : Zero;
    JumpList fallThrough = { 0 };
    JIT_emitGetVirtualRegister(jit, OPERAND(0), regT2);
    Jump isNotBoolean = branchIfNotBoolean(masm, regT2, regT1);
    JIT_addJump(jit, branchTest64_cri(masm, taken, regT2, imm(1)), target);
    JumpList_append(masm, &fallThrough, MacroAssembler_jump(masm));

    JIT_link(jit, isNotBoolean);
    Jump isNotInt32 = branchIfNotInt32(masm, regT2);
    JIT_addJump(jit, branchTest32_crr(masm, taken, regT2, regT2), target);
    JumpList_append(masm, &fallThrough, MacroAssembler_jump(masm));

    JIT_link(jit, isNotInt32);
    Jump isOther = branchIfOther(masm, regT2, regT1);
    if (jumpsIfTrue)
        JumpList_append(masm, &fallThrough, isOther);
    else
        JIT_addJump(jit, isOther, target);
    JIT_nearCallThunk(jit, JITThunks_getByGenerator(jit->vm, jumpsIfTrue ? valueIsTruthyGenerator : valueIsFalseyGenerator));
    JIT_addJump(jit, branchTest32_crr(masm, NonZero, regT0, regT0), target);
    JIT_linkList(jit, &fallThrough);
}
EMIT(jtrue) { emitJumpIfValue(jit, i, true); }
EMIT(jfalse) { emitJumpIfValue(jit, i, false); }

EMIT(typeof_is_object)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList slow = emitTypeofIsObject(jit->masm, regT0, regT1);
    JIT_addSlowCases(jit, &slow);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT1);
}
EMIT(typeof_is_function)
{
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JumpList slow = emitTypeofIsFunction(jit->masm, regT0, regT1);
    JIT_addSlowCases(jit, &slow);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT1);
}
EMIT(typeof_is_undefined)
{
    MacroAssembler *masm = jit->masm;
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump isCell = branchIfCell(masm, regT0);
    compare64_crir(masm, Equal, regT0, imm(ValueUndefined), regT0);
    Jump done = MacroAssembler_jump(masm);
    JIT_link(jit, isCell);
    Jump isMasquerading = branchTest8_cmi(masm, NonZero, (Address){ regT0, offsetof(JSCell, flags) }, imm(MasqueradesAsUndefined));
    move_ir(masm, imm(0), regT0);
    Jump notMasquerading = MacroAssembler_jump(masm);
    JIT_link(jit, isMasquerading);
    emitLoadStructure(masm, regT0, regT1);
    JIT_loadGlobalObject(masm, regT0);
    load64_mr(masm, (Address){ regT1, offsetof(Structure, realm) }, regT1);
    compare64_crrr(masm, Equal, regT0, regT1, regT0);
    JIT_link(jit, notMasquerading);
    JIT_link(jit, done);
    boxBoolean(masm, regT0, regT0);
    JIT_emitPutVirtualRegister(jit, OPERAND(0), regT0);
}

typedef struct Cases { int64_t *keys; int32_t *targets; uint32_t count; } Cases;
/// BinarySwitch wants each key once. A program may write one twice, then the first one counts.
static void addCase(Cases *cases, int64_t key, int32_t target)
{
    for (uint32_t i = 0; i < cases->count; i++)
        if (cases->keys[i] == key)
            return;
    cases->keys[cases->count] = key;
    cases->targets[cases->count++] = target;
}
static void emitBinarySwitch(JIT *jit, GPRReg value, const Cases *cases, bool isPointer, int32_t defaultOffset)
{
    BinarySwitch *binarySwitch = BinarySwitch_new(jit->masm, value, cases->keys, cases->count, isPointer);
    uint32_t reached;
    while (BinarySwitch_advance(binarySwitch, &reached))
        JIT_addJump(jit, MacroAssembler_jump(jit->masm), cases->targets[reached]);
    JIT_addJumps(jit, BinarySwitch_fallThrough(binarySwitch), defaultOffset);
}
static Cases newCases(JIT *jit, uint32_t room)
{
    return (Cases){ .keys = Arena_allocate(jit->arena, (room + 1) * sizeof(int64_t)), .targets = Arena_allocate(jit->arena, (room + 1) * sizeof(int32_t)) };
}
/// The tables have their room already (JIT.c): SimpleJumpTable::ensureCTITable.
static void emitSimpleSwitch(JIT *jit, uint32_t tableIndex, GPRReg value)
{
    MacroAssembler *masm = jit->masm;
    const UnlinkedSimpleJumpTable *table = &jit->unlinkedCodeBlock->unlinkedSwitchJumpTables[tableIndex];
    const struct SimpleJumpTable *linked = &jit->switchJumpTables[tableIndex];
    if (table->isList) {
        Cases cases = newCases(jit, table->size / 2);
        for (uint32_t n = 0; n < table->size; n += 2)
            addCase(&cases, table->branchOffsets[n], table->branchOffsets[n + 1] ? table->branchOffsets[n + 1] : table->defaultOffset);
        emitBinarySwitch(jit, value, &cases, false, table->defaultOffset);
        return;
    }
    sub32_ir(masm, imm(table->min), value);
    JIT_addJump(jit, branch32_cri(masm, AboveOrEqual, value, imm((int32_t)linked->size)), table->defaultOffset);
    move_ir(masm, imm((int64_t)(intptr_t)linked->ctiOffsets), regT2);
    load64_xr(masm, (BaseIndex){ .base = regT2, .index = value, .scale = TimesEight }, regT2);
    farJump_r(masm, regT2);
}
static void noteSwitch(JIT *jit, uint32_t type, uint32_t tableIndex, int32_t defaultOffset)
{
    Vector_append(jit->arena, &jit->switches, (SwitchRecord){ .type = type, .bytecodeOffset = BytecodeIndex_offset(jit->bytecodeIndex), .tableIndex = tableIndex, .defaultOffset = defaultOffset });
}
EMIT(switch_imm)
{
    MacroAssembler *masm = jit->masm;
    uint32_t tableIndex = (uint32_t)OPERAND(0);
    int32_t defaultOffset = jit->unlinkedCodeBlock->unlinkedSwitchJumpTables[tableIndex].defaultOffset;
    noteSwitch(jit, SwitchRecord_Immediate, tableIndex, defaultOffset);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    Jump notInt32 = branchIfNotInt32(masm, regT0);
    Label dispatch = MacroAssembler_label(masm);
    emitSimpleSwitch(jit, tableIndex, regT0);

    JIT_link(jit, notInt32);
    JumpList failures = { 0 };
    JumpList_append(masm, &failures, branchIfNotNumber(masm, regT0));
    unboxDouble(masm, regT0, regT2, fpRegT0);
    branchConvertDoubleToInt32(masm, fpRegT0, regT0, &failures, fpRegT1, false);
    Jump_linkTo(masm, MacroAssembler_jump(masm), dispatch);
    JIT_addJumps(jit, &failures, defaultOffset);
}
EMIT(switch_char)
{
    MacroAssembler *masm = jit->masm;
    uint32_t tableIndex = (uint32_t)OPERAND(0);
    int32_t defaultOffset = jit->unlinkedCodeBlock->unlinkedSwitchJumpTables[tableIndex].defaultOffset;
    noteSwitch(jit, SwitchRecord_Character, tableIndex, defaultOffset);
    Label dispatch = MacroAssembler_label(masm);
    jit->linkedJumps++;
    JIT_emitGetVirtualRegister(jit, OPERAND(1), regT0);
    JIT_addJump(jit, branchIfNotCell(masm, regT0), defaultOffset);
    JIT_addJump(jit, branchIfNotString(masm, regT0), defaultOffset);
    load64_mr(masm, (Address){ regT0, offsetof(JSString, fiber) }, regT4);
    Jump isRope = branchIfRopeStringImpl(masm, regT4);
    JIT_addJump(jit, branch32_cmi(masm, NotEqual, (Address){ regT4, offsetof(StringImpl, length) }, imm(1)), defaultOffset);
    load64_mr(masm, (Address){ regT4, offsetof(StringImpl, data) }, regT5);
    Jump is8Bit = branchTest32_cmi(masm, NonZero, (Address){ regT4, offsetof(StringImpl, hashAndFlags) }, imm(StringImpl_flagIs8Bit));
    load16_mr(masm, (Address){ regT5, 0 }, regT5);
    Jump loaded = MacroAssembler_jump(masm);
    JIT_link(jit, is8Bit);
    load8_mr(masm, (Address){ regT5, 0 }, regT5);
    JIT_link(jit, loaded);
    emitSimpleSwitch(jit, tableIndex, regT5);

    JIT_link(jit, isRope);
    JIT_addJump(jit, branch32_cmi(masm, NotEqual, (Address){ regT0, offsetof(JSRopeString, length) }, imm(1)), defaultOffset);
    JIT_callOperation(jit, operationResolveRope, JIT_argumentGlobalObject(), JIT_argument(regT0));
    Jump_linkTo(masm, MacroAssembler_jump(masm), dispatch);
}
EMIT(switch_string)
{
    MacroAssembler *masm = jit->masm;
    uint32_t tableIndex = (uint32_t)OPERAND(0);
    const UnlinkedStringJumpTable *table = &jit->unlinkedCodeBlock->unlinkedStringSwitchJumpTables[tableIndex];
    noteSwitch(jit, SwitchRecord_String, tableIndex, table->defaultOffset);
    JIT_emitGetVirtualRegister(jit, OPERAND(1), argumentGPR1);
    if (table->size && table->size <= maximumInlineStringSwitchCaseCount) {
        Cases cases = newCases(jit, table->size);
        for (uint32_t n = 0; n < table->size; n++) {
            assert(table->offsetTable[n].key->hashAndFlags & StringImpl_flagIsAtom);
            int32_t target = table->offsetTable[n].branchOffset;
            addCase(&cases, (int64_t)(intptr_t)table->offsetTable[n].key, target ? target : table->defaultOffset);
        }
        JumpList slow = { 0 };
        JumpList_append(masm, &slow, branchIfNotCell(masm, argumentGPR1));
        JumpList_append(masm, &slow, branchIfNotString(masm, argumentGPR1));
        load64_mr(masm, (Address){ argumentGPR1, offsetof(JSString, fiber) }, regT5);
        JumpList_append(masm, &slow, branchIfRopeStringImpl(masm, regT5));
        JumpList_append(masm, &slow, branchTest32_cmi(masm, Zero, (Address){ regT5, offsetof(StringImpl, hashAndFlags) }, imm(StringImpl_flagIsAtom)));
        emitBinarySwitch(jit, regT5, &cases, true, table->defaultOffset);
        JIT_linkList(jit, &slow);
    }
    JIT_callOperation(jit, operationSwitchStringWithUnknownKeyType, JIT_argumentGlobalObject(), JIT_argument(argumentGPR1), JIT_argumentImm(tableIndex));
    farJump_r(masm, returnValueGPR);
}
