/// After dfg/DFGFixupPhase.cpp of JavaScriptCore (two-clause BSD): the state of the phase and its tools. DFGFixupTools.c has the tools, DFGFixupPhase.c the switch over the kinds of nodes.
#ifndef DFG_FIXUP_H
#define DFG_FIXUP_H
#include "DFGArgumentPosition.h"
#include "DFGEffects.h"
#include "DFGGraphSpeculation.h"
#include "osr.h"

typedef struct Fixup {
    DFGGraph *graph;
    DFGBasicBlock *block;
    uint32_t indexInBlock;
    DFGNode *currentNode;
    DFGInsertionSet insertions;
    bool profitabilityChanged;
} Fixup;
typedef bool (*DFGStorageCheck)(DFGArrayMode mode);

/// Doors that no header has yet. The questions stand in under the fixup; the tests bring bodies of their own.
/// CodeBlock::getArrayProfile and binaryArithProfileForBytecodeIndex: NULL if the instruction has none. The array profile is read under CodeBlock.lock.
ArrayProfile *CodeBlock_getArrayProfile(CodeBlock *code, BytecodeIndex at);
const ArithProfile *CodeBlock_binaryArithProfileForBytecodeIndex(CodeBlock *code, BytecodeIndex at);
Structure *JSGlobalObject_stringObjectStructure(JSGlobalObject *ctx), *JSGlobalObject_regExpStructure(JSGlobalObject *ctx);
JSValue VM_heapBigIntConstantOne(VM *vm);
bool MacroAssembler_supportsFloat16(void);
Structure *JSGlobalObject_objectStructureForObjectConstructor(JSGlobalObject *ctx);
JSObject *JSGlobalObject_stringPrototype(JSGlobalObject *ctx), *JSGlobalObject_numberPrototype(JSGlobalObject *ctx), *JSGlobalObject_symbolPrototype(JSGlobalObject *ctx), *JSGlobalObject_booleanPrototype(JSGlobalObject *ctx),
    *JSGlobalObject_numberProtoToStringFunction(JSGlobalObject *ctx);
JSValue JSGlobalObject_globalThis(JSGlobalObject *ctx);
/// The other way of JSGlobalObject_cell().
JSGlobalObject *JSGlobalObject_ofCell(JSCell *cell);
struct JSPropertyNameEnumerator *VM_emptyPropertyNameEnumerator(VM *vm);

static inline DFGEdge *edge1(DFGNode *n) { return &n->children.child[0]; }
static inline DFGEdge *edge2(DFGNode *n) { return &n->children.child[1]; }
static inline DFGEdge *edge3(DFGNode *n) { return &n->children.child[2]; }
static inline DFGNode *nodeOf(const DFGEdge *e) { return DFGEdge_node(*e); }
static inline bool hasInt52Result(const DFGNode *n) { return DFGNode_result(n) == NodeResultInt52; }
static inline bool hasDoubleResult(const DFGNode *n) { return DFGNode_result(n) == NodeResultDouble; }
static inline void setArithMode(DFGNode *n, DFGArithMode mode) { n->opInfo = mode; }
/// isWatching...Watchpoint(node): whether this set of the realm of the node may be relied on.
#define WATCHING(f, node, set) DFGGraph_isWatchingGlobalObjectWatchpoint((f)->graph, DFG_globalObjectFor((f)->graph, (node)), &JSGlobalObject_watchpoints(DFG_globalObjectFor((f)->graph, (node)))->set)

/// Inside of a function that has `f` and `node`. FIX_IF: gives the edge this kind if the prediction of its node says so, and tells whether it did.
#define FIX(use, edge) Fixup_fixEdge(f, use##Use, (edge))
#define SAW(name, edge) DFGNode_shouldSpeculate##name(nodeOf(edge))
#define BOTH(name) (SAW(name, edge1(node)) && SAW(name, edge2(node)))
#define FIX_IF(name, use, edge) (SAW(name, edge) && (FIX(use, edge), true))
#define VAR(i) DFGGraph_varArgChild(f->graph, node, (i))

/// insertNode at the node that is being looked at.
DFGNode *Fixup_insert(Fixup *f, SpeculatedType type, DFGNodeType op, uint64_t opInfo, DFGEdge a);
DFGNode *Fixup_insertCopy(Fixup *f, SpeculatedType type, const DFGNode *node);
DFGNode *Fixup_insertConstant(Fixup *f, SpeculatedType type, JSValue value);
/// A Check at the node itself, for a kind that is asked before the operation changes its form.
void Fixup_check(Fixup *f, DFGNode *node, DFGUseKind use);
StructureSet *Fixup_structureSet(Fixup *f, Structure *const *structures, uint32_t count);

void Fixup_observeUseKindOnNode(Fixup *f, DFGNode *node, DFGUseKind use);
void Fixup_fixEdge(Fixup *f, DFGUseKind use, DFGEdge *edge);
static inline void fixBoth(Fixup *f, DFGNode *node, DFGUseKind use)
{
    Fixup_fixEdge(f, use, edge1(node));
    Fixup_fixEdge(f, use, edge2(node));
}
/// A Check at the last place in front of the node where an exit is allowed.
void Fixup_insertCheck(Fixup *f, DFGUseKind use, DFGNode *node);
void Fixup_speculateForBarrier(Fixup *f, DFGEdge value);
void Fixup_fixIntConvertingEdge(Fixup *f, DFGEdge *edge), Fixup_fixIntOrBooleanEdge(Fixup *f, DFGEdge *edge), Fixup_fixDoubleOrBooleanEdge(Fixup *f, DFGEdge *edge);

