/// The slow ways of elements by a value, after llint/LLIntSlowPaths.cpp (two-clause BSD).
#include "../runtime/ElementsForCode.h"

#define METADATA(name, Type) ((Type *)LLInt_metadata(codeBlock->metadata, op_##name, (uint32_t)bytecode.metadataID, sizeof(Type), _Alignof(Type)))
static JSObject *asObject(JSValue v) { return (JSObject *)(void *)JSValue_asCell(v); }

SLOW_PATH(llint_slow_path_get_by_val)
{
    BEGIN();
    RETURN_PROFILED(3, getByVal(globalObject, OPERAND(1), OPERAND(2), METADATA(get_by_val, ArrayProfile)));
}
SLOW_PATH(llint_slow_path_put_by_val)
{
    BEGIN();
    putByVal(globalObject, OPERAND(0), OPERAND(1), OPERAND(2), bytecode.operands[3], METADATA(put_by_val, ArrayProfile));
    CHECK_EXCEPTION();
    END();
}
SLOW_PATH(llint_slow_path_put_by_val_direct)
{
    BEGIN();
    directPutByVal(globalObject, asObject(OPERAND(0)), OPERAND(1), OPERAND(2), bytecode.operands[3]);
    CHECK_EXCEPTION();
    END();
}
SLOW_PATH(llint_slow_path_del_by_val)
{
    BEGIN();
    RETURN_BOOLEAN(deleteByVal(globalObject, OPERAND(1), OPERAND(2), bytecode.operands[3]));
}
SLOW_PATH(llint_slow_path_in_by_val)
{
    BEGIN();
    RETURN_BOOLEAN(opInByVal(globalObject, OPERAND(1), OPERAND(2), METADATA(in_by_val, ArrayProfile)));
}
#define PUT_ACCESSOR(name, getter, setter, present) \
    SLOW_PATH(name) \
    { \
        BEGIN(); \
        JSAtom key = JSValue_toPropertyKey(globalObject, OPERAND(1)); \
        CHECK_EXCEPTION(); \
        JSObject_putAccessor(globalObject, OPERAND(0), key, (uint32_t)bytecode.operands[2], getter, setter, present); \
        JS_FreeAtom(globalObject, key); \
        CHECK_EXCEPTION(); \
        END(); \
    }
PUT_ACCESSOR(llint_slow_path_put_getter_by_val, OPERAND(3), ValueUndefined, Descriptor_hasGet)
PUT_ACCESSOR(llint_slow_path_put_setter_by_val, ValueUndefined, OPERAND(3), Descriptor_hasSet)
#undef PUT_ACCESSOR
