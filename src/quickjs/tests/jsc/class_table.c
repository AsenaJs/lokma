#include "ClassTable.h"
#include <assert.h>

#define CLASS(name, bytes, parent, text, type, flags, first, last, id, ...) \
    enum { expected_##name = (flags) }; \
    _Static_assert(!((flags) & (TypeInfoPerCellBit | ~0xffffffu)), #name); \
    _Static_assert((id) < JS_CLASS_INIT_COUNT, #name);
#define HEIR(id, ...) _Static_assert((id) > 0 && (id) < JS_CLASS_INIT_COUNT, #id);
#include "classes.def"

enum { classCount = 0
#define CLASS(...) + 1
#include "classes.def"
};
enum { heirCount = 0
#define HEIR(...) + 1
#include "classes.def"
};
_Static_assert(classCount == 101, "runtime classes");
_Static_assert(heirCount == 11, "quickjs-ng heirs");

#define EXPECT(name, bits) _Static_assert(expected_##name == (bits), #name)
#define NAMED (OverridesGetOwnPropertySlot | OverridesGetOwnSpecialPropertyNames | OverridesPut)
#define CALLABLE (ImplementsHasInstance | ImplementsDefaultHasInstance | OverridesGetCallData)
EXPECT(JSString, StructureIsImmortal | OverridesPut | OverridesGetOwnPropertySlot | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero);
EXPECT(GetterSetter, StructureIsImmortal);
EXPECT(CustomGetterSetter, StructureIsImmortal);
EXPECT(JSSentinel, StructureIsImmortal);
EXPECT(JSObject, 0);
EXPECT(JSFinalObject, 0);
EXPECT(JSArray, NAMED);
EXPECT(ErrorInstance, NAMED);
EXPECT(NumberObject, 0);
EXPECT(StringObject, OverridesGetOwnPropertySlot | OverridesGetOwnPropertyNames | OverridesPut | InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero);
EXPECT(BooleanObject, 0);
EXPECT(SymbolObject, 0);
EXPECT(DateInstance, 0);
EXPECT(RegExpObject, NAMED);
EXPECT(JSFunction, CALLABLE | NAMED);
EXPECT(JSBoundFunction, (CALLABLE | NAMED) & ~ImplementsDefaultHasInstance);
EXPECT(InternalFunction, CALLABLE);
EXPECT(NullSetterFunction, CALLABLE);
EXPECT(JSGlobalObject, NAMED);

int main(void)
{
    ClassInfo object = { .classID = JS_CLASS_OBJECT };
    ClassInfo child = { .parentClass = &object };
    ClassTableEntry entries[2] = { [JS_CLASS_OBJECT] = { .info = &object } };
    ClassTable table = { .entries = entries, .size = 2 };
    assert(!ClassTable_entry(&table, 0));
    assert(ClassTable_entry(&table, JS_CLASS_OBJECT)->info == &object);
    assert(!ClassTable_entry(&table, table.size));
    assert(!ClassTable_entry(&table, UINT32_MAX));
    assert(ClassInfo_isSubClassOf(&child, &object));
    assert(!ClassInfo_isSubClassOf(&object, &child));

    Structure structure = { .typeInfoBlob = TypeInfoBlob_make(0, JSFunctionType, (uint8_t)expected_JSFunction) };
    JSCell cell;
    JSCell_initialize(&cell, &structure);
    assert(cell.structureID == StructureID_encode(&structure));
    assert(cell.cellState == DefinitelyWhite);
    assert(JSCell_isObject(&cell) && !JSCell_isString(&cell));
    assert(cell.flags == (OverridesGetCallData | ImplementsDefaultHasInstance | OverridesGetOwnPropertySlot));
    assert(JSValue_asCell(JSValue_fromCell(&cell)) == &cell);
}
