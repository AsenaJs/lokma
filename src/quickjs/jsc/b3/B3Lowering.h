#ifndef LOKMA_B3_LOWERING_H
#define LOKMA_B3_LOWERING_H
/// What moveConstants, the small phases and both lowerMacros share: making a value where it is wanted, blocks beside a block, data that lives as long as the code. JavaScriptCore:
/// b3/B3BasicBlockInlines.h, B3InsertionSetInlines.h, B3BasicBlockUtils.h, B3Procedure.cpp (addDataSection) (BSD, two clauses), written anew in C. Parts the small phases of B3 and the macros of B3.
#include "B3Phases.h"
#include "B3ReduceStrength.h"

/// isX86() and isARM64(). `isX86` alone is a name of AirInternal.h.
#if defined(__x86_64__) || defined(_M_X64)
enum { B3_isX86 = 1, B3_isARM64 = 0 };
#else
enum { B3_isX86 = 0, B3_isARM64 = 1 };
#endif
/// MacroAssembler::supportsFloatingPointRounding().
static inline bool B3_supportsFloatingPointRounding(void) { return B3_isARM64 || CPUFeatures_supported() & CPU_SSE4_1; }

/// A value whose type follows from opcode and children, in no block. Children that are not there are NULL.
static inline B3Value *B3Procedure_addNew(B3Procedure *p, B3Kind kind, B3Origin origin, B3Value *a, B3Value *b, B3Value *c)
{
    B3Value *const children[] = { a, b, c };
    uint32_t count = c ? 3 : b ? 2 : a ? 1 : 0;
    return B3Procedure_add(p, kind, B3Value_typeFor(kind, children, count), origin, count, children);
}
static inline B3Value *B3Procedure_addUpsilon(B3Procedure *p, B3Origin origin, B3Value *value, B3Value *phi)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(B3_Upsilon), B3_Void, origin, 1, &value);
    ((B3UpsilonValue *)v)->phi = phi;
    return v;
}
/// ConstDoubleValue or ConstFloatValue with exactly these bits.
static inline B3Value *B3Procedure_addFPConstantBits(B3Procedure *p, B3Origin origin, B3Type type, uint64_t bits)
{
    B3Value *v = B3Procedure_add(p, B3Kind_make(type == B3_Double ? B3_ConstDouble : B3_ConstFloat), type, origin, 0, NULL);
    ((B3ConstValue *)v)->bits = bits;
    return v;
}
static inline B3Value *B3Procedure_addPointerConstant(B3Procedure *p, B3Origin origin, const void *pointer) { return B3Procedure_addInt64Constant(p, origin, (int64_t)(uintptr_t)pointer); }
/// CCallValue with Effects::none(): the function and its arguments are the children.
B3Value *B3Procedure_addPureCall(B3Procedure *p, B3Origin origin, B3Type type, B3Value *function, B3Value *a, B3Value *b);