bool Fixup_attemptToMakeIntegerAdd(Fixup *f, DFGNode *node), Fixup_attemptToMakeFastStringAdd(Fixup *f, DFGNode *node), Fixup_attemptToMakeGetArrayLength(Fixup *f, DFGNode *node);
void Fixup_convertStringAddUse(Fixup *f, DFGUseKind use, DFGNode *node, DFGEdge *edge), Fixup_convertToMakeRope(Fixup *f, DFGNode *node), Fixup_fixupMakeRope(Fixup *f, DFGNode *node);
void Fixup_createToString(Fixup *f, DFGUseKind use, DFGNode *node, DFGEdge *edge);
void Fixup_addCheckStructureForOriginalStringObjectUse(Fixup *f, DFGUseKind use, DFGNodeOrigin origin, DFGNode *node);
void Fixup_addRegExpPrimordialStructureCheck(Fixup *f, DFGNode *regExp, bool speculateLastIndexIsNumber);

/// The checks that an array mode asks for, and the node that gives the storage; NULL if `storageCheck` wants none.
DFGNode *Fixup_checkArray(Fixup *f, DFGArrayMode mode, DFGNodeOrigin origin, DFGNode *array, DFGNode *index, DFGStorageCheck storageCheck);
/// `storageChild` gets the storage. Generic changes nothing, ForceExit puts a ForceOSRExit in front.
void Fixup_blessArrayOperation(Fixup *f, DFGEdge base, DFGEdge index, DFGEdge *storageChild, DFGStorageCheck storageCheck);
bool Fixup_shouldSpeculateInt32Index(Fixup *f, const DFGNode *node, DFGEdge index);
void Fixup_setJSArraySaneChainIfPossible(Fixup *f, DFGNode *node), Fixup_setSaneChainIfPossible(Fixup *f, DFGNode *node, DFGArraySpeculation speculation);
bool Fixup_watchSaneChain(Fixup *f, const DFGNode *node);
bool Fixup_refineArrayModesForMultiGetByVal(Fixup *f, const DFGNode *node, ArrayModes *modes, DFGNodeFlags *flags), Fixup_refineArrayModesForMultiPutByVal(ArrayModes modes);
void Fixup_convertToHasIndexedProperty(Fixup *f, DFGNode *node);

/// The kinds that reach elements: DFGFixupElements.c. `node` is always the one that is being looked at.
void Fixup_fixupGetByVal(Fixup *f, DFGNode *node), Fixup_fixupPutByVal(Fixup *f, DFGNode *node), Fixup_fixupAtomics(Fixup *f, DFGNode *node), Fixup_fixupArrayPushOrUnshift(Fixup *f, DFGNode *node),
    Fixup_fixupArrayConcatAppendOne(Fixup *f, DFGNode *node), Fixup_fixupArrayIndexOfOrArrayIncludes(Fixup *f, DFGNode *node), Fixup_fixupNewArray(Fixup *f, DFGNode *node), Fixup_fixupNewArrayWithSpecies(Fixup *f, DFGNode *node),
    Fixup_fixupHasIndexedProperty(Fixup *f, DFGNode *node), Fixup_fixupEnumeratorNextUpdateIndexAndMode(Fixup *f, DFGNode *node);
/// GetArrayLength and the three of typed arrays: a mode that stays generic leaves.
void Fixup_fixupLength(Fixup *f, DFGNode *node, DFGStorageCheck storageCheck);

/// The kinds that turn a value into another or ask what it is: DFGFixupConversions.c.
void Fixup_convertToConstant(Fixup *f, DFGNode *node, JSValue value);
void Fixup_fixupCompareStrictEqAndSameValue(Fixup *f, DFGNode *node), Fixup_fixupIsCellWithType(Fixup *f, DFGNode *node), Fixup_fixupGetPrototypeOf(Fixup *f, DFGNode *node), Fixup_fixupToThis(Fixup *f, DFGNode *node),
    Fixup_fixupToPrimitive(Fixup *f, DFGNode *node), Fixup_fixupToPropertyKey(Fixup *f, DFGNode *node), Fixup_fixupToNumber(Fixup *f, DFGNode *node), Fixup_fixupToObject(Fixup *f, DFGNode *node),
    Fixup_fixupCallObjectConstructor(Fixup *f, DFGNode *node), Fixup_fixupToString(Fixup *f, DFGNode *node), Fixup_fixupStringValueOf(Fixup *f, DFGNode *node), Fixup_fixupNormalizeMapKey(Fixup *f, DFGNode *node),
    Fixup_fixupNumberQuestion(Fixup *f, DFGNode *node), Fixup_fixupParseInt(Fixup *f, DFGNode *node), Fixup_fixupNumberToStringWithRadix(Fixup *f, DFGNode *node);
/// Only without FTL: its own phase does this later.
bool Fixup_attemptToMakeDoubleResultForGet(Fixup *f, DFGNode *node), Fixup_attemptToMakeDoubleRepForPut(Fixup *f, DFGNode *node, DFGEdge *edge);

void Fixup_fixupGetAndSetLocalsInBlock(Fixup *f, DFGBasicBlock *block), Fixup_fixupChecksInBlock(Fixup *f, DFGBasicBlock *block);
#endif
