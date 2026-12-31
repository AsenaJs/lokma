/// JavaScriptCore: b3/B3Procedure.cpp, B3SparseCollection.h, B3BasicBlockUtils.h (BSD, two clauses). The owner of blocks, values and variables, written anew in C.
#include "dfg_graph.h"
#include <stdio.h>
#include "B3Internal.h"

void B3Procedure_setOptLevel(B3Procedure *p, uint8_t level)
{
    p->optLevel = level;
    if (p->code)
        p->code->optLevel = level;
}

B3Procedure *B3Procedure_new(Arena *arena)
{
    B3Procedure *p = Arena_allocate(arena, sizeof *p);
    p->arena = arena;
    p->lastPhaseName = "initial";
    p->numEntrypoints = 1;
    p->optLevel = 2;
    return p;
}

B3BasicBlock *B3Procedure_addBlock(B3Procedure *p, double frequency)
{
    B3BasicBlock *block = Arena_allocate(p->arena, sizeof *block);
    block->arena = p->arena;
    block->index = p->blocks.size;
    block->frequency = frequency;
    Vector_append(p->arena, &p->blocks, block);
    return block;
}

B3Variable *B3Procedure_addVariable(B3Procedure *p, B3Type type)
{
    B3Variable *v = Arena_allocate(p->arena, sizeof *v);
    v->index = p->variables.size;
    v->type = type;
    Vector_append(p->arena, &p->variables, v);
    return v;
}

B3Type B3Procedure_addTuple(B3Procedure *p, const B3Type *types, uint32_t count)
{
    B3Type *copy = Arena_allocate(p->arena, count * sizeof *copy);
    memcpy(copy, types, count * sizeof *copy);
    typeof(*p->tuples.data) entry = { copy, count };
    B3Type result = B3_Tuple | p->tuples.size;
    Vector_append(p->arena, &p->tuples, entry);
    return result;
}

static void attach(B3Procedure *p, B3Value *v)
{
    if (p->freeValues.size) {
        v->index = p->freeValues.data[--p->freeValues.size];
        p->values.data[v->index] = v;
        return;
    }
    v->index = p->values.size;
    Vector_append(p->arena, &p->values, v);
}

B3Value *B3Procedure_add(B3Procedure *p, B3Kind kind, B3Type type, B3Origin origin, uint32_t numChildren, B3Value *const *children)
{
    B3Opcode opcode = kind.opcode;
    size_t size = B3Value_sizeForOpcode(opcode);
    B3Value *v = Arena_allocate(p->arena, size);
    v->kind = kind;
    v->type = type;
    v->origin = origin;
    if (B3Opcode_hasVarArgs(opcode)) {
        v->shape = B3VarArgs;
        for (uint32_t i = 0; i < numChildren; i++)
            Vector_append(p->arena, &v->list, children[i]);
    } else {
        B3_check(numChildren <= 3, "too many children");
        v->shape = numChildren;
        for (uint32_t i = 0; i < numChildren; i++)
            v->child[i] = children[i];
    }
    if (B3Opcode_isMemory(opcode)) {
        B3MemoryValue *m = (B3MemoryValue *)v;
        m->range = B3_HEAP_TOP;
        m->controlDependent = true;
        if (B3Opcode_isAtomic(opcode))
            m->fenceRange = B3_HEAP_TOP;
        B3Type accessed = B3Opcode_isLoad(opcode) ? type : numChildren ? children[0]->type : B3_Int64;
        m->accessWidth = opcode == B3_Load8Z || opcode == B3_Load8S || opcode == B3_Store8 ? Width8
            : opcode == B3_Load16Z || opcode == B3_Load16S || opcode == B3_Store16 ? Width16
            : B3Type_width(accessed);
    } else if (opcode >= B3_MemoryMove && opcode <= B3_MemoryFill128) {
        B3BulkMemoryValue *m = (B3BulkMemoryValue *)v;
        m->readRange = B3_HEAP_TOP;
        m->writeRange = B3_HEAP_TOP;
    } else if (opcode == B3_Fence) {
        ((B3FenceValue *)v)->read = B3_HEAP_TOP;
        ((B3FenceValue *)v)->write = B3_HEAP_TOP;
    } else if (opcode == B3_CCall) {
        ((B3CCallValue *)v)->effects = B3Effects_forCall();
    } else if (opcode == B3_Patchpoint) {
        B3PatchpointValue *patch = (B3PatchpointValue *)v;
        patch->effects = B3Effects_forCall();
        if (!B3Type_isTuple(type))
            Vector_append(p->arena, &patch->resultConstraints, B3ValueRep_make(type == B3_Void ? B3ValueRep_WarmAny : B3ValueRep_SomeRegister));
    } else if (B3Opcode_isCheck(opcode)) {
        Vector_for(&v->list, i)
            Vector_append(p->arena, &((B3StackmapValue *)v)->reps, B3ValueRep_make(B3ValueRep_WarmAny));
    } else if (opcode == B3_ArgumentReg)
        ((B3ArgumentRegValue *)v)->reg = InvalidReg;
    attach(p, v);
    return v;
}

