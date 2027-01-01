/// The slow ways of jumps, tables and `throw`, after llint/LLIntSlowPaths.cpp (two-clause BSD).
#include "StringJumpTable.h"
#include "../runtime/CommonSlowPaths.h"

SLOW_PATH(llint_slow_path_jtrue) { BEGIN(); JSValue value = OPERAND(0); BRANCH(JSValue_toBoolean(globalObject, value)); }
SLOW_PATH(llint_slow_path_jfalse) { BEGIN(); JSValue value = OPERAND(0); BRANCH(!JSValue_toBoolean(globalObject, value)); }

/// JUMP_TO. Both distances may be 0: 0 in `branchOffsets` is the default of the table.
#define JUMP_TO(offset) do { pc += (offset); END(); } while (0)
static int32_t offsetForValue(const UnlinkedSimpleJumpTable *table, int32_t value)
{
    int32_t offset = 0;
    if (!table->isList) {
        uint32_t index = (uint32_t)value - (uint32_t)table->min;
        if (index < table->size)
            offset = table->branchOffsets[index];
    } else {
        for (uint32_t i = 0; i < table->size; i += 2) {
            if (table->branchOffsets[i] == value) {
                offset = table->branchOffsets[i + 1];
                break;
            }
        }
    }
    return offset ? offset : table->defaultOffset;
}
SLOW_PATH(llint_slow_path_switch_imm)
{
    BEGIN();
    JSValue scrutinee = OPERAND(1);
    const UnlinkedSimpleJumpTable *table = &codeBlock->unlinkedCode->unlinkedSwitchJumpTables[bytecode.operands[0]];
    if (JSValue_isInt32(scrutinee))
        JUMP_TO(offsetForValue(table, JSValue_asInt32(scrutinee)));
    double value = JSValue_isDouble(scrutinee) ? JSValue_asDouble(scrutinee) : __builtin_nan("");
    if (value >= INT32_MIN && value <= INT32_MAX && value == (int32_t)value)
        JUMP_TO(offsetForValue(table, (int32_t)value));
    JUMP_TO(table->defaultOffset);
}
static const StringImpl *resolvedText(JSGlobalObject *globalObject, JSValue v) { return JSString_value(globalObject, (JSString *)JSValue_asCell(v)); }
SLOW_PATH(llint_slow_path_switch_char)
{
    BEGIN();
    const UnlinkedSimpleJumpTable *table = &codeBlock->unlinkedCode->unlinkedSwitchJumpTables[bytecode.operands[0]];
    const StringImpl *text = resolvedText(globalObject, OPERAND(1));
    CHECK_EXCEPTION();
    JUMP_TO(offsetForValue(table, text->hashAndFlags & StringImpl_flagIs8Bit ? *(const uint8_t *)text->data : *(const uint16_t *)text->data));
}
static uint32_t textLength(const JSString *s) { return s->fiber & isRopeInPointer ? ((const JSRopeString *)s)->length : ((const StringImpl *)s->fiber)->length; }
SLOW_PATH(llint_slow_path_switch_string)
{
    BEGIN();
    JSValue scrutinee = OPERAND(1);
    const UnlinkedStringJumpTable *table = &codeBlock->unlinkedCode->unlinkedStringSwitchJumpTables[bytecode.operands[0]];
    if (!JSValue_isCell(scrutinee) || JSValue_asCell(scrutinee)->type != StringType)
        JUMP_TO(table->defaultOffset);
    uint32_t length = textLength((const JSString *)JSValue_asCell(scrutinee));
    if (length < table->minLength || length > table->maxLength)
        JUMP_TO(table->defaultOffset);
    const StringImpl *text = resolvedText(globalObject, scrutinee);
    CHECK_EXCEPTION();
    const uint32_t found = UnlinkedStringJumpTable_find(table, text);
    if (found < table->size)
        JUMP_TO(table->offsetTable[found].branchOffset ? table->offsetTable[found].branchOffset : table->defaultOffset);
    JUMP_TO(table->defaultOffset);
}

SLOW_PATH(llint_slow_path_throw)
{
    BEGIN();
    VM_throwException(globalObject, OPERAND(0));
    THROW_IMPL();
}
