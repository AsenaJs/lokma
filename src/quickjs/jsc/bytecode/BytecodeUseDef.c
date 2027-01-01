/// Follows bytecode/BytecodeUseDef.cpp of JavaScriptCore (BSD): the registers that a step of an instruction reads and writes. The letters of the list in bytecode.h say it for most;
/// the instructions that are named here read a row of registers, a bit vector, or differ from step to step.
#include "bytecode.h"
#include "code_block.h"

static void use(const UseDefVisitor *visitor, VirtualRegister r) { visitor->use(visitor->opaque, r); }
static void def(const UseDefVisitor *visitor, VirtualRegister r) { visitor->def(visitor->opaque, r); }

/// The arguments of a call lie in one row below `argv`, `this` first.
static void useArguments(const UseDefVisitor *visitor, int32_t argc, int32_t argv) {
    VirtualRegister lastArg = -argv + CallFrame_thisArgumentOffset;
    for (int32_t i = 0; i < argc; i++)
        use(visitor, lastArg + i);
}

static void useRow(const UseDefVisitor *visitor, VirtualRegister base, int32_t count) {
    for (int32_t i = 0; i < count; i++)
        use(visitor, base - i);
}

static void forEachLiveLocal(const UnlinkedCodeBlock *code, uint32_t index, const UseDefVisitor *visitor, void (*each)(const UseDefVisitor *, VirtualRegister)) {
    const BitVector *live = &code->bitVectors[index];
    for (uint32_t local = 0; (local = BitVector_find(live, local, true)) < live->bits; local++)
        each(visitor, virtualRegisterForLocal(local));
}

void computeUsesForBytecodeIndex(const UnlinkedCodeBlock *code, const JSInstruction *i, uint32_t checkpoint, const UseDefVisitor *visitor) {
    const int32_t *o = i->operands;
    switch ((int)i->opcodeID) {
    case op_call_varargs:
    case op_tail_call_varargs:
    case op_construct_varargs:
    case op_super_construct_varargs:
        use(visitor, o[1]);
        use(visitor, o[2]);
        use(visitor, o[3]);
        return;
    case op_call_varargs_with_spread:
        use(visitor, o[1]);
        use(visitor, o[2]);
        useRow(visitor, o[4], o[5]);
        return;
    case op_iterator_open:
    case op_async_iterator_open:
        use(visitor, o[2]);
        use(visitor, o[3]);
        if (checkpoint >= 1)
            use(visitor, o[0]);
        return;
    case op_iterator_next:
        use(visitor, o[4]);
        use(visitor, o[3]);
        use(visitor, o[2]);
        return;
    case op_async_iterator_next:
        use(visitor, o[1]);
        use(visitor, o[2]);
        use(visitor, o[3]);
        if (o[4])
            use(visitor, virtualRegisterForArgumentIncludingThis(1) - o[5]);
        return;
    case op_instanceof:
        if (checkpoint == 0)
            use(visitor, o[2]);
        else if (checkpoint == 1) {
            use(visitor, o[1]);
            use(visitor, o[2]);
            use(visitor, o[3]);
        } else {
            use(visitor, o[1]);
            use(visitor, o[3]);
        }
        return;
    case op_new_array:
    case op_new_array_with_spread:
        useRow(visitor, o[1], o[2]);
        return;
    case op_strcat:
        useRow(visitor, o[1], o[2]);
        return;
    case op_call:
    case op_tail_call:
    case op_construct:
    case op_super_construct:
        use(visitor, o[1]);
        useArguments(visitor, o[2], o[3]);
        return;
    case op_call_ignore_result:
        use(visitor, o[0]);
        useArguments(visitor, o[1], o[2]);
        return;
    case op_call_direct_eval:
        use(visitor, o[1]);
        useArguments(visitor, o[2], o[3]);
        use(visitor, o[4]);
        use(visitor, o[5]);
        return;
    case op_save_generator_locals:
        use(visitor, o[0]);
        forEachLiveLocal(code, (uint32_t)o[1], visitor, use);
        return;
    case op_restore_generator_locals:
        use(visitor, o[0]);
        return;
    case op_enter:
    case op_new_reg_exp:
        return;
    }
    const char *letters = opcodeTraits[i->opcodeID].operands;
    for (uint32_t k = 0; k < i->operandCount; k++)
        if (letters[k] == 'r' || letters[k] == 'x')
            use(visitor, o[k]);
}

void computeDefsForBytecodeIndex(const UnlinkedCodeBlock *code, const JSInstruction *i, uint32_t checkpoint, const UseDefVisitor *visitor) {
    const int32_t *o = i->operands;
    switch ((int)i->opcodeID) {
    case op_call_varargs:
    case op_call_varargs_with_spread:
    case op_tail_call_varargs:
    case op_construct_varargs:
    case op_super_construct_varargs:
        if (checkpoint == 1)
            def(visitor, o[0]);
        return;
    case op_iterator_open:
    case op_async_iterator_open:
        if (checkpoint == 0)
            def(visitor, o[0]);
        else
            def(visitor, o[1]);
        return;
    case op_iterator_next:
        if (checkpoint == 0)
            def(visitor, o[3]);
        else if (checkpoint == 1) {
            def(visitor, o[0]);
            def(visitor, o[1]);
        } else
            def(visitor, o[1]);
        return;
    case op_instanceof:
        def(visitor, checkpoint == 2 ? o[0] : o[3]);
        return;
    case op_enter:
        for (uint32_t local = code->numVars; local--;)
            def(visitor, virtualRegisterForLocal(local));
        return;
    case op_restore_generator_locals:
        forEachLiveLocal(code, (uint32_t)o[1], visitor, def);
        return;
    }
    const char *letters = opcodeTraits[i->opcodeID].operands;
    for (uint32_t k = 0; k < i->operandCount; k++)
        if (letters[k] == 'w' || letters[k] == 'x')
            def(visitor, o[k]);
}

int32_t UnlinkedCodeBlock_jumpOffset(const UnlinkedCodeBlock *code, uint32_t offset, const JSInstruction *i) {
    int32_t target = 0;
    for (uint32_t k = 0; k < i->operandCount; k++)
        if (opcodeTraits[i->opcodeID].operands[k] == 'j')
            target = i->operands[k];
    for (uint32_t k = 0; !target && k < code->outOfLineJumpTargetCount; k++)
        if (code->outOfLineJumpTargets[k].bytecodeOffset == offset)
            target = code->outOfLineJumpTargets[k].target;
    return target;
}
