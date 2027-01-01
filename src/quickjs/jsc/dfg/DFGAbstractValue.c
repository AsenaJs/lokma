/// What is proved of one value. After JavaScriptCore's dfg/DFGAbstractValue.h and .cpp, DFGAbstractValueClobberEpoch.h, and dumpArrayModes of bytecode/ArrayProfile.cpp (two-clause BSD);
/// speculationFromClassInfoInheritance after bytecode/SpeculatedType.cpp (three-clause BSD).
#include "dfg_abstract_value.h"
#include "dfg_array_mode.h"
#include <stdio.h>
#include <stdlib.h>

static bool validateTypeAcceptingBoxedInt52(const DFGAbstractValue *v, JSValue value)
{
    if (DFGAbstractValue_isBytecodeTop(v))
        return true;
    if ((v->type & SpecInt52Any) && speculationChecked(int52AwareSpeculationFromValue(value), v->type))
        return true;
    return speculationChecked(speculationFromValue(value), v->type);
}

void DFGAbstractValue_checkConsistency(const DFGAbstractValue *v)
{
#ifdef LOKMA_JIT_TESTS
    const char *broken = NULL;
    if (!(v->type & SpecCell) && (!DFGStructureAbstractValue_isClear(&v->structure) || v->arrayModes))
        broken = "no cell, but structures or array modes";
    else if (DFGAbstractValue_isClear(v) && v->value != ValueEmpty)
        broken = "nothing is possible, but there is a value";
    else if (v->value != ValueEmpty && !validateTypeAcceptingBoxedInt52(v, v->value))
        broken = "the value is not of the kinds";
    if (broken) {
        fprintf(stderr, "DFGAbstractValue: %s. Kinds 0x%llx, modes 0x%x, structures 0x%llx, value 0x%llx\n", broken, (unsigned long long)v->type, v->arrayModes, (unsigned long long)v->structure.word,
            (unsigned long long)v->value);
        abort();
    }
#else
    (void)v;
#endif
}
void DFGAbstractValue_assertIsRegistered(const DFGAbstractValue *v, DFGGraph *g)
{
#ifdef LOKMA_JIT_TESTS
    DFGStructureAbstractValue_assertIsRegistered(&v->structure, g);
#else
    (void)v, (void)g;
#endif
}

void DFGAbstractValue_clear(DFGAbstractValue *v)
{
    v->type = SpecNone;
    v->arrayModes = 0;
    DFGStructureAbstractValue_clear(&v->structure);
    v->value = ValueEmpty;
}
static void makeTop(DFGAbstractValue *v, SpeculatedType top)
{
    v->type = top;
    v->arrayModes = ALL_ARRAY_MODES;
    DFGStructureAbstractValue_makeTop(&v->structure);
    v->value = ValueEmpty;
}
void DFGAbstractValue_makeHeapTop(DFGAbstractValue *v) { makeTop(v, SpecHeapTop); }
void DFGAbstractValue_makeBytecodeTop(DFGAbstractValue *v) { makeTop(v, SpecBytecodeTop); }
void DFGAbstractValue_makeFullTop(DFGAbstractValue *v) { makeTop(v, SpecFullTop); }
static bool isTopWith(const DFGAbstractValue *v, SpeculatedType top)
{
    return (v->type | top) == v->type && DFGStructureAbstractValue_isTop(&v->structure) && v->arrayModes == ALL_ARRAY_MODES && v->value == ValueEmpty;
}
bool DFGAbstractValue_isHeapTop(const DFGAbstractValue *v) { return isTopWith(v, SpecHeapTop); }
bool DFGAbstractValue_isBytecodeTop(const DFGAbstractValue *v) { return isTopWith(v, SpecBytecodeTop); }
bool DFGAbstractValue_equals(const DFGAbstractValue *a, const DFGAbstractValue *b)
{
    return a->type == b->type && a->arrayModes == b->arrayModes && DFGStructureAbstractValue_equals(&a->structure, &b->structure) && a->value == b->value;
}

