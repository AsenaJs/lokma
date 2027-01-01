/// After dfg/DFGGraph.h (addSpeculationMode to roundShouldSpeculateInt32, isWithinPowerOfTwo, voteNode, voteChildren), DFGNode.h (prediction, shouldSpeculate..., canSpeculate..., mayHave...), DFGNodeFlags.h,
/// DFGCommon.h (PredictionPass) and DFGVariableAccessData.h (DoubleBallot) of JavaScriptCore (two-clause BSD): which kind of number an operation should bet on. The propagation of predictions, Fixup and
/// StrengthReduction ask the same questions, so they stand in one place.
#ifndef DFG_GRAPH_SPECULATION_H
#define DFG_GRAPH_SPECULATION_H
#include "dfg_graph.h"
#include <assert.h>

/// PrimaryPass: only the exits of the DFG count as rare cases, to find out what is a number at all. RareCasePass: those of Baseline too, except where a truth value came in. DoubleVotingPass: variables are
/// forced into fractions. FixupPass: all of it is over, and the same answers have to come out again.
typedef enum DFGPredictionPass { PrimaryPass, RareCasePass, DoubleVotingPass, FixupPass } DFGPredictionPass;
typedef enum DFGRareCaseProfilingSource { BaselineRareCase, DFGRareCase, AllRareCases } DFGRareCaseProfilingSource;
typedef enum DFGAddSpeculationMode { DontSpeculateInt32, SpeculateInt32AndTruncateConstants, SpeculateInt32 } DFGAddSpeculationMode;
/// The index into DFGVariableAccessData.votes.
typedef enum DFGDoubleBallot { VoteValue, VoteDouble } DFGDoubleBallot;

/// Prints the node and the reason, then stops the process (DFG_CRASH). Body: DFGInPlaceAbstractState.c.
_Noreturn void DFG_crash(DFGGraph *g, const DFGNode *node, const char *why);

enum { NodeBytecodeUsesAsArrayIndex = NodeBytecodeUsesAsNumber | NodeBytecodeNeedsNaNOrInfinity | NodeBytecodeUsesAsOther | NodeBytecodeUsesAsInt | NodeBytecodePrefersArrayIndex };
static inline bool bytecodeUsesAsNumber(DFGNodeFlags flags) { return flags & NodeBytecodeUsesAsNumber; }
static inline bool bytecodeCanTruncateInteger(DFGNodeFlags flags) { return !bytecodeUsesAsNumber(flags); }
static inline bool bytecodeCanIgnoreNegativeZero(DFGNodeFlags flags) { return !(flags & NodeBytecodeNeedsNegZero); }
static inline bool bytecodeCanIgnoreNaNAndInfinity(DFGNodeFlags flags) { return !(flags & NodeBytecodeNeedsNaNOrInfinity); }
bool nodeMayOverflowInt52(DFGNodeFlags flags, DFGRareCaseProfilingSource source), nodeMayOverflowInt32(DFGNodeFlags flags, DFGRareCaseProfilingSource source), nodeMayNegZero(DFGNodeFlags flags, DFGRareCaseProfilingSource source);
bool nodeCanSpeculateInt32(DFGNodeFlags flags, DFGRareCaseProfilingSource source), nodeCanSpeculateInt52(DFGNodeFlags flags, DFGRareCaseProfilingSource source);

/// The value of ECMAMode: strict is 0, sloppy 1.
static inline bool ECMAMode_isStrict(uint8_t mode) { return !mode; }

static inline DFGNodeFlags DFGNode_result(const DFGNode *n) { return n->flags & NodeResultMask; }
static inline bool DFGNode_mayHaveNonIntResult(const DFGNode *n) { return n->flags & NodeMayHaveNonIntResult; }
static inline bool DFGNode_mayHaveDoubleResult(const DFGNode *n) { return n->flags & NodeMayHaveDoubleResult; }
static inline bool DFGNode_mayHaveNonNumericResult(const DFGNode *n) { return n->flags & NodeMayHaveNonNumericResult; }
static inline bool DFGNode_mayHaveBigIntResult(const DFGNode *n) { return n->flags & NodeMayHaveHeapBigIntResult; }
static inline DFGNode *DFGNode_child1(const DFGNode *n) { assert(!DFGNode_hasVarArgs(n)); return DFGEdge_node(n->children.child[0]); }
static inline DFGNode *DFGNode_child2(const DFGNode *n) { assert(!DFGNode_hasVarArgs(n)); return DFGEdge_node(n->children.child[1]); }
static inline DFGNode *DFGNode_child3(const DFGNode *n) { assert(!DFGNode_hasVarArgs(n)); return DFGEdge_node(n->children.child[2]); }
/// Graph::child: wherever the children lie.
static inline DFGNode *DFGGraph_childAt(DFGGraph *g, const DFGNode *n, uint32_t i) { return DFGEdge_node(DFGNode_hasVarArgs(n) ? *DFGGraph_varArgChild(g, n, i) : n->children.child[i]); }
/// asJSValue() of a node that has a constant, and whether it is JSConstant, DoubleConstant or Int52Constant with a number in it.
static inline JSValue DFGNode_asJSValue(const DFGNode *n) { return DFGNode_constant(n)->value; }
static inline bool DFGNode_isNumberConstant(const DFGNode *n) { return DFGNode_isConstant(n) && JSValue_isNumber(DFGNode_asJSValue(n)); }
static inline double JSValue_asNumber(JSValue v) { return JSValue_isInt32(v) ? JSValue_asInt32(v) : JSValue_asDouble(v); }
static inline bool DFGNode_predict(DFGNode *n, SpeculatedType more) { return mergeSpeculation(&n->prediction, more); }