#define COPY_VECTOR(p, to, from) \
    do { \
        (to) = (typeof(to)){ 0 }; \
        Vector_for(&(from), i_) \
            Vector_append((p)->arena, &(to), (from).data[i_]); \
    } while (0)

B3Value *B3Procedure_clone(B3Procedure *p, const B3Value *v)
{
    size_t size = B3Value_sizeForOpcode(v->kind.opcode);
    B3Value *copy = Arena_allocate(p->arena, size);
    memcpy(copy, v, size);
    copy->owner = NULL;
    if (v->shape == B3VarArgs)
        COPY_VECTOR(p, copy->list, v->list);
    B3Opcode opcode = v->kind.opcode;
    if (opcode == B3_Switch)
        COPY_VECTOR(p, ((B3SwitchValue *)copy)->values, ((const B3SwitchValue *)v)->values);
    if (opcode == B3_Patchpoint)
        COPY_VECTOR(p, ((B3PatchpointValue *)copy)->resultConstraints, ((const B3PatchpointValue *)v)->resultConstraints);
    if (opcode == B3_Patchpoint || B3Opcode_isCheck(opcode))
        COPY_VECTOR(p, ((B3StackmapValue *)copy)->reps, ((const B3StackmapValue *)v)->reps);
    attach(p, copy);
    return copy;
}

void B3Procedure_deleteValue(B3Procedure *p, B3Value *v)
{
    B3_check(p->values.data[v->index] == v, "value deleted twice");
    p->values.data[v->index] = NULL;
    Vector_append(p->arena, &p->freeValues, v->index);
}

static B3Value *addConstantBits(B3Procedure *p, B3Origin o, B3Opcode opcode, B3Type type, uint64_t bits)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(opcode), type, o, 0, NULL);
    ((B3ConstValue *)v)->bits = bits;
    return v;
}

B3Value *B3Procedure_addInt32Constant(B3Procedure *p, B3Origin o, int32_t value)
{
    B3Value *v = addConstantBits(p, o, B3_Const32, B3_Int32, 0);
    ((B3ConstValue *)v)->i32 = value;
    return v;
}

B3Value *B3Procedure_addInt64Constant(B3Procedure *p, B3Origin o, int64_t value)
{
    return addConstantBits(p, o, B3_Const64, B3_Int64, (uint64_t)value);
}

B3Value *B3Procedure_addDoubleConstant(B3Procedure *p, B3Origin o, double value)
{
    B3Value *v = addConstantBits(p, o, B3_ConstDouble, B3_Double, 0);
    ((B3ConstValue *)v)->f64 = value;
    return v;
}

B3Value *B3Procedure_addFloatConstant(B3Procedure *p, B3Origin o, float value)
{
    B3Value *v = addConstantBits(p, o, B3_ConstFloat, B3_Float, 0);
    ((B3ConstValue *)v)->f32 = value;
    return v;
}