void DFGAbstractValue_clobberStructures(DFGAbstractValue *v, DFGGraph *g)
{
    if (v->type & SpecCell) {
        DFGStructureAbstractValue_clobber(&v->structure, g);
        v->arrayModes = ALL_ARRAY_MODES;
    }
    DFGAbstractValue_checkConsistency(v);
}
void DFGAbstractValue_fastForwardFromTo(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch from, DFGAbstractValueClobberEpoch to)
{
    if (to == from || !(v->type & SpecCell))
        return;
    if (DFGAbstractValueClobberEpoch_clobberEpoch(to) != DFGAbstractValueClobberEpoch_clobberEpoch(from))
        DFGAbstractValue_clobberStructures(v, g);
    if (DFGAbstractValueClobberEpoch_structureClobberState(to) == DFG_StructuresAreWatched)
        DFGStructureAbstractValue_observeInvalidationPoint(&v->structure);
    DFGAbstractValue_checkConsistency(v);
}
void DFGAbstractValue_fastForwardTo(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch to)
{
    DFGAbstractValue_fastForwardFromTo(v, g, v->effectEpoch, to);
    v->effectEpoch = to;
}

void DFGAbstractValue_observeTransitions(DFGAbstractValue *v, DFGGraph *g, const DFGTransition *transitions, uint32_t count)
{
    if (v->type & SpecCell) {
        DFGStructureAbstractValue_observeTransitions(&v->structure, g, transitions, count);
        ArrayModes arrived = 0;
        for (uint32_t i = count; i--;) {
            if (v->arrayModes & arrayModesFromStructure(transitions[i].previous))
                arrived |= arrayModesFromStructure(transitions[i].next);
        }
        v->arrayModes |= arrived;
    }
    DFGAbstractValue_checkConsistency(v);
}
void DFGAbstractValue_observeTransition(DFGAbstractValue *v, DFGGraph *g, Structure *from, Structure *to)
{
    DFGAbstractValue_observeTransitions(v, g, &(DFGTransition){ from, to }, 1);
}

void DFGAbstractValue_setConstant(DFGAbstractValue *v, DFGGraph *g, const DFGFrozenValue *constant, DFGStructureClobberState state)
{
    if (JSValue_isCell(constant->value)) {
        if (DFGGraph_tryWatch(g, constant->structure)) {
            v->structure = DFGStructureAbstractValue_of(DFGGraph_registerStructure(g, constant->structure));
            v->arrayModes = arrayModesFromStructure(constant->structure);
            if (state == DFG_StructuresAreClobbered) {
                v->arrayModes = ALL_ARRAY_MODES;
                DFGStructureAbstractValue_clobber(&v->structure, g);
            }
        } else {
            DFGStructureAbstractValue_makeTop(&v->structure);
            v->arrayModes = ALL_ARRAY_MODES;
        }
    } else {
        DFGStructureAbstractValue_clear(&v->structure);
        v->arrayModes = 0;
    }
    v->type = speculationFromValue(constant->value);
    v->value = constant->value;
    DFGAbstractValue_checkConsistency(v);
    DFGAbstractValue_assertIsRegistered(v, g);
}
void DFGAbstractValue_setStructure(DFGAbstractValue *v, DFGGraph *g, Structure *structure)
{
    v->structure = DFGStructureAbstractValue_of(DFGGraph_registerStructure(g, structure));
    v->arrayModes = arrayModesFromStructure(structure);
    v->type = speculationFromStructure(structure);
    v->value = ValueEmpty;
    DFGAbstractValue_assertIsRegistered(v, g);
}
void DFGAbstractValue_setStructures(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set)
{
    v->structure = DFGStructureAbstractValue_fromSet(g, set);
    v->arrayModes = StructureSet_arrayModesFromStructures(set);
    v->type = StructureSet_speculationFromStructures(set);
    v->value = ValueEmpty;
    DFGAbstractValue_assertIsRegistered(v, g);
}
/// All texts have one structure, all symbols too.
void DFGAbstractValue_setType(DFGAbstractValue *v, DFGGraph *g, SpeculatedType type)
{
    SpeculatedType cellType = type & SpecCell;
    if (!cellType) {
        DFGAbstractValue_setNonCellType(v, type);
        return;
    }
    if (isStringSpeculation(cellType))
        v->structure = DFGStructureAbstractValue_of(DFGGraph_stringStructure(g));
    else if (isSymbolSpeculation(cellType))
        v->structure = DFGStructureAbstractValue_of(DFGGraph_symbolStructure(g));
    else
        DFGStructureAbstractValue_makeTop(&v->structure);
    v->arrayModes = ALL_ARRAY_MODES;
    v->type = type;
    v->value = ValueEmpty;
}
void DFGAbstractValue_setNonCellType(DFGAbstractValue *v, SpeculatedType type)
{
    if (type & SpecCell)
        abort();
    DFGAbstractValue_clear(v);
    v->type = type;
}

