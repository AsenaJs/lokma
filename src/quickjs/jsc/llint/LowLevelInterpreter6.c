/// Moves, jumps, tables, questions about kinds and conversions, after llint/LowLevelInterpreter.asm and LowLevelInterpreter64.asm (two-clause BSD).
#include "../runtime/CommonSlowPaths.h"
#ifndef LLINT_WIDTH
#define LLINT_FILE "LowLevelInterpreter6.c"

LLINT_INLINE const JSCell *LLInt_cell(EncodedJSValue v) { return (const JSCell *)(uintptr_t)v; }
/// branchOnToBoolean, for a value that is none of true, false, undefined and null. -1: the slow way.
LLINT_INLINE int LLInt_toBoolean(EncodedJSValue v, uint64_t numberTag, uint64_t mask)
{
    if (!(v & mask)) {
        const JSCell *cell = LLInt_cell(v);
        if (cell->type > LastValueCompareCellType)
            return cell->flags & MasqueradesAsUndefined ? -1 : 1;
        if (cell->type != StringType)
            return -1;
        uintptr_t fiber = ((const JSString *)(const void *)cell)->fiber;
        return (fiber & isRopeInPointer) || ((const StringImpl *)fiber)->length;
    }
    if (v >= numberTag)
        return (int32_t)v != 0;
    if (!(v & numberTag))
        return -1;
    double d = LLInt_asDouble(v);
    return d < 0 || d > 0;
}
/// `== null`: an `undefined` object counts in its own realm.
LLINT_INLINE bool LLInt_equalsNull(const CallFrame *cfr, EncodedJSValue v, uint64_t mask)
{
    if (v & mask)
        return JSValue_isUndefinedOrNull(v);
    if (__builtin_expect(!(LLInt_cell(v)->flags & MasqueradesAsUndefined), 1))
        return false;
    return JSCell_structure(LLInt_cell(v))->realm == cfr->codeBlock->globalObject;
}
enum { LLInt_plainObject, LLInt_notObject, LLInt_function, LLInt_askSlowly };
/// branchIfTypeofIsNotPlainObject
LLINT_INLINE int LLInt_typeofCell(const JSCell *cell)
{
    if (cell->type < ObjectType)
        return LLInt_notObject;
    if (cell->flags & MasqueradesAsUndefined)
        return LLInt_askSlowly;
    if (!(cell->flags & OverridesGetCallData))
        return LLInt_plainObject;
    return cell->type >= JSFunctionType && cell->type <= InternalFunctionType ? LLInt_function : LLInt_askSlowly;
}
#include "LLIntWidths.h"
#else

LLINT_OP(mov) { LLINT_RETURN(mov, 0, LLINT_VALUE(1)); }
LLINT_OP(get_scope) { LLINT_RETURN(get_scope, 0, (EncodedJSValue)(uintptr_t)((const JSCallee *)(uintptr_t)cfr->callee)->scopeChain); }
LLINT_OP(argument_count) { LLINT_RETURN(argument_count, 0, numberTag | (cfr->argumentCountIncludingThis - 1)); }
LLINT_OP(identity_with_profile) { LLINT_DISPATCH(identity_with_profile); }
LLINT_OP(unreachable) { LLINT_SLOW(unreachable, slow_path_unreachable); }
LLINT_OP(throw) { LLINT_SLOW(throw, llint_slow_path_throw); }
LLINT_OP(throw_static_error) { LLINT_SLOW(throw_static_error, slow_path_throw_static_error); }
LLINT_OP(check_tdz)
{
    if (__builtin_expect(LLINT_VALUE(0) == ValueEmpty, 0))
        LLINT_SLOW(check_tdz, slow_path_check_tdz);
    LLINT_DISPATCH(check_tdz);
}