/// DFGNode_shouldSpeculate##name(n): the question name##Speculation of speculation.h about the prediction of the node.
#define DFG_SHOULD_SPECULATE(X) \
    X(Int32, isInt32Speculation) X(NotInt32, isNotInt32Speculation) X(Int32OrBoolean, isInt32OrBooleanSpeculation) X(Int32OrOther, isInt32OrOtherSpeculation) X(Int32ForArithmetic, isInt32SpeculationForArithmetic) \
    X(Int52, isInt32OrInt52Speculation) X(Int52OrOther, isInt32OrInt52OrOtherSpeculation) X(Double, isDoubleSpeculation) X(DoubleReal, isDoubleRealSpeculation) X(Number, isFullNumberSpeculation) \
    X(NumberOrBoolean, isFullNumberOrBooleanSpeculation) X(NumberOrBooleanExpectingDefined, isFullNumberOrBooleanSpeculationExpectingDefined) X(Boolean, isBooleanSpeculation) X(NotBoolean, isNotBooleanSpeculation) \
    X(Other, isOtherSpeculation) X(Misc, isMiscSpeculation) X(StringIdent, isStringIdentSpeculation) X(NotStringVar, isNotStringVarSpeculation) X(String, isStringSpeculation) X(NotString, isNotStringSpeculation) \
    X(StringOrOther, isStringOrOtherSpeculation) X(StringObject, isStringObjectSpeculation) X(StringOrStringObject, isStringOrStringObjectSpeculation) X(RegExpObject, isRegExpObjectSpeculation) \
    X(Symbol, isSymbolSpeculation) X(HeapBigInt, isHeapBigIntSpeculation) X(BigInt, isBigIntSpeculation) X(FinalObject, isFinalObjectSpeculation) X(FinalObjectOrOther, isFinalObjectOrOtherSpeculation) \
    X(Array, isArraySpeculation) X(Function, isFunctionSpeculation) X(ProxyObject, isProxyObjectSpeculation) X(SetObject, isSetObjectSpeculation) X(GlobalProxy, isGlobalProxySpeculation) \
    X(DerivedArray, isDerivedArraySpeculation) X(DirectArguments, isDirectArgumentsSpeculation) X(ScopedArguments, isScopedArgumentsSpeculation) X(Int8Array, isInt8ArraySpeculation) \
    X(Int16Array, isInt16ArraySpeculation) X(Int32Array, isInt32ArraySpeculation) X(Uint8Array, isUint8ArraySpeculation) X(Uint8ClampedArray, isUint8ClampedArraySpeculation) X(Uint16Array, isUint16ArraySpeculation) \
    X(Uint32Array, isUint32ArraySpeculation) X(Float16Array, isFloat16ArraySpeculation) X(Float32Array, isFloat32ArraySpeculation) X(Float64Array, isFloat64ArraySpeculation) \
    X(ArrayOrOther, isArrayOrOtherSpeculation) X(Object, isObjectSpeculation) X(ObjectOrOther, isObjectOrOtherSpeculation) X(Cell, isCellSpeculation) X(CellOrOther, isCellOrOtherSpeculation) X(NotCell, isNotCellSpeculation) \
    X(NotCellNorBigInt, isNotCellNorBigIntSpeculation) X(NotDouble, isNotDoubleSpeculation) X(NeitherDoubleNorHeapBigIntNorString, isNeitherDoubleNorHeapBigIntNorStringSpeculation) \
    X(NeitherDoubleNorHeapBigInt, isNeitherDoubleNorHeapBigIntSpeculation) X(UntypedForArithmetic, isUntypedSpeculationForArithmetic) X(UntypedForBitOps, isUntypedSpeculationForBitOps)