static void replaceKinds(DFGAbstractValue *v, SpeculatedType what, SpeculatedType by)
{
    if (v->type & what)
        v->type = (v->type & ~what) | by;
}
static void requireRepresentation(const DFGAbstractValue *v, const DFGNode *node, bool holds, const char *representation)
{
    if (holds)
        return;
    char kinds[dumpSpeculation_maximumLength];
    dumpSpeculation(v->type, kinds, sizeof kinds);
    fprintf(stderr, "DFGAbstractValue: %s of node D@%u cannot be %s\n", kinds, node ? node->index : 0, representation);
    abort();
}
void DFGAbstractValue_fixTypeForRepresentation(DFGAbstractValue *v, DFGGraph *g, DFGNodeFlags representation, const DFGNode *node)
{
    (void)g;
    if (representation == NodeResultDouble) {
        if (v->value != ValueEmpty) {
            requireRepresentation(v, node, JSValue_isNumber(v->value), "a double");
            if (JSValue_isInt32(v->value))
                v->value = JSValue_fromDouble(JSValue_asInt32(v->value));
        }
        replaceKinds(v, SpecIntAnyFormat, SpecAnyIntAsDouble);
        requireRepresentation(v, node, DFGAbstractValue_isType(v, SpecFullDouble), "a double");
    } else if (representation == NodeResultInt52) {
        replaceKinds(v, SpecAnyIntAsDouble, SpecInt52Any);
        replaceKinds(v, SpecNonIntAsDouble, SpecInt52Any);
        replaceKinds(v, SpecInt32Only, SpecInt32AsInt52);
        requireRepresentation(v, node, DFGAbstractValue_isType(v, SpecInt52Any), "an Int52");
        if (v->value != ValueEmpty) {
            requireRepresentation(v, node, JSValue_isAnyInt(v->value), "an Int52");
            v->type = int52AwareSpeculationFromValue(v->value);
        }
    } else {
        if ((v->type & SpecInt32AsInt52) && v->value != ValueEmpty && JSValue_isDouble(v->value) && int52AwareSpeculationFromValue(v->value) == SpecInt32AsInt52)
            v->value = JSValue_fromInt32((int32_t)JSValue_asAnyInt(v->value));
        replaceKinds(v, SpecInt32AsInt52, SpecInt32Only);
        replaceKinds(v, SpecNonInt32AsInt52, SpecAnyIntAsDouble);
        requireRepresentation(v, node, DFGAbstractValue_isType(v, SpecBytecodeTop), "a value");
    }
    DFGAbstractValue_checkConsistency(v);
}

bool DFGAbstractValue_merge(DFGAbstractValue *v, DFGGraph *g, const DFGAbstractValue *other)
{
    if (DFGAbstractValue_isClear(other))
        return false;
    if (DFGAbstractValue_isClear(v)) {
        *v = *other;
        return true;
    }
    bool changed = mergeSpeculation(&v->type, other->type);
    changed |= mergeArrayModes(&v->arrayModes, other->arrayModes);
    changed |= DFGStructureAbstractValue_merge(&v->structure, g, &other->structure);
    if (v->value != other->value) {
        changed |= v->value != ValueEmpty;
        v->value = ValueEmpty;
    }
    DFGAbstractValue_checkConsistency(v);
    return changed;
}
void DFGAbstractValue_mergeType(DFGAbstractValue *v, SpeculatedType type)
{
    v->type |= type;
    if (type & SpecCell) {
        DFGStructureAbstractValue_makeTop(&v->structure);
        v->arrayModes = ALL_ARRAY_MODES;
    }
    v->value = ValueEmpty;
    DFGAbstractValue_checkConsistency(v);
}

