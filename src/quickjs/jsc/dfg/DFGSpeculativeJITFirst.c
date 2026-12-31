/// The first nodes of other parts, so that something runs: a part that writes its own takes the body out of here. Branch: the generator of comparisons; CheckStructure, GetByOffset, GetButterfly: the generator of structures.
/// Follows dfg/DFGSpeculativeJIT.cpp and DFGSpeculativeJIT64.cpp (two-clause BSD).
#include "dfg_codegen.h"
#include "AssemblyHelpers.h"

#define NODE(name) __attribute__((weak)) void DFGSpeculativeJIT_compile##name(DFGSpeculativeJIT *j, DFGNode *node)

NODE(Branch)
{
    DFGBasicBlock *taken = DFGNode_branchData(node)->taken.block, *notTaken = DFGNode_branchData(node)->notTaken.block;
    const DFGEdge e = node->children.child[0];
    DFG_ASSERT(DFGEdge_useKind(e) == BooleanUse || DFGEdge_useKind(e) == KnownBooleanUse);
    DFG_OPERAND_MANUAL(value, JSValue, e);
    const Reg r = DFG_reg(value);
    if (!DFGSpeculativeJIT_needsTypeCheck(j, e, SpecBoolean)) {
        ResultCondition condition = NonZero;
        if (taken == DFGSpeculativeJIT_nextBlock(j)) {
            condition = Zero;
            DFGBasicBlock *t = taken;
            taken = notTaken;
            notTaken = t;
        }
        DFGSpeculativeJIT_addBranch(j, branchTest32_cri(j->masm, condition, r, TrustedImm(1)), taken);
        DFGSpeculativeJIT_jumpTo(j, notTaken);
    } else {
        DFGSpeculativeJIT_addBranch(j, branch64_cri(j->masm, Equal, r, TrustedImm(ValueFalse)), notTaken);
        DFGSpeculativeJIT_addBranch(j, branch64_cri(j->masm, Equal, r, TrustedImm(ValueTrue)), taken);
        DFGSpeculativeJIT_typeCheck(j, r, e, SpecBoolean, MacroAssembler_jump(j->masm));
    }
    DFGSpeculativeJIT_noResult(j, node);
}
NODE(CheckStructure)
{
    const DFGEdge e = node->children.child[0];
    if (DFGEdge_useKind(e) == CellOrOtherUse) {
        DFG_OPERAND_MANUAL(value, JSValue, e);
        DFG_GPR_TEMPORARY(temp);
        const Reg r = DFG_reg(value);
        const Jump cell = branchIfCell(j->masm, r);
        DFG_TYPE_CHECK(r, e, SpecCell | SpecOther, branchIfNotOther(j->masm, r, DFG_reg(temp)));
        const Jump done = MacroAssembler_jump(j->masm);
        Jump_link(j->masm, cell);
        DFGSpeculativeJIT_emitStructureCheck(j, node, r, DFG_reg(temp));
        Jump_link(j->masm, done);
    } else {
        DFG_OPERAND(cell, SpeculateCell, e);
        DFGSpeculativeJIT_emitStructureCheck(j, node, DFG_reg(cell), InvalidReg);
    }
    DFGSpeculativeJIT_noResult(j, node);
}
NODE(GetByOffset)
{
    DFG_ASSERT((node->flags & NodeResultMask) != NodeResultDouble);
    const PropertyOffset offset = DFGNode_storageAccessData(node)->offset;
    DFG_OPERAND(storage, Storage, node->children.child[0]);
    const Reg from = DFG_reg(storage);
    DFG_GPR_REUSE(result, storage);
    const int32_t bytes = offset < firstOutOfLineOffset ? (int32_t)sizeof(JSObject) + offset * 8 : -(int32_t)sizeof(IndexingHeader) - (offset - firstOutOfLineOffset + 1) * 8;
    load64_mr(j->masm, (Address){ from, bytes }, DFG_reg(result));
    DFGSpeculativeJIT_jsValueResult(j, DFG_reg(result), node);
}
NODE(GetButterfly)
{
    DFG_OPERAND(base, SpeculateCell, node->children.child[0]);
    const Reg from = DFG_reg(base);
    DFG_GPR_REUSE(result, base);
    load64_mr(j->masm, (Address){ from, offsetof(JSObject, butterfly) }, DFG_reg(result));
    DFGSpeculativeJIT_storageResult(j, DFG_reg(result), node);
}
/// The parser puts one behind a catch for each local that lives there; DFG_prepareCatchOSREntry() has filled the buffer.
NODE(ExtractCatchLocal)
{
    DFG_GPR_TEMPORARY(result);
    load64_ar(j->masm, (AbsoluteAddress){ &j->jitCode->common.catchOSREntryBuffer->values[node->opInfo] }, DFG_reg(result));
    DFGSpeculativeJIT_jsValueResult(j, DFG_reg(result), node);
}
NODE(ClearCatchLocals)
{
    DFG_GPR_TEMPORARY(scratch);
    move_ir(j->masm, TrustedImm((int64_t)(uintptr_t)&j->jitCode->common.catchOSREntryBuffer->activeLength), DFG_reg(scratch));
    store64_im(j->masm, TrustedImm(0), (Address){ DFG_reg(scratch), 0 });
    DFGSpeculativeJIT_noResult(j, node);
}
