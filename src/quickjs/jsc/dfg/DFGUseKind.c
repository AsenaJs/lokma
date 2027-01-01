/// What a user of a value demands of it. After JavaScriptCore's dfg/DFGUseKind.h and .cpp (two-clause BSD); the rows are in dfg_use.h.
#include "dfg_use.h"

const char *const DFG_useKindNames[DFG_USE_KIND_COUNT] = {
#define DFG_ONE(name, passes, representation, check) #name,
    DFG_USE_KINDS(DFG_ONE)
#undef DFG_ONE
};
static const struct { SpeculatedType passes; char representation, check; } useKinds[DFG_USE_KIND_COUNT] = {
#define DFG_ONE(name, passes, representation, check) { passes, #representation[0], #check[0] },
    DFG_USE_KINDS(DFG_ONE)
#undef DFG_ONE
};

SpeculatedType DFG_typeFilterFor(DFGUseKind use) { return useKinds[use].passes; }
bool DFG_shouldNotHaveTypeCheck(DFGUseKind use) { return useKinds[use].check != 'C'; }
bool DFG_mayHaveTypeCheck(DFGUseKind use) { return !DFG_shouldNotHaveTypeCheck(use); }
bool DFG_isDouble(DFGUseKind use) { return useKinds[use].representation == 'D'; }
bool DFG_isInt32(DFGUseKind use) { return use == Int32Use || use == KnownInt32Use; }
bool DFG_isCell(DFGUseKind use) { return !(useKinds[use].passes & ~(SpeculatedType)SpecCellCheck); }

bool DFG_checkMayCrashIfInputIsEmpty(DFGUseKind use)
{
    switch (use) {
    case UntypedUse:
    case Int32Use:
    case KnownInt32Use:
    case AnyIntUse:
    case NumberUse:
    case BooleanUse:
    case KnownBooleanUse:
    case CellUse:
    case KnownCellUse:
    case KnownStorageUse:
    case CellOrOtherUse:
    case KnownOtherUse:
    case OtherUse:
    case MiscUse:
    case NotCellUse:
    case NotCellNorBigIntUse:
    case NotDoubleUse:
    case NeitherDoubleNorHeapBigIntUse:
    case NeitherDoubleNorHeapBigIntNorStringUse:
        return false;
    case RealNumberUse:
    case ObjectUse:
    case ArrayUse:
    case FunctionUse:
    case FinalObjectUse:
    case PromiseObjectUse:
    case RegExpObjectUse:
    case ProxyObjectUse:
    case DerivedArrayUse:
    case ObjectOrOtherUse:
    case StringIdentUse:
    case StringUse:
    case StringOrOtherUse:
    case KnownStringUse:
    case KnownPrimitiveUse:
    case SymbolUse:
    case HeapBigIntUse:
    case DateObjectUse:
    case MapObjectUse:
    case SetObjectUse:
    case MapIteratorObjectUse:
    case SetIteratorObjectUse:
    case WeakMapObjectUse:
    case WeakSetObjectUse:
    case DataViewObjectUse:
    case StringObjectUse:
    case StringOrStringObjectUse:
    case NotStringVarUse:
    case NotSymbolUse:
    case DoubleRepUse:
    case DoubleRepRealUse:
    case DoubleRepAnyIntUse:
    case Int52RepUse:
        return true;
    case DFG_USE_KIND_COUNT:
        break;
    }
    __builtin_trap();
}