bool DFGAbstractValue_mergeOSREntryValue(DFGAbstractValue *v, DFGGraph *g, JSValue value, DFGVariableAccessData *variable, const DFGNode *node)
{
    DFGFlushFormat format = DFGVariableAccessData_flushFormat(variable);
    if (format == FlushedDouble && JSValue_isInt32(value))
        value = JSValue_fromDouble(JSValue_asInt32(value));
    SpeculatedType incoming = DFG_resultFor(format) == NodeResultInt52 ? int52AwareSpeculationFromValue(value) : speculationFromValue(value);
    if (incoming & ~DFG_typeFilterForFlushFormat(format))
        return false;

    const DFGAbstractValue before = *v;
    if (DFGAbstractValue_isClear(v)) {
        const DFGFrozenValue *frozen = DFGGraph_freeze(g, value);
        DFGStructureAbstractValue_clear(&v->structure);
        v->arrayModes = 0;
        if (value != ValueEmpty && JSValue_isCell(value)) {
            v->structure = DFGStructureAbstractValue_of(DFGGraph_registerStructure(g, frozen->structure));
            v->arrayModes = arrayModesFromStructure(frozen->structure);
        }
        v->type = speculationFromValue(value);
        v->value = value;
    } else {
        v->type |= speculationFromValue(value);
        if (value != ValueEmpty && JSValue_isCell(value)) {
            Structure *structure = DFGGraph_registerStructure(g, JSCell_structure(JSValue_asCell(value)));
            v->arrayModes |= arrayModesFromStructure(structure);
            DFGStructureAbstractValue_add(&v->structure, g, structure);
        }
        if (v->value != value)
            v->value = ValueEmpty;
    }
    DFGAbstractValue_assertIsRegistered(v, g);
    DFGAbstractValue_fixTypeForRepresentation(v, g, DFG_resultFor(format), node);
    return !DFGAbstractValue_equals(&before, v);
}

/// A value can say less than the kinds that are left: a rope is any text, and an atom once somebody has read it. Then the value goes and the kinds stay.
static void filterValueByType(DFGAbstractValue *v)
{
    if (v->value != ValueEmpty && !validateTypeAcceptingBoxedInt52(v, v->value))
        v->value = ValueEmpty;
}
/// Only of plain lists is it known that their mode is one of a list. The other way round it is not: the list that a regular expression gives and Array.prototype are ObjectOther and have modes of lists.
static void filterArrayModesByType(DFGAbstractValue *v)
{
    if (!(v->type & SpecCell))
        v->arrayModes = 0;
    else if (DFGAbstractValue_isType(v, SpecArray))
        v->arrayModes &= ALL_ARRAY_ARRAY_MODES;
}
static DFGFiltrationResult normalizeClarity(DFGAbstractValue *v)
{
    if (v->type == SpecNone || (DFGAbstractValue_isType(v, SpecCell) && (!v->arrayModes || DFGStructureAbstractValue_isClear(&v->structure)))) {
        DFGAbstractValue_clear(v);
        return DFG_Contradiction;
    }
    DFGAbstractValue_checkConsistency(v);
    return DFG_FiltrationOK;
}
/// The kinds are smaller now: what the three other fields say has to follow.
static DFGFiltrationResult filterByNewType(DFGAbstractValue *v, DFGGraph *g)
{
    DFGStructureAbstractValue_filterType(&v->structure, g, v->type);
    filterArrayModesByType(v);
    filterValueByType(v);
    return normalizeClarity(v);
}

