#include <assert.h>
#include <math.h>
#include "../../../jsc/doors/lists.h"

uintptr_t structureIDBase;

typedef struct {
    JSObject object;
    uint32_t length;
    JSValue items[5];
} ReadFixture;

uint32_t js_elements_length(const JSObject *object)
{
    return ((const ReadFixture *)object)->length;
}

JSValue js_element_get(const JSObject *object, uint32_t index)
{
    const ReadFixture *fixture = (const ReadFixture *)object;
    assert(index < fixture->length);
    return fixture->items[index];
}

int main(void)
{
    Structure structure = { 0 };
    structureIDBase = (uintptr_t)&structure - StructureID_encode(&structure);
    JSValue one = JSValue_fromInt32(1);
    JSValue minusOne = JSValue_fromInt32(-1);
    JSValue nan = JSValue_fromDouble(NAN);
    ReadFixture fixture = {
        .object.cell = { .structureID = StructureID_encode(&structure), .type = ArrayType, .indexingTypeAndMisc = IsArray | Int32Shape },
        .length = 3,
        .items = { one, JSValue_fromInt32(0), one }
    };
    JSValue list = JSValue_fromCell(&fixture.object);
    JSValue args[] = { one, ValueUndefined };
    assert(js_try_array_read(ArrayReadAt, list, 0, NULL) == one);
    assert(js_try_array_read(ArrayReadLastIndexOf, list, 1, args) == JSValue_fromInt32(2));
    assert(js_try_array_read(ArrayReadLastIndexOf, list, 2, args) == JSValue_fromInt32(0));
    args[1] = JSValue_fromInt32(INT32_MIN);
    assert(js_try_array_read(ArrayReadIndexOf, list, 2, args) == JSValue_fromInt32(0));
    assert(js_try_array_read(ArrayReadLastIndexOf, list, 2, args) == minusOne);
    args[1] = JSValue_fromInt32(INT32_MAX);
    assert(js_try_array_read(ArrayReadIndexOf, list, 2, args) == minusOne);
    assert(js_try_array_read(ArrayReadLastIndexOf, list, 2, args) == JSValue_fromInt32(2));
    args[1] = list;
    assert(js_try_array_read(ArrayReadIncludes, list, 2, args) == ValueEmpty);
    fixture.object.cell.indexingTypeAndMisc = IsArray | DoubleShape;
    fixture.items[0] = JSValue_fromDouble(-0.0);
    fixture.items[1] = JSValue_fromDouble(1.0);
    fixture.items[2] = JSValue_fromDouble(2.5);
    assert(js_try_array_read(ArrayReadAt, list, 1, &minusOne) == fixture.items[2]);
    assert(js_try_array_read(ArrayReadIndexOf, list, 1, &one) == one);
    JSValue zero = JSValue_fromInt32(0);
    assert(js_try_array_read(ArrayReadIndexOf, list, 1, &zero) == zero);
    fixture.object.cell.indexingTypeAndMisc = IsArray | ContiguousShape;
    fixture.items[1] = nan;
    assert(js_try_array_read(ArrayReadIncludes, list, 1, &nan) == ValueTrue);
    assert(js_try_array_read(ArrayReadIndexOf, list, 1, &nan) == minusOne);
    fixture.items[1] = ValueEmpty;
    assert(js_try_array_read(ArrayReadIncludes, list, 0, NULL) == ValueEmpty);
    assert(js_try_array_read(ArrayReadAt, list, 1, &one) == ValueEmpty);
    fixture.items[1] = ValueUndefined;
    assert(js_try_array_read(ArrayReadIncludes, list, 0, NULL) == ValueTrue);
    structure.outOfLineTypeFlags = InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero >> numberOfInlineBits;
    assert(js_try_array_read(ArrayReadAt, list, 0, NULL) == ValueEmpty);
    structure.outOfLineTypeFlags = 0;
    fixture.object.cell.indexingTypeAndMisc = IsArray | ArrayStorageShape;
    assert(js_try_array_read(ArrayReadAt, list, 0, NULL) == ValueEmpty);
    assert(js_try_array_read(ArrayReadAt, ValueNull, 0, NULL) == ValueEmpty);
}
