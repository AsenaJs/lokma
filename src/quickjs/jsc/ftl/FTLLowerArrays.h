#ifndef LOKMA_FTL_LOWER_ARRAYS_H
#define LOKMA_FTL_LOWER_ARRAYS_H
/// Our own declarations for the port.
/// The forms of GetByVal, PutByVal and GetArrayLength that are not lists: FTLLowerArrays.c holds the nodes and hands these over. Each has a weak body that says "not there" until its part gives one.
#include "ftl.h"
#include "layout.h"
#include <string.h>
/// The lowering of texts: Array_String.
void FTLLowerDFGToB3_getByValOfString(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_getArrayLengthOfString(FTLLowerDFGToB3 *l, DFGNode *node);
/// The lowering of views: every mode with DFGArrayMode_isSomeTypedArrayView().
void FTLLowerDFGToB3_getByValOfView(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_putByValOfView(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_getArrayLengthOfView(FTLLowerDFGToB3 *l, DFGNode *node);
/// The lowering of objects, with the caches: a node that stands in neither DFGGraph.slowGetByVal nor slowPutByVal.
void FTLLowerDFGToB3_getByValWithCache(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_putByValWithCache(FTLLowerDFGToB3 *l, DFGNode *node);
/// An element: the heap of its own if the index is proved to be one number.
B3TypedPointer FTLLowerDFGToB3_baseIndexWithProvenValue(FTLLowerDFGToB3 *l, B3IndexedAbstractHeap *heap, LValue storage, LValue index, DFGEdge e);
/// GetByVal of every mode but Generic and the BigInt views as a boxed value, without setting a result: for EnumeratorGetByVal, whose other ways give one too.
LValue FTLLowerDFGToB3_getByValBoxed(FTLLowerDFGToB3 *l, DFGNode *node);
/// Its forms of the others. The lowering of views: what getByValOfView() sets, boxed (an element of 32 bits without a sign that does not fit Int32 becomes a double, nothing leaves for it). The lowering of texts has stringCharAt().
LValue FTLLowerDFGToB3_boxedElementOfView(FTLLowerDFGToB3 *l, DFGNode *node), FTLLowerDFGToB3_stringCharAt(FTLLowerDFGToB3 *l, DFGNode *node);
/// The lowering of views, for MultiGetByVal and MultiPutByVal: typedArrayLength (Int64; `type` is the JSType, 0 for any view), an element as Int32 or Double, a store of an Int32 with the rounding and clamping of the
/// kind, and doubleToInt32, ToInt32 of a double.
LValue FTLLowerDFGToB3_lengthOfView(FTLLowerDFGToB3 *l, LValue base, bool acceptResizable, uint8_t type, DFGEdge edge), FTLLowerDFGToB3_loadFromView(FTLLowerDFGToB3 *l, LValue storage, LValue index, DFGArrayType type),
    FTLLowerDFGToB3_truncateDouble(FTLLowerDFGToB3 *l, LValue v);
void FTLLowerDFGToB3_storeInt32ToView(FTLLowerDFGToB3 *l, LValue storage, LValue index, LValue value, DFGArrayType type);
/// What a PhantomNewArrayBuffer or a PhantomCreateRest would have made the list of.
static inline JSCellButterfly *constantButterfly(const DFGNode *node) { return (JSCellButterfly *)(void *)JSValue_asCell(DFGNode_cellOperand(node)->value); }
/// JSCellButterfly::get(): never the bare number of a list of doubles.
static inline JSValue butterflyValueAt(const JSCellButterfly *butterfly, uint32_t i)
{
    double d;
    if ((butterfly->cell.indexingTypeAndMisc & IndexingShapeMask) != DoubleShape)
        return butterfly->values[i];
    memcpy(&d, &butterfly->values[i], sizeof d);
    return JSValue_fromDouble(d);
}
static inline uint32_t skippedByRest(const DFGNode *rest) { return (uint32_t)rest->opInfo; }
static inline const InlineCallFrame *frameOf(const DFGNode *node) { return node->origin.semantic.inlineCallFrame; }
/// How many arguments of a frame (NULL: the running one) a `...rest` behind `skip` others would hold, as Int32: for the calls that hand on a list which was never made.
LValue FTLLowerDFGToB3_getSpreadLengthFromInlineCallFrame(FTLLowerDFGToB3 *l, const InlineCallFrame *frame, uint32_t skip);
#endif
