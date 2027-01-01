#include "../../../jsc/runtime/JSCJSValue.h"
#include "../../../jsc/borders/doors.h"
#include <assert.h>
#include <math.h>

#ifdef LOKMA_CORE
#include "JSCell.h"
#include <stdlib.h>

uintptr_t structureIDBase;

void JSModuleRecord_visitChildren(JSCell *cell, SlotVisitor *visitor) { abort(); }
void AbstractModuleRecord_visitChildren(JSCell *cell, SlotVisitor *visitor) { abort(); }
void JSObject_visitChildren(JSCell *cell, SlotVisitor *visitor) { abort(); }
void JSModuleRecord_destroy(VM *vm, JSCell *cell) { abort(); }
void AbstractModuleRecord_destroy(VM *vm, JSCell *cell) { abort(); }
size_t JSCell_estimatedSize(JSCell *cell) { abort(); }
#endif

static void check(JSValue value, int tag)
{
    assert(JSValue_tag(value) == tag);
    if (!JSValue_isCell(value)) {
        assert(JS_VALUE_GET_TAG(value) == tag);
        assert(JS_VALUE_GET_NORM_TAG(value) == tag);
    }
    assert(js_is_string(value) == (tag == JS_TAG_STRING || tag == JS_TAG_STRING_ROPE));
    assert(js_is_symbol(value) == (tag == JS_TAG_SYMBOL));
    assert(js_is_big_int(value) == (tag == JS_TAG_BIG_INT || tag == JS_TAG_SHORT_BIG_INT));
    assert(js_is_object(value) == (tag == JS_TAG_OBJECT));
    assert(js_is_exception(value) == (tag == JS_TAG_EXCEPTION));
    assert(js_is_uninitialized(value) == (tag == JS_TAG_UNINITIALIZED));
}

static void checkCells(void)
{
#ifdef LOKMA_CORE
    _Alignas(16) JSCell cells[2];
    const struct {
        JSType type;
        const ClassInfo *info;
        int tag;
    } cases[] = {
        { StringType, 0, JS_TAG_STRING },
        { SymbolType, 0, JS_TAG_SYMBOL },
        { HeapBigIntType, 0, JS_TAG_BIG_INT },
        { JSModuleRecord_typeInfo.type, &JSModuleRecord_info, JS_TAG_MODULE },
        { JSObject_typeInfo.type, &JSObject_info, JS_TAG_OBJECT },
        { UnlinkedFunctionExecutableType, 0, JS_TAG_FUNCTION_BYTECODE },
        { FunctionExecutableType, 0, JS_TAG_FUNCTION_BYTECODE },
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            Structure structure = {
                .classInfo = cases[i].info,
                .typeInfoBlob = TypeInfoBlob_make(0, cases[i].type, 0),
            };
            structureIDBase = (uintptr_t)&structure - StructureID_encode(&structure);
            JSCell_initialize(&cells[j], &structure);
            assert(JSCell_classInfo(&cells[j]) == cases[i].info);
            JSValue value = JSValue_fromCell(&cells[j]);
            assert(JS_VALUE_GET_PTR(value) == &cells[j]);
            check(value, cases[i].tag);
            if (cases[i].info) {
                cells[j].structureID = StructureID_nuke(cells[j].structureID);
                check(value, cases[i].tag);
            }
        }
    }
    assert(JSModuleRecord_info.parentClass == &AbstractModuleRecord_info);
    assert(AbstractModuleRecord_info.parentClass == &JSObject_info);
    for (unsigned type = CellType; type < ObjectType; ++type) {
        if (type == StringType || type == SymbolType || type == HeapBigIntType ||
            type == FunctionExecutableType || type == UnlinkedFunctionExecutableType)
            continue;
        cells[0] = (JSCell){ .type = type };
        check(JSValue_fromCell(cells), JSValue_InternalCellTag);
    }
    for (unsigned type = ObjectType + 1; type <= MaxJSType; ++type) {
        cells[0] = (JSCell){ .type = type };
        check(JSValue_fromCell(cells), JS_TAG_OBJECT);
    }