DFGFiltrationResult DFGAbstractValue_filterStructures(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set, SpeculatedType admitted)
{
    if (admitted & SpecCell)
        abort();
    if (DFGAbstractValue_isClear(v))
        return DFG_FiltrationOK;
    v->type &= StructureSet_speculationFromStructures(set) | admitted;
    v->arrayModes &= StructureSet_arrayModesFromStructures(set);
    DFGStructureAbstractValue_filterSet(&v->structure, g, set);
    DFGFiltrationResult result = filterByNewType(v, g);
    DFGAbstractValue_assertIsRegistered(v, g);
    return result;
}
DFGFiltrationResult DFGAbstractValue_changeStructure(DFGAbstractValue *v, DFGGraph *g, const StructureSet *set)
{
    if (DFGAbstractValue_isClear(v))
        return DFG_FiltrationOK;
    v->type &= StructureSet_speculationFromStructures(set);
    v->arrayModes = StructureSet_arrayModesFromStructures(set);
    v->structure = DFGStructureAbstractValue_fromSet(g, set);
    filterValueByType(v);
    DFGFiltrationResult result = normalizeClarity(v);
    DFGAbstractValue_assertIsRegistered(v, g);
    return result;
}
DFGFiltrationResult DFGAbstractValue_filterArrayModes(DFGAbstractValue *v, DFGGraph *g, ArrayModes modes, SpeculatedType admitted)
{
    (void)g;
    if (!modes || (admitted & SpecCell))
        abort();
    if (DFGAbstractValue_isClear(v))
        return DFG_FiltrationOK;
    v->type &= SpecCell | admitted;
    v->arrayModes &= modes;
    return normalizeClarity(v);
}
DFGFiltrationResult DFGAbstractValue_filterType(DFGAbstractValue *v, DFGGraph *g, SpeculatedType type)
{
    if (DFGAbstractValue_isType(v, type))
        return DFG_FiltrationOK;
    v->type &= type;
    return filterByNewType(v, g);
}
DFGFiltrationResult DFGAbstractValue_fastForwardToAndFilterUnproven(DFGAbstractValue *v, DFGGraph *g, DFGAbstractValueClobberEpoch to, SpeculatedType type)
{
    DFGAbstractValue_fastForwardTo(v, g, to);
    if (DFGAbstractValue_isClear(v))
        return DFG_FiltrationOK;
    v->type &= type;
    return filterByNewType(v, g);
}
DFGFiltrationResult DFGAbstractValue_filterClassInfo(DFGAbstractValue *v, DFGGraph *g, const ClassInfo *classInfo)
{
    if (DFGAbstractValue_isClear(v))
        return DFG_FiltrationOK;
    v->type &= speculationFromClassInfoInheritance(classInfo);
    DFGStructureAbstractValue_filterClassInfo(&v->structure, g, classInfo);
    return filterByNewType(v, g);
}
DFGFiltrationResult DFGAbstractValue_filterByValue(DFGAbstractValue *v, DFGGraph *g, const DFGFrozenValue *constant)
{
    DFGFiltrationResult result = DFGAbstractValue_filterType(v, g, speculationFromValue(constant->value));
    if (v->type) {
        v->value = constant->value;
        filterValueByType(v);
    }
    DFGAbstractValue_checkConsistency(v);
    return result;
}
DFGFiltrationResult DFGAbstractValue_filter(DFGAbstractValue *v, DFGGraph *g, const DFGAbstractValue *other)
{
    v->type &= other->type;
    DFGStructureAbstractValue_filter(&v->structure, g, &other->structure);
    v->arrayModes &= other->arrayModes;
    if (filterByNewType(v, g) == DFG_Contradiction)
        return DFG_Contradiction;
    if (v->value == other->value || other->value == ValueEmpty)
        return DFG_FiltrationOK;
    if (v->value == ValueEmpty) {
        v->value = other->value;
        filterValueByType(v);
        return DFG_FiltrationOK;
    }
    DFGAbstractValue_clear(v);
    return DFG_Contradiction;
}

bool DFGAbstractValue_contains(const DFGAbstractValue *v, const Structure *structure)
{
    return DFGAbstractValue_couldBeType(v, speculationFromStructure((Structure *)(uintptr_t)structure)) && (v->arrayModes & arrayModesFromStructure(structure)) && DFGStructureAbstractValue_contains(&v->structure, structure);
}
bool DFGAbstractValue_validateOSREntryValue(const DFGAbstractValue *v, JSValue value, DFGFlushFormat format)
{
    if (DFGAbstractValue_isBytecodeTop(v))
        return true;
    if (format == FlushedDouble && JSValue_isInt32(value))
        value = JSValue_fromDouble(JSValue_asInt32(value));
    if (format == FlushedInt52) {
        if (!DFGAbstractValue_isInt52Any(v) || !validateTypeAcceptingBoxedInt52(v, value))
            return false;
        if (v->value != ValueEmpty && JSValue_asAnyInt(v->value) != JSValue_asAnyInt(value))
            return false;
    } else {
        if (v->value != ValueEmpty && v->value != value)
            return false;
        if (!validateSpeculation(v->type, value))
            return false;
    }
    if (!JSValue_isCell(value))
        return true;
    const Structure *structure = JSCell_structure(JSValue_asCell(value));
    return DFGStructureAbstractValue_contains(&v->structure, structure) && (v->arrayModes & arrayModesFromStructure(structure));
}

