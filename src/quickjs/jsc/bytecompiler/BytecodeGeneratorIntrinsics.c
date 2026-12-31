/// The private words of the library that are instructions: `@argument(1)`, `@isCallable(f)`, `@putByValDirect(o, k, v)`. After emitGetArgument(), emitToObject(), emitDirectPutByVal(), emitNewArrayWith...(),
/// emitIsCellWithType() and emit...InternalField() of bytecompiler/BytecodeGenerator.cpp (three-clause BSD); which word is which instruction follows from the names in bytecode/BytecodeIntrinsicRegistry.h
/// (two-clause BSD). NodesCodegen.cpp (LGPL licence) was not opened. Compiled in one unit with BytecodeGenerator.c.
#include "value.h"

static void BytecodeGenerator_emitCallWith(BytecodeGenerator *g, RegisterID *dst, RegisterID *function, RegisterID *self, RegisterID *argument);
static void BytecodeGenerator_emitCheckIteratorResult(BytecodeGenerator *g, RegisterID *value);
static void BytecodeGenerator_emitIteratorGenericClose(BytecodeGenerator *g, RegisterID *iterator, bool isAsync);

/// The number or the atom that the text has written out, or -1.
static int64_t BytecodeGenerator_constantValue(BytecodeGenerator *g, const RegisterID *r, GeneratorConstantKind kind)
{
    if (!VirtualRegister_isConstant(R(r)))
        return -1;
    const GeneratorConstant *c = SegmentedVector_at(&g->constants, VirtualRegister_toConstantIndex(R(r)));
    return c->kind == kind ? (int64_t)(uint32_t)c->value : -1;
}

/// The JSType that a word asks for with is_cell_with_type, 0 if it is another kind of word.
static uint32_t BytecodeIntrinsic_type(BytecodeIntrinsic word)
{
    switch ((int)word) {
    case BytecodeIntrinsic_isJSArray: return ArrayType;
    case BytecodeIntrinsic_isDerivedArray: return DerivedArrayType;
    case BytecodeIntrinsic_isProxyObject: return ProxyObjectType;
    case BytecodeIntrinsic_isGenerator: return JSGeneratorType;
    case BytecodeIntrinsic_isIteratorHelper: return JSIteratorHelperType;
    case BytecodeIntrinsic_isPromise: return JSPromiseType;
    case BytecodeIntrinsic_isRegExpObject: return RegExpObjectType;
    case BytecodeIntrinsic_isMap: return JSMapType;
    case BytecodeIntrinsic_isSet: return JSSetType;
    case BytecodeIntrinsic_isArrayIterator: return JSArrayIteratorType;
    case BytecodeIntrinsic_isWrapForValidIterator: return JSWrapForValidIteratorType;
    case BytecodeIntrinsic_isDisposableStack: return DisposableStackType;
    case BytecodeIntrinsic_isAsyncDisposableStack: return AsyncDisposableStackType;
    }
    return 0;
}

/// Instructions of one operand and a value.
static OpcodeID BytecodeIntrinsic_unary(BytecodeIntrinsic word)
{
    switch ((int)word) {
    case BytecodeIntrinsic_isObject: return op_is_object;
    case BytecodeIntrinsic_isCallable: return op_is_callable;
    case BytecodeIntrinsic_isConstructor: return op_is_constructor;
    case BytecodeIntrinsic_isUndefinedOrNull: return op_is_undefined_or_null;
    case BytecodeIntrinsic_toNumber: return op_to_number;
    case BytecodeIntrinsic_toString: return op_to_string;
    case BytecodeIntrinsic_toPropertyKey: return op_to_property_key;
    case BytecodeIntrinsic_getPrototypeOf: return op_get_prototype_of;
    case BytecodeIntrinsic_newArrayWithSize: return op_new_array_with_size;
    }
    return numOpcodeIDs;
}

