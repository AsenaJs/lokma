/// Border of block 3: what a user of a value demands of it. JavaScriptCore: dfg/DFGUseKind.h, DFGEdge.h (two-clause BSD).
#ifndef DFG_USE_H
#define DFG_USE_H
#include "speculation.h"

/// X(name, kinds that pass, representation, check). Representation: V a value or a bare number, pointer or truth value in a general register, D a double in a register for fractions, I an Int52.
/// Check: C the user asks and leaves if the value is another, K somebody has asked already and asking again is a mistake, - everything passes.
#define DFG_USE_KINDS(X) \
    X(Untyped, SpecBytecodeTop, V, -) \
    X(Int32, SpecInt32Only, V, C) \
    X(KnownInt32, SpecInt32Only, V, K) \
    X(AnyInt, SpecInt32Only | SpecAnyIntAsDouble, V, C) \
    X(Number, SpecBytecodeNumber, V, C) \
    X(RealNumber, SpecBytecodeRealNumber, V, C) \
    X(Boolean, SpecBoolean, V, C) \
    X(KnownBoolean, SpecBoolean, V, K) \
    X(Cell, SpecCellCheck, V, C) \
    X(KnownCell, SpecCellCheck, V, K) \
    X(KnownStorage, SpecCellCheck, V, K) \
    X(CellOrOther, SpecCellCheck | SpecOther, V, C) \
    X(Object, SpecObject, V, C) \
    X(Array, SpecArray, V, C) \
    X(Function, SpecFunction, V, C) \
    X(FinalObject, SpecFinalObject, V, C) \
    X(PromiseObject, SpecPromiseObject, V, C) \
    X(RegExpObject, SpecRegExpObject, V, C) \
    X(ProxyObject, SpecProxyObject, V, C) \
    X(DerivedArray, SpecDerivedArray, V, C) \
    X(ObjectOrOther, SpecObject | SpecOther, V, C) \
    X(StringIdent, SpecStringIdent, V, C) \
    X(String, SpecString, V, C) \
    X(StringOrOther, SpecString | SpecOther, V, C) \
    X(KnownString, SpecString, V, K) \
    X(KnownPrimitive, SpecHeapTop & ~SpecObject, V, K) \
    X(Symbol, SpecSymbol, V, C) \
    X(HeapBigInt, SpecHeapBigInt, V, C) \
    X(DateObject, SpecDateObject, V, C) \
    X(MapObject, SpecMapObject, V, C) \
    X(SetObject, SpecSetObject, V, C) \
    X(MapIteratorObject, SpecMapIteratorObject, V, C) \
    X(SetIteratorObject, SpecSetIteratorObject, V, C) \
    X(WeakMapObject, SpecWeakMapObject, V, C) \
    X(WeakSetObject, SpecWeakSetObject, V, C) \
    X(DataViewObject, SpecDataViewObject, V, C) \
    X(StringObject, SpecStringObject, V, C) \
    X(StringOrStringObject, SpecString | SpecStringObject, V, C) \
    X(NotStringVar, ~SpecStringVar, V, C) \
    X(NotSymbol, ~SpecSymbol, V, C) \
    X(NotCell, ~SpecCellCheck, V, C) \
    X(NotCellNorBigInt, ~SpecCellCheck & ~SpecBigInt, V, C) \
    X(NotDouble, ~SpecFullDouble, V, C) \
    X(NeitherDoubleNorHeapBigInt, ~SpecFullDouble & ~SpecHeapBigInt, V, C) \
    X(NeitherDoubleNorHeapBigIntNorString, ~(SpecFullDouble | SpecHeapBigInt | SpecString), V, C) \
    X(KnownOther, SpecOther, V, K) \
    X(Other, SpecOther, V, C) \
    X(Misc, SpecMisc, V, C) \
    X(DoubleRep, SpecFullDouble, D, -) \
    X(DoubleRepReal, SpecDoubleReal, D, C) \
    X(DoubleRepAnyInt, SpecAnyIntAsDouble, D, C) \
    X(Int52Rep, SpecInt52Any, I, -)