B3Value *B3Procedure_addBottom(B3Procedure *p, B3Origin origin, B3Type type)
{
    if (B3Type_isTuple(type))
        return B3Procedure_add(p, B3Kind_make(B3_BottomTuple), type, origin, 0, NULL);
    switch (type) {
    case B3_Int32:
        return B3Procedure_addInt32Constant(p, origin, 0);
    case B3_Int64:
        return B3Procedure_addInt64Constant(p, origin, 0);
    case B3_Float:
        return B3Procedure_addFloatConstant(p, origin, 0);
    case B3_Double:
        return B3Procedure_addDoubleConstant(p, origin, 0);
    case B3_V128:
        return addConstantBits(p, origin, B3_Const128, B3_V128, 0);
    }
    B3_unreachable("bottom of this type");
}

B3Value *B3Procedure_addIntConstant(B3Procedure *p, B3Origin origin, B3Type type, int64_t value)
{
    switch (type) {
    case B3_Int32:
        return B3Procedure_addInt32Constant(p, origin, (int32_t)value);
    case B3_Int64:
        return B3Procedure_addInt64Constant(p, origin, value);
    case B3_Double:
        return B3Procedure_addDoubleConstant(p, origin, (double)value);
    case B3_Float:
        return B3Procedure_addFloatConstant(p, origin, (float)value);
    }
    B3_unreachable("an integer of this type");
}

void B3Procedure_resetValueOwners(B3Procedure *p)
{
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i)
            block->values.data[i]->owner = block;
    }
}

static void recomputePredecessors(B3Procedure *p)
{
    Vector_for(&p->blocks, b) {
        if (p->blocks.data[b])
            p->blocks.data[b]->predecessors.size = 0;
    }
    BitVector seen = { 0 };
    Vector(B3BasicBlock *) worklist = { 0 };
    B3_check(p->blocks.size && p->blocks.data[0], "no entry block");
    BitVector_set(p->arena, &seen, 0);
    Vector_append(p->arena, &worklist, p->blocks.data[0]);
    while (worklist.size) {
        B3BasicBlock *block = worklist.data[--worklist.size];
        Vector_for(&block->successors, i) {
            B3BasicBlock *successor = block->successors.data[i].block;
            if (!successor->predecessors.size || Vector_last(&successor->predecessors) != block)
                Vector_append(p->arena, &successor->predecessors, block);
            if (!BitVector_get(&seen, successor->index)) {
                BitVector_set(p->arena, &seen, successor->index);
                Vector_append(p->arena, &worklist, successor);
            }
        }
    }
}

static bool isBlockDead(const B3BasicBlock *block)
{
    return block && block->index && !block->predecessors.size;
}

void B3Procedure_resetReachability(B3Procedure *p)
{
    recomputePredecessors(p);
    bool foundDead = false;
    BitVector deadPhis = { 0 };
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!isBlockDead(block))
            continue;
        foundDead = true;
        Vector_for(&block->values, i) {
            if (block->values.data[i]->kind.opcode == B3_Phi)
                BitVector_set(p->arena, &deadPhis, block->values.data[i]->index);
        }
    }
    if (!foundDead)
        return;
    Vector_for(&p->values, i) {
        B3Value *v = p->values.data[i];
        if (v && v->kind.opcode == B3_Upsilon && BitVector_get(&deadPhis, ((B3UpsilonValue *)v)->phi->index))
            B3Value_replaceWithNop(v);
    }
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!isBlockDead(block))
            continue;
        Vector_for(&block->values, i)
            B3Procedure_deleteValue(p, block->values.data[i]);
        p->blocks.data[b] = NULL;
    }
}

void B3Procedure_invalidateCFG(B3Procedure *p)
{
    p->dominators = NULL;
    p->backwardsDominators = NULL;
    p->naturalLoops = NULL;
}

void B3Procedure_deleteOrphans(B3Procedure *p)
{
    BitVector inBlocks = { 0 };
    Vector_for(&p->blocks, b) {
        B3BasicBlock *block = p->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i)
            BitVector_set(p->arena, &inBlocks, block->values.data[i]->index);
    }
    Vector(B3Value *) toRemove = { 0 };
    Vector_for(&p->values, i) {
        B3Value *v = p->values.data[i];
        if (!v)
            continue;
        if (!BitVector_get(&inBlocks, v->index))
            Vector_append(p->arena, &toRemove, v);
        else if (v->kind.opcode == B3_Upsilon && !((B3UpsilonValue *)v)->phi) {
            static char said[96];
            snprintf(said, sizeof said, "an anchor that no phi takes, node %s", v->origin ? DFG_nodeNames[((const DFGNode *)v->origin)->op] : "?");
            B3_unreachable(said);
        } else if (v->kind.opcode == B3_Upsilon && !BitVector_get(&inBlocks, ((B3UpsilonValue *)v)->phi->index))
            B3Value_replaceWithNop(v);
    }
    Vector_for(&toRemove, i)
        B3Procedure_deleteValue(p, toRemove.data[i]);
}