#ifdef LOKMA_JIT_TESTS
void dumpArrayModes(ArrayModes modes, PrintStream *out)
{
    static const struct { ArrayModes mode; const char *name; } names[] = {
        { UINT32_C(1) << NoIndexingShape, "NonArray" }, { UINT32_C(1) << Int32Shape, "NonArrayWithInt32" }, { UINT32_C(1) << DoubleShape, "NonArrayWithDouble" },
        { UINT32_C(1) << ContiguousShape, "NonArrayWithContiguous" }, { UINT32_C(1) << ArrayStorageShape, "NonArrayWithArrayStorage" }, { UINT32_C(1) << SlowPutArrayStorageShape, "NonArrayWithSlowPutArrayStorage" },
        { UINT32_C(1) << IsArray, "ArrayClass" }, { UINT32_C(1) << (IsArray | UndecidedShape), "ArrayWithUndecided" }, { UINT32_C(1) << (IsArray | Int32Shape), "ArrayWithInt32" },
        { UINT32_C(1) << (IsArray | DoubleShape), "ArrayWithDouble" }, { UINT32_C(1) << (IsArray | ContiguousShape), "ArrayWithContiguous" },
        { UINT32_C(1) << (IsArray | ArrayStorageShape), "ArrayWithArrayStorage" }, { UINT32_C(1) << (IsArray | SlowPutArrayStorageShape), "ArrayWithSlowPutArrayStorage" },
        { CopyOnWriteArrayWithInt32ArrayMode, "CopyOnWriteArrayWithInt32" }, { CopyOnWriteArrayWithDoubleArrayMode, "CopyOnWriteArrayWithDouble" },
        { CopyOnWriteArrayWithContiguousArrayMode, "CopyOnWriteArrayWithContiguous" }, { Int8ArrayMode, "Int8ArrayMode" }, { Int16ArrayMode, "Int16ArrayMode" }, { Int32ArrayMode, "Int32ArrayMode" },
        { Uint8ArrayMode, "Uint8ArrayMode" }, { Uint8ClampedArrayMode, "Uint8ClampedArrayMode" }, { Uint16ArrayMode, "Uint16ArrayMode" }, { Uint32ArrayMode, "Uint32ArrayMode" },
        { Float16ArrayMode, "Float16ArrayMode" }, { Float32ArrayMode, "Float32ArrayMode" }, { Float64ArrayMode, "Float64ArrayMode" }, { BigInt64ArrayMode, "BigInt64ArrayMode" },
        { BigUint64ArrayMode, "BigUint64ArrayMode" },
    };
    if (!modes || modes == ALL_ARRAY_MODES) {
        PrintStream_printf(out, modes ? "TOP" : "<empty>");
        return;
    }
    const char *between = "";
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (modes & names[i].mode) {
            PrintStream_printf(out, "%s%s", between, names[i].name);
            between = "|";
        }
    }
}
#endif
#ifdef LOKMA_JIT_TESTS
void DFGAbstractValue_dump(const DFGAbstractValue *v, PrintStream *out)
{
    char kinds[dumpSpeculation_maximumLength];
    dumpSpeculation(v->type, kinds, sizeof kinds);
    PrintStream_printf(out, "(%s", kinds);
    if (v->type & SpecCell) {
        PrintStream_printf(out, ", ");
        dumpArrayModes(v->arrayModes, out);
        PrintStream_printf(out, ", ");
        DFGStructureAbstractValue_dump(&v->structure, out);
    }
    if (v->value != ValueEmpty)
        PrintStream_printf(out, ", 0x%llx", (unsigned long long)v->value);
    PrintStream_printf(out, ", %u:%s)", DFGAbstractValueClobberEpoch_clobberEpoch(v->effectEpoch),
        DFGAbstractValueClobberEpoch_structureClobberState(v->effectEpoch) == DFG_StructuresAreWatched ? "StructuresAreWatched" : "StructuresAreClobbered");
}
#endif

SpeculatedType speculationFromClassInfoInheritance(const ClassInfo *classInfo)
{
    for (const ClassInfo *c = classInfo; c; c = c->parentClass) {
        SpeculatedType result = SpecNone;
        for (uint32_t type = c->inheritsJSTypeRange[0]; type <= c->inheritsJSTypeRange[1]; type++)
            result |= speculationFromStructure(&(Structure){ .typeInfoBlob = type << 8 });
        if (result)
            return result;
    }
    return SpecCell;
}