/// appendNew<Value>() and insert<Value>().
static inline B3Value *B3BasicBlock_appendValue(B3Procedure *p, B3BasicBlock *block, B3Value *v)
{
    B3BasicBlock_append(p, block, v);
    return v;
}
static inline B3Value *B3BasicBlock_appendNew(B3Procedure *p, B3BasicBlock *block, B3Kind kind, B3Origin origin, B3Value *a, B3Value *b, B3Value *c)
{
    return B3BasicBlock_appendValue(p, block, B3Procedure_addNew(p, kind, origin, a, b, c));
}
static inline B3Value *B3InsertionSet_insertNew(B3InsertionSet *s, uint32_t index, B3Kind kind, B3Origin origin, B3Value *a, B3Value *b, B3Value *c)
{
    return B3InsertionSet_insertValue(s, index, B3Procedure_addNew(s->proc, kind, origin, a, b, c));
}
static inline B3Value *B3InsertionSet_insertClone(B3InsertionSet *s, uint32_t index, const B3Value *v) { return B3InsertionSet_insertValue(s, index, B3Procedure_clone(s->proc, v)); }
static inline B3Value *B3BasicBlock_appendIntConstant(B3Procedure *p, B3BasicBlock *block, B3Origin origin, B3Type type, int64_t value)
{
    return B3BasicBlock_appendValue(p, block, B3Procedure_addIntConstant(p, origin, type, value));
}
static inline B3Value *B3InsertionSet_insertIntConstant(B3InsertionSet *s, uint32_t index, B3Origin origin, B3Type type, int64_t value)
{
    return B3InsertionSet_insertValue(s, index, B3Procedure_addIntConstant(s->proc, origin, type, value));
}
/// replaceLastWithNew<Value>().
void B3BasicBlock_removeLast(B3Procedure *p, B3BasicBlock *block);
static inline B3Value *B3BasicBlock_replaceLastWithNew(B3Procedure *p, B3BasicBlock *block, B3Kind kind, B3Origin origin, B3Value *a)
{
    B3BasicBlock_removeLast(p, block);
    return B3BasicBlock_appendNew(p, block, kind, origin, a, NULL, NULL);
}
/// Value::replaceWithNopIgnoringType().
static inline void B3Value_replaceWithNopIgnoringType(B3Value *v)
{
    v->type = B3_Void;
    B3Value_replaceWithNop(v);
}
/// Value::isFree().
bool B3Value_isFree(const B3Value *v);
/// The value as a load, store or atomic, or NULL: as<MemoryValue>().
static inline B3MemoryValue *B3Value_asMemory(B3Value *v) { return B3Opcode_isMemory(v->kind.opcode) ? (B3MemoryValue *)v : NULL; }
static inline B3Value **B3MemoryValue_pointer(B3MemoryValue *m) { return &m->base.child[m->base.shape - 1]; }
static inline bool B3MemoryValue_hasFence(const B3MemoryValue *m) { return m->fenceRange.begin != m->fenceRange.end; }
bool B3MemoryValue_isLegalOffset(const B3MemoryValue *m, int64_t offset);

static inline B3FrequentedBlock B3FrequentedBlock_normal(B3BasicBlock *block) { return (B3FrequentedBlock){ block, FrequencyClass_Normal }; }
static inline B3FrequentedBlock B3FrequentedBlock_rare(B3BasicBlock *block) { return (B3FrequentedBlock){ block, FrequencyClass_Rare }; }
void B3BasicBlock_updatePredecessorsAfter(B3BasicBlock *root);
B3BasicBlock *B3BlockInsertionSet_insertAfter(B3BlockInsertionSet *s, B3BasicBlock *after, double frequency);
/// An empty block in front of `before` that is as frequent as it.
static inline B3BasicBlock *B3BlockInsertionSet_newBefore(B3BlockInsertionSet *s, B3BasicBlock *before) { return B3BlockInsertionSet_insertBefore(s, before, before->frequency); }
/// Procedure::backwardsDominators(). Block n is node n + 1 (SingleRootGraph_node()).
const Dominators *B3Procedure_backwardsDominators(B3Procedure *p);

/// Procedure::addDataSection(): zeroed memory of the system, 16 bytes aligned, that the finished code reads. It stands in B3Procedure.dataSections; whoever ends the plan hands the list to the
/// JITCode, or destroys it when no code came out. NULL for no bytes.
void *B3Procedure_addDataSection(B3Procedure *p, size_t size);
size_t B3DataSection_size(const void *section);
void B3DataSection_destroy(void *section);
void B3Procedure_destroyDataSections(B3Procedure *p);

/// The table of a Switch. The generator of its Patchpoint gets it as `data` and writes a jump to its only operand; when the code has its place, `table[i]` becomes the place of the case
/// `first value + i`, or of the fall through. `handledIndices[k]` is the place in the table of successor k of the block; the last successor is the fall through.
typedef struct B3JumpTable { void **table; uint32_t tableSize, numCases, *handledIndices; } B3JumpTable;
B3StackmapGenerator B3JumpTable_generate;
/// `locations`: one for each successor.
void B3JumpTable_fill(const B3JumpTable *t, void *const *locations);
/// arm64: Int32 out of a double, toward zero, for the remainder of two doubles.
B3StackmapGenerator B3LowerMacros_truncateDoubleToInt32;
#endif