static uint32_t cfgNumNodes(const void *graph)
{
    return ((const B3Procedure *)graph)->blocks.size;
}

static bool cfgIsThere(const void *graph, uint32_t node)
{
    return ((const B3Procedure *)graph)->blocks.data[node] != NULL;
}

static uint32_t cfgSuccessors(const void *graph, uint32_t node, const uint32_t **list)
{
    B3BasicBlock *block = ((const B3Procedure *)graph)->blocks.data[node];
    block->cfgSuccessors.size = 0;
    Vector_for(&block->successors, i)
        Vector_append(block->arena, &block->cfgSuccessors, block->successors.data[i].block->index);
    *list = block->cfgSuccessors.data;
    return block->cfgSuccessors.size;
}

static uint32_t cfgPredecessors(const void *graph, uint32_t node, const uint32_t **list)
{
    B3BasicBlock *block = ((const B3Procedure *)graph)->blocks.data[node];
    block->cfgPredecessors.size = 0;
    Vector_for(&block->predecessors, i)
        Vector_append(block->arena, &block->cfgPredecessors, block->predecessors.data[i]->index);
    *list = block->cfgPredecessors.data;
    return block->cfgPredecessors.size;
}

CFG B3Procedure_cfg(B3Procedure *p)
{
    return (CFG){ p, cfgNumNodes, cfgIsThere, cfgSuccessors, cfgPredecessors };
}

Dominators *B3Procedure_dominators(B3Procedure *p)
{
    if (!p->dominators) {
        CFG cfg = B3Procedure_cfg(p);
        p->dominators = Dominators_new(p->arena, &cfg);
    }
    return p->dominators;
}

NaturalLoops *B3Procedure_naturalLoops(B3Procedure *p)
{
    if (!p->naturalLoops) {
        CFG cfg = B3Procedure_cfg(p);
        p->naturalLoops = NaturalLoops_new(p->arena, &cfg, B3Procedure_dominators(p));
    }
    return p->naturalLoops;
}

static bool sameKey(const void *a, const void *b)
{
    const B3ValueKey *x = a, *y = b;
    return x->kind.opcode == y->kind.opcode && x->kind.isChill == y->kind.isChill && x->kind.traps == y->kind.traps
        && x->kind.isCloningForbidden == y->kind.isCloningForbidden && x->type == y->type
        && !memcmp(x->child, y->child, sizeof x->child) && !memcmp(x->bits, y->bits, sizeof x->bits);
}

void B3Procedure_addFastConstant(B3Procedure *p, B3Value *constant)
{
    B3_check(B3Value_isConstant(constant), "fast constant is no constant");
    B3ValueKey *key = Arena_allocate(p->arena, sizeof *key);
    *key = B3Value_key(constant);
    p->fastConstants.equal = sameKey;
    bool isNew;
    KeyMap_add(p->arena, &p->fastConstants, B3ValueKey_hash(key), key, &isNew);
}

AirStackSlot *B3Procedure_addStackSlot(B3Procedure *p, uint64_t bytes)
{
    B3_check(p->code, "no Air code");
    return AirCode_addStackSlot(p->code, bytes, StackSlotKind_Locked);
}

void B3Procedure_pinRegister(B3Procedure *p, Reg reg)
{
    B3_check(p->code, "no Air code");
    AirCode_pinRegister(p->code, reg);
}

void B3Procedure_requestCallArgAreaSizeInBytes(B3Procedure *p, uint32_t bytes)
{
    B3_check(p->code, "no Air code");
    AirCode_requestCallArgAreaSizeInBytes(p->code, bytes);
}