LLINT_OP(jmp) { LLINT_JUMP_TARGET(0); }
#define LLINT_JUMP_IF(name, wanted) \
    LLINT_OP(name) \
    { \
        EncodedJSValue v = LLINT_VALUE(0); \
        int truth = v & ~UINT64_C(0xf) ? LLInt_toBoolean(v, numberTag, LLINT_NOT_CELL_MASK) : (int)(v & 1); \
        if (__builtin_expect(truth < 0, 0)) \
            LLINT_SLOW_JUMP(llint_slow_path_##name); \
        if (truth == wanted) \
            LLINT_JUMP_TARGET(1); \
        LLINT_DISPATCH(name); \
    }
LLINT_JUMP_IF(jtrue, 1)
LLINT_JUMP_IF(jfalse, 0)
#undef LLINT_JUMP_IF
LLINT_OP(not)
{
    EncodedJSValue v = LLINT_VALUE(1);
    int truth = v & ~UINT64_C(0xf) ? LLInt_toBoolean(v, numberTag, LLINT_NOT_CELL_MASK) : (int)(v & 1);
    if (__builtin_expect(truth < 0, 0))
        LLINT_SLOW(not, slow_path_not);
    LLINT_RETURN(not, 0, ValueFalse | !truth);
}

#define LLINT_JUMP_WHEN(name, condition) \
    LLINT_OP(name) \
    { \
        EncodedJSValue v = LLINT_VALUE(0); \
        if (condition) \
            LLINT_JUMP_TARGET(1); \
        LLINT_DISPATCH(name); \
    }
LLINT_JUMP_WHEN(jeq_null, LLInt_equalsNull(cfr, v, LLINT_NOT_CELL_MASK))
LLINT_JUMP_WHEN(jneq_null, !LLInt_equalsNull(cfr, v, LLINT_NOT_CELL_MASK))
LLINT_JUMP_WHEN(jundefined_or_null, JSValue_isUndefinedOrNull(v))
LLINT_JUMP_WHEN(jnundefined_or_null, !JSValue_isUndefinedOrNull(v))
#undef LLINT_JUMP_WHEN
LLINT_OP(jeq_ptr)
{
    if (LLINT_REGISTER(0) == LLINT_VALUE(1))
        LLINT_JUMP_TARGET(2);
    LLINT_DISPATCH(jeq_ptr);
}
LLINT_OP(jneq_ptr)
{
    if (LLINT_REGISTER(0) != LLINT_VALUE(1)) {
        LLINT_METADATA(jneq_ptr, OpJneqPtr_Metadata)->hasJumped = true;
        LLINT_JUMP_TARGET(2);
    }
    LLINT_DISPATCH(jneq_ptr);
}

/// dispatchIndirect: a distance out of a table, never 0.
#define LLINT_DISPATCH_INDIRECT(offset) do { PC += (uint64_t)(int64_t)(offset); LLINT_NEXT_INSTRUCTION(); } while (0)
#define LLINT_TABLE_JUMP(table, value) \
    do { \
        uint32_t llintIndex = (uint32_t)(value) - (uint32_t)(table)->min; \
        int32_t llintOffset = llintIndex < (table)->size ? (table)->branchOffsets[llintIndex] : 0; \
        LLINT_DISPATCH_INDIRECT(llintOffset ? llintOffset : (table)->defaultOffset); \
    } while (0)
LLINT_OP(switch_imm)
{
    EncodedJSValue v = LLINT_VALUE(1);
    const UnlinkedSimpleJumpTable *table = &cfr->codeBlock->unlinkedCode->unlinkedSwitchJumpTables[LLINT_GETU(0)];
    if (v >= numberTag) {
        if (__builtin_expect(table->isList, 0))
            LLINT_SLOW_JUMP(llint_slow_path_switch_imm);
        LLINT_TABLE_JUMP(table, v);
    }
    if (v & numberTag)
        LLINT_SLOW_JUMP(llint_slow_path_switch_imm);
    LLINT_DISPATCH_INDIRECT(table->defaultOffset);
}
LLINT_OP(switch_char)
{
    EncodedJSValue v = LLINT_VALUE(1);
    const UnlinkedSimpleJumpTable *table = &cfr->codeBlock->unlinkedCode->unlinkedSwitchJumpTables[LLINT_GETU(0)];
    if (!(v & LLINT_NOT_CELL_MASK) && LLInt_cell(v)->type == StringType) {
        uintptr_t fiber = ((const JSString *)(uintptr_t)v)->fiber;
        if (fiber & isRopeInPointer) {
            if (((const JSRopeString *)(uintptr_t)v)->length == 1)
                LLINT_SLOW_JUMP(llint_slow_path_switch_char);
        } else {
            const StringImpl *text = (const StringImpl *)fiber;
            if (text->length == 1) {
                if (__builtin_expect(table->isList, 0))
                    LLINT_SLOW_JUMP(llint_slow_path_switch_char);
                LLINT_TABLE_JUMP(table, text->hashAndFlags & StringImpl_flagIs8Bit ? *(const uint8_t *)text->data : *(const uint16_t *)text->data);
            }
        }
    }
    LLINT_DISPATCH_INDIRECT(table->defaultOffset);
}
LLINT_OP(switch_string) { LLINT_SLOW_JUMP(llint_slow_path_switch_string); }
#undef LLINT_TABLE_JUMP
#undef LLINT_DISPATCH_INDIRECT

LLINT_OP(to_this)
{
    EncodedJSValue v = LLINT_REGISTER(0);
    if (!(v & LLINT_NOT_CELL_MASK)) {
        const OpToThis_Metadata *metadata = LLINT_METADATA(to_this, OpToThis_Metadata);
        const JSCell *cell = LLInt_cell(v);
        if (cell->structureID == metadata->cachedStructureID)
            LLINT_DISPATCH(to_this);
        if (metadata->toThisStatus == ToThisConflicted && cell->type >= ObjectType && (uint8_t)(cell->type - FirstScopeType) > LastScopeType - FirstScopeType) {
            LLINT_PROFILE(2, v);
            LLINT_DISPATCH(to_this);
        }
    }
    LLINT_SLOW(to_this, slow_path_to_this);
}

#define LLINT_QUESTION(name, answer) \
    LLINT_OP(name) \
    { \
        EncodedJSValue v = LLINT_VALUE(1); \
        LLINT_RETURN(name, 0, ValueFalse | (answer)); \
    }
LLINT_QUESTION(eq_null, LLInt_equalsNull(cfr, v, LLINT_NOT_CELL_MASK))
LLINT_QUESTION(neq_null, !LLInt_equalsNull(cfr, v, LLINT_NOT_CELL_MASK))
LLINT_QUESTION(is_undefined_or_null, JSValue_isUndefinedOrNull(v))
LLINT_QUESTION(is_empty, v == ValueEmpty)
LLINT_QUESTION(is_boolean, (v & ~UINT64_C(1)) == ValueFalse)
LLINT_QUESTION(is_number, (v & numberTag) != 0)
LLINT_QUESTION(is_object, !(v & LLINT_NOT_CELL_MASK) && LLInt_cell(v)->type >= ObjectType)
LLINT_QUESTION(is_cell_with_type, !(v & LLINT_NOT_CELL_MASK) && LLInt_cell(v)->type == LLINT_GETU(2))
LLINT_QUESTION(has_structure_with_flags, (Structure_loadBitField(JSCell_structure(LLInt_cell(v))) & LLINT_GETU(2)) != 0)
LLINT_QUESTION(typeof_is_undefined, v & LLINT_NOT_CELL_MASK ? v == ValueUndefined : LLInt_equalsNull(cfr, v, LLINT_NOT_CELL_MASK))
#undef LLINT_QUESTION

LLINT_OP(typeof_is_object)
{
    EncodedJSValue v = LLINT_VALUE(1);
    int kind = v & LLINT_NOT_CELL_MASK ? (v == ValueNull ? LLInt_plainObject : LLInt_notObject) : LLInt_typeofCell(LLInt_cell(v));
    if (__builtin_expect(kind == LLInt_askSlowly, 0))
        LLINT_SLOW(typeof_is_object, slow_path_typeof_is_object);
    LLINT_RETURN(typeof_is_object, 0, ValueFalse | (kind == LLInt_plainObject));
}
LLINT_OP(typeof_is_function)
{
    EncodedJSValue v = LLINT_VALUE(1);
    int kind = v & LLINT_NOT_CELL_MASK ? LLInt_notObject : LLInt_typeofCell(LLInt_cell(v));
    if (__builtin_expect(kind == LLInt_askSlowly, 0))
        LLINT_SLOW(typeof_is_function, slow_path_typeof_is_function);
    LLINT_RETURN(typeof_is_function, 0, ValueFalse | (kind == LLInt_function));
}
LLINT_OP(typeof) { LLINT_SLOW(typeof, slow_path_typeof); }
LLINT_OP(is_callable) { LLINT_SLOW(is_callable, slow_path_is_callable); }
LLINT_OP(is_constructor) { LLINT_SLOW(is_constructor, slow_path_is_constructor); }
LLINT_OP(strcat) { LLINT_SLOW(strcat, slow_path_strcat); }

#define LLINT_TO_NUMBER(name) \
    LLINT_OP(name) \
    { \
        EncodedJSValue v = LLINT_VALUE(1); \
        if (v < numberTag) { \
            if (__builtin_expect(!(v & numberTag), 0)) \
                LLINT_SLOW(name, slow_path_##name); \
            ArithProfile_setObserved(&cfr->codeBlock->unlinkedCode->unaryArithProfiles[LLINT_GETU(2)], ObservedType_TypeNumber << ArithProfile_argObservedTypeShift); \
        } \
        LLINT_RETURN(name, 0, v); \
    }
LLINT_TO_NUMBER(to_number)
LLINT_TO_NUMBER(to_numeric)
#undef LLINT_TO_NUMBER

/// Whatever is one already is only moved.
#define LLINT_CONVERSION(name, isAlready) \
    LLINT_OP(name) \
    { \
        EncodedJSValue v = LLINT_VALUE(1); \
        if (__builtin_expect(!(isAlready), 0)) \
            LLINT_SLOW(name, slow_path_##name); \
        LLINT_RETURN(name, 0, v); \
    }
LLINT_CONVERSION(to_string, !(v & LLINT_NOT_CELL_MASK) && LLInt_cell(v)->type == StringType)
LLINT_CONVERSION(to_object, !(v & LLINT_NOT_CELL_MASK) && LLInt_cell(v)->type >= ObjectType)
LLINT_CONVERSION(to_primitive, (v & LLINT_NOT_CELL_MASK) || LLInt_cell(v)->type < ObjectType)
LLINT_CONVERSION(to_property_key, !(v & LLINT_NOT_CELL_MASK) && (LLInt_cell(v)->type == StringType || LLInt_cell(v)->type == SymbolType))
LLINT_CONVERSION(to_property_key_or_number, (v & numberTag) || (!(v & LLINT_NOT_CELL_MASK) && (LLInt_cell(v)->type == StringType || LLInt_cell(v)->type == SymbolType)))
#undef LLINT_CONVERSION
#endif