#define DFG_ONE(name, asks) static inline bool DFGNode_shouldSpeculate##name(const DFGNode *n) { return asks(n->prediction); }
DFG_SHOULD_SPECULATE(DFG_ONE)
#undef DFG_ONE
static inline bool DFGNode_sawBooleans(const DFGNode *n) { return n->prediction & SpecBoolean; }
/// A NaN among the kinds says nothing against a whole number if the operation has never given a fraction: a NaN would have come out of it. `mayHaveDoubleResult` is true where the source leaves it away.
static inline bool DFGNode_shouldSpeculateInt32OrBooleanForArithmetic(const DFGNode *n, bool mayHaveDoubleResult)
{
    return isInt32OrBooleanSpeculationForArithmetic(n->prediction) || (!mayHaveDoubleResult && isInt32OrBooleanSpeculationForArithmetic(n->prediction & ~SpecDoubleNaN));
}
static inline bool DFGNode_shouldSpeculateInt32OrBooleanExpectingDefined(const DFGNode *n, bool mayHaveDoubleResult)
{
    return isInt32OrBooleanSpeculationExpectingDefined(n->prediction) || (!mayHaveDoubleResult && isInt32OrBooleanSpeculationExpectingDefined(n->prediction & ~SpecDoubleNaN));
}

/// Of a node with one or two children.
DFGRareCaseProfilingSource DFGNode_sourceFor(const DFGNode *node, DFGPredictionPass pass);
static inline bool DFGNode_canSpeculateInt32From(const DFGNode *n, DFGRareCaseProfilingSource source) { return nodeCanSpeculateInt32(DFGNode_arithNodeFlags(n), source); }
static inline bool DFGNode_canSpeculateInt32(const DFGNode *n, DFGPredictionPass pass) { return nodeCanSpeculateInt32(DFGNode_arithNodeFlags(n), DFGNode_sourceFor(n, pass)); }
static inline bool DFGNode_canSpeculateInt52(const DFGNode *n, DFGPredictionPass pass) { return nodeCanSpeculateInt52(DFGNode_arithNodeFlags(n), DFGNode_sourceFor(n, pass)); }

/// hasExitSite(Node *, ExitKind): at the instruction that the node does something for.
static inline bool DFGGraph_nodeHasExitSite(DFGGraph *g, const DFGNode *node, uint8_t exitKind) { return DFGGraph_hasExitSite(g, node->origin.semantic, exitKind); }
/// Whether the absolute value is surely below 2^power. Behind Fixup also through changes of the representation and for elements of typed arrays.
bool DFGGraph_isWithinPowerOfTwo(DFGGraph *g, const DFGNode *node, int power);
DFGAddSpeculationMode DFGGraph_valueAddSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass), DFGGraph_arithAddSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass),
    DFGGraph_addSpeculationMode(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass);
static inline bool DFGGraph_addShouldSpeculateInt32(DFGGraph *g, const DFGNode *add, DFGPredictionPass pass) { return DFGGraph_addSpeculationMode(g, add, pass) != DontSpeculateInt32; }
bool DFGGraph_addShouldSpeculateInt52(DFGGraph *g, const DFGNode *add), DFGGraph_modShouldSpeculateInt52(DFGGraph *g, const DFGNode *node);
bool DFGGraph_binaryArithShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass), DFGGraph_binaryArithShouldSpeculateInt52(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass),
    DFGGraph_binaryArithShouldSpeculateHeapBigInt(DFGGraph *g, const DFGNode *node), DFGGraph_binaryArithShouldSpeculateUntyped(DFGGraph *g, const DFGNode *node);
/// A whole product that wraps is the double product cut to 32 bits only if that double is exact.
bool DFGGraph_mulProductIsExact(DFGGraph *g, const DFGNode *node), DFGGraph_mulShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass);
bool DFGGraph_unaryArithShouldSpeculateInt32(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass), DFGGraph_unaryArithShouldSpeculateInt52(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass),
    DFGGraph_unaryArithShouldSpeculateHeapBigInt(DFGGraph *g, const DFGNode *node);
/// ArithMin and ArithMax.
bool DFGGraph_variadicArithShouldSpeculateInt32(DFGGraph *g, DFGNode *node, DFGPredictionPass pass);
/// One side is a whole number, the other a fraction that is most likely a bound outside of 32 bits, as in a clamp to the safe integers.
bool DFGGraph_minMaxShouldSpeculateInt32BetweenDoubleBound(DFGGraph *g, const DFGNode *node, DFGPredictionPass pass);
bool DFGGraph_roundShouldSpeculateInt32(DFGGraph *g, const DFGNode *arithRound, DFGPredictionPass pass);
/// Whether a String object at this place surely becomes its text: nobody has touched the three methods that a script could see, and no exit has said otherwise.
bool DFGGraph_canOptimizeStringObjectAccess(DFGGraph *g, CodeOrigin origin);

/// For a variable behind this node, if there is one.
void DFGGraph_voteNode(DFGNode *node, DFGDoubleBallot ballot, float weight), DFGGraph_voteChildren(DFGGraph *g, const DFGNode *node, DFGDoubleBallot ballot, float weight);
#endif
