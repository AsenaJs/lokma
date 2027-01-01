/// After dfg/DFGPromotedHeapLocation.cpp of JavaScriptCore (two-clause BSD).
#include "DFGPromotedHeapLocation.h"

bool DFGPromotedLocationDescriptor_neededForMaterialization(DFGPromotedLocationDescriptor d)
{
    switch ((DFGPromotedLocationKind)d.kind) {
    case NamedPropertyPLoc: case ArrayIndexedPropertyPLoc: case ClosureVarPLoc: case RegExpObjectLastIndexPLoc: case InternalFieldObjectPLoc:
        return false;
    case InvalidPromotedLocationKind: case ActivationScopePLoc: case ActivationSymbolTablePLoc: case ArgumentCountPLoc: case ArgumentPLoc: case ArgumentsCalleePLoc: case ArrayButterflyPLoc:
    case ArrayButterflyPublicLengthPLoc: case FunctionActivationPLoc: case FunctionExecutablePLoc: case IndexedPropertyPLoc: case StructurePLoc: case PublicLengthPLoc: case VectorLengthPLoc: case SpreadPLoc:
    case NewArrayWithSpreadArgumentPLoc: case NewArrayBufferPLoc: case RegExpObjectRegExpPLoc:
        break;
    }
    return true;
}

DFGNode *DFGPromotedHeapLocation_createHint(DFGGraph *g, DFGPromotedHeapLocation at, DFGNodeOrigin origin, DFGNode *value)
{
    return DFGGraph_addNode(g, DFG_PutHint, origin, at.meta.kind, at.meta.info, DFGNode_defaultEdge(at.base), DFGNode_defaultEdge(value), DFG_NO_EDGE);
}