/// `count` values lie on the stack, `name` is what the word gives. False: nobody has written this word, or the text uses it wrongly.
static bool BytecodeGenerator_emitWord(BytecodeGenerator *g, BytecodeIntrinsic word, StackEntry *v, uint32_t count, uint32_t name)
{
    RegisterID *dst;
    OpcodeID unary = BytecodeIntrinsic_unary(word);
    uint32_t type = BytecodeIntrinsic_type(word);
    int64_t constant;
    if (unary != numOpcodeIDs || type) {
        if (count != 1)
            return false;
        dst = BytecodeGenerator_destination(g, name, v[0].reg);
        if (type)
            emit(g, op_is_cell_with_type, R(dst), R(v[0].reg), type);
        else
            emit(g, unary, R(dst), R(v[0].reg));
        BytecodeGenerator_push(g, name, dst);
        return true;
    }
    switch ((int)word) {
    case BytecodeIntrinsic_argumentCount:
        if (count)
            return false;
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_argument_count, R(dst));
        break;
    case BytecodeIntrinsic_argument:
        if (count != 1 || (constant = BytecodeGenerator_constantValue(g, v[0].reg, GeneratorConstant_Int)) < 0)
            return false;
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_get_argument, R(dst), (int32_t)constant + 1);
        break;
    case BytecodeIntrinsic_toObject:
        constant = count == 2 ? BytecodeGenerator_constantValue(g, v[1].reg, GeneratorConstant_Atom) : count == 1 ? JS_ATOM_empty_string : -1;
        if (constant < 0)
            return false;
        dst = BytecodeGenerator_destination(g, name, v[0].reg);
        emit(g, op_to_object, R(dst), R(v[0].reg), BytecodeGenerator_addIdentifier(g, (JSAtom)constant));
        break;
    case BytecodeIntrinsic_newArrayWithSpecies:
        if (count != 2)
            return false;
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_new_array_with_species, R(dst), R(v[0].reg), R(v[1].reg));
        break;
    case BytecodeIntrinsic_putByValDirect:
        if (count != 3)
            return false;
        emit(g, op_put_by_val_direct, R(v[0].reg), R(v[1].reg), R(v[2].reg), g->fd->is_strict_mode);
        BytecodeGenerator_pushRegister(g, name, v[2].reg, false);
        return true;
    case BytecodeIntrinsic_iteratorGenericNext:
        if (count != 2)
            return false;
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitCallWith(g, dst, v[0].reg, v[1].reg, NULL);
        BytecodeGenerator_emitCheckIteratorResult(g, dst);
        break;
    case BytecodeIntrinsic_iteratorGenericClose:
        if (count != 1)
            return false;
        BytecodeGenerator_emitIteratorGenericClose(g, v[0].reg, false);
        BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), false);
        return true;
    case BytecodeIntrinsic_getArrayIteratorInternalField:
    case BytecodeIntrinsic_getGeneratorInternalField:
    case BytecodeIntrinsic_getProxyInternalField:
    case BytecodeIntrinsic_getIteratorHelperInternalField:
    case BytecodeIntrinsic_getWrapForValidIteratorInternalField:
        if (count != 2 || (constant = BytecodeGenerator_constantValue(g, v[1].reg, GeneratorConstant_Int)) < 0)
            return false;
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_get_internal_field, R(dst), R(v[0].reg), (int32_t)constant);
        break;
    case BytecodeIntrinsic_putArrayIteratorInternalField:
    case BytecodeIntrinsic_putGeneratorInternalField:
        if (count != 3 || (constant = BytecodeGenerator_constantValue(g, v[1].reg, GeneratorConstant_Int)) < 0)
            return false;
        emit(g, op_put_internal_field, R(v[0].reg), (int32_t)constant, R(v[2].reg));
        BytecodeGenerator_pushRegister(g, name, v[2].reg, false);
        return true;
    case BytecodeIntrinsic_throwTypeError:
    case BytecodeIntrinsic_throwRangeError:
        if (count != 1 || BytecodeGenerator_constantValue(g, v[0].reg, GeneratorConstant_Atom) < 0)
            return false;
        emit(g, op_throw_static_error, R(v[0].reg), word == BytecodeIntrinsic_throwTypeError ? ErrorType_TypeError : ErrorType_RangeError);
        BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), false);
        return true;
    default:
        return false;
    }
    BytecodeGenerator_push(g, name, dst);
    return true;
}

static FormResult BytecodeGenerator_emitIntrinsic(BytecodeGenerator *g, const uint8_t *operands, uint32_t name)
{
    uint32_t count = get_u16(operands);
    StackEntry values[4];
    if (operands[3] == BytecodeIntrinsicType_LinkTimeConstant) {
        BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, operands[2]), false);
        return Form_GoesOn;
    }
    if (operands[3] == BytecodeIntrinsicType_Constant && operands[2] == BytecodeIntrinsicConstant_orderedHashTableSentinel) {
        BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_OrderedHashTableSentinel, 0), false);
        return Form_GoesOn;
    }
    if (operands[3] != BytecodeIntrinsicType_Function || count > sizeof values / sizeof *values)
        return Form_IsNotKnown;
    for (uint32_t i = count; i--;)
        values[i] = BytecodeGenerator_pop(g);
    bool isWritten = BytecodeGenerator_emitWord(g, (BytecodeIntrinsic)operands[2], values, count, name);
    for (uint32_t i = 0; i < count; i++)
        RegisterID_deref(values[i].reg);
    return isWritten ? Form_GoesOn : Form_IsNotKnown;
}