/// GlobalProxyUse of JavaScriptCore is left out: quickjs-ng has no proxy for its global object (departure 3 of block 2).
typedef enum DFGUseKind {
#define DFG_ONE(name, passes, representation, check) name##Use,
    DFG_USE_KINDS(DFG_ONE)
#undef DFG_ONE
    DFG_USE_KIND_COUNT
} DFGUseKind;
extern const char *const DFG_useKindNames[DFG_USE_KIND_COUNT];
SpeculatedType DFG_typeFilterFor(DFGUseKind use);
/// Whether a user with this kind may write a check, and whether it must not.
bool DFG_mayHaveTypeCheck(DFGUseKind use), DFG_shouldNotHaveTypeCheck(DFGUseKind use);
/// Whether the kind lets only cells through (the empty value apart), is one of the three of doubles in a register for fractions, or one of the two of whole numbers.
bool DFG_isCell(DFGUseKind use), DFG_isDouble(DFGUseKind use), DFG_isInt32(DFGUseKind use);
/// Whether a value of these kinds needs no check any more. DFG_ is in front because CSE and the parser have an alreadyChecked of their own.
static inline bool DFG_alreadyChecked(DFGUseKind use, SpeculatedType type) { return !(type & ~DFG_typeFilterFor(use)); }
/// Whether the check for this kind goes to the head of a cell, or further, before it knows that there is one: then the empty value would crash it.
bool DFG_checkMayCrashIfInputIsEmpty(DFGUseKind use);

struct DFGNode;
/// One use of one node: its address in the lower 48 bits, then `proved`, `kills`, and six bits of use kind. The abstract interpreter writes `proved`, the generator reads it and leaves the
/// check out; `kills` is the last use in SSA.
typedef struct DFGEdge { uint64_t word; } DFGEdge;
#define DFG_EDGE_ADDRESS UINT64_C(0xffffffffffff)
#define DFG_NO_EDGE ((DFGEdge){ 0 })
static inline struct DFGNode *DFGEdge_node(DFGEdge e) { return (struct DFGNode *)(uintptr_t)(e.word & DFG_EDGE_ADDRESS); }
static inline DFGUseKind DFGEdge_useKind(DFGEdge e) { return (DFGUseKind)(e.word >> 50 & 0x3f); }
static inline bool DFGEdge_isProved(DFGEdge e) { return e.word >> 48 & 1; }
static inline bool DFGEdge_doesKill(DFGEdge e) { return e.word >> 49 & 1; }
static inline uint64_t DFGEdge_address(struct DFGNode *node) { uintptr_t address = (uintptr_t)node; if (address & ~DFG_EDGE_ADDRESS) __builtin_trap(); return address; }
static inline DFGEdge DFGEdge_make(struct DFGNode *node, DFGUseKind use) { return (DFGEdge){ DFGEdge_address(node) | (uint64_t)use << 50 }; }
static inline DFGEdge DFGEdge_withProofStatus(DFGEdge e, bool proved) { return (DFGEdge){ (e.word & ~(UINT64_C(1) << 48)) | (uint64_t)proved << 48 }; }
static inline DFGEdge DFGEdge_withKillStatus(DFGEdge e, bool kills) { return (DFGEdge){ (e.word & ~(UINT64_C(1) << 49)) | (uint64_t)kills << 49 }; }
static inline DFGEdge DFGEdge_withUseKind(DFGEdge e, DFGUseKind use) { return (DFGEdge){ (e.word & ~(UINT64_C(0x3f) << 50)) | (uint64_t)use << 50 }; }
static inline DFGEdge DFGEdge_withNode(DFGEdge e, struct DFGNode *node) { return (DFGEdge){ (e.word & ~DFG_EDGE_ADDRESS) | DFGEdge_address(node) }; }
static inline bool DFGEdge_willHaveCheck(DFGEdge e) { return !DFGEdge_isProved(e) && !DFG_shouldNotHaveTypeCheck(DFGEdge_useKind(e)); }
_Static_assert(DFG_USE_KIND_COUNT <= 64, "six bits");
#endif