#else
    _Alignas(16) uint8_t allocation[32] = { 0 };
    const int tags[] = { JS_TAG_OBJECT, JS_TAG_MODULE, JS_TAG_FUNCTION_BYTECODE, JS_TAG_STRING,
        JS_TAG_STRING_ROPE, JS_TAG_SYMBOL, JS_TAG_BIG_INT };
    for (unsigned i = 0; i < sizeof tags / sizeof *tags; ++i) {
        allocation[16 + JS_CELL_KIND_AT] = -1 - tags[i];
        check(JS_MKPTR(tags[i], allocation + 16), tags[i]);
    }
#endif
}

static void checkPayloads(void)
{
    const int32_t edges[] = { INT32_MIN, -1, 0, 1, INT32_MAX };
    for (unsigned i = 0; i < sizeof edges / sizeof *edges; ++i) {
        int32_t n = edges[i];
        JSValue integer = JSValue_fromInt32(n);
        check(integer, JS_TAG_INT);
        assert(JS_VALUE_GET_INT(integer) == n);
        JSValue small = JSValue_fromShortBigInt(n);
        check(small, JS_TAG_SHORT_BIG_INT);
        assert(JS_VALUE_GET_SHORT_BIG_INT(small) == n);
        JSValue offset = JS_NewCatchOffset(NULL, n);
        check(offset, JS_TAG_CATCH_OFFSET);
        assert(offset == JSValue_fromCatchOffset((uint32_t)n));
        assert(JS_VALUE_GET_PAYLOAD(offset) == n);
        JSValue index = JSValue_fromIterationIndex((uint32_t)n);
        check(index, JS_TAG_UNINITIALIZED);
        assert(JS_VALUE_GET_PAYLOAD(index) == n);
        assert(!JSValue_isCell(small) && !JSValue_isCell(offset) && !JSValue_isCell(index));
    }
}

static void checkDouble(uint64_t bits)
{
    double input;
    memcpy(&input, &bits, sizeof input);
    JSValue value = JS_NewFloat64(NULL, input);
    assert(JSValue_tag(value) == JS_TAG_FLOAT64);
    double output = JS_VALUE_GET_FLOAT64(value);
    uint64_t result;
    memcpy(&result, &output, sizeof result);
    assert(result == (isnan(input) && bits != UINT64_C(0xfff8000000000000) ? PNaN_BITS : bits));
}

int main(void)
{
    check(JS_UNINITIALIZED, JS_TAG_UNINITIALIZED);
    check(ValueDeleted, JS_TAG_UNINITIALIZED);
    check(JS_NULL, JS_TAG_NULL);
    check(JS_UNDEFINED, JS_TAG_UNDEFINED);
    check(JS_EXCEPTION, JS_TAG_EXCEPTION);
    check(JS_FALSE, JS_TAG_BOOL);
    check(JS_TRUE, JS_TAG_BOOL);
    check(JS_NAN, JS_TAG_FLOAT64);
    checkCells();
    checkPayloads();
    const uint64_t bits[] = { 0, 1, UINT64_C(0x8000000000000000), UINT64_C(0x7fefffffffffffff),
        UINT64_C(0x7ff0000000000000), UINT64_C(0xfff0000000000000), UINT64_C(0x7ff0000000000001),
        UINT64_C(0xfff8000000000000), UINT64_C(0xfffc000000000000), UINT64_C(0xfffe000000000000), UINT64_MAX };
    for (unsigned i = 0; i < sizeof bits / sizeof *bits; ++i)
        checkDouble(bits[i]);
    uint64_t state = 1;
    for (uint64_t i = 0; i < (UINT64_C(1) << 32); ++i) {
        state = state * UINT64_C(6364136223846793005) + 1;
        checkDouble(state);
    }
}
