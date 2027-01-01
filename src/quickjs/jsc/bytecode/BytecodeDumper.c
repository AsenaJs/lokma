/// Follows bytecode/BytecodeDumper.cpp and CodeBlock::validate() of JavaScriptCore (BSD). The names of the operands are a list out of bytecode/BytecodeList.rb, the notice in
/// LICENSE-JavaScriptCore.md goes with it.
#include "bytecode.h"
#include "code_block.h"
#include <stdarg.h>
#include <stdio.h>

static const char *const operandNames[numOpcodeIDs] = {
    [op_tail_call_varargs] = "dst callee thisValue arguments firstFree firstVarArg",
    [op_call_varargs] = "dst callee thisValue arguments firstFree firstVarArg valueProfile",
    [op_call_varargs_with_spread] = "dst callee thisValue firstFree argv argc bitVector valueProfile",
    [op_iterator_next] = "done value iterable next iterator stackOffset nextResultValueProfile doneValueProfile valueValueProfile",
    [op_construct_varargs] = "dst callee thisValue arguments firstFree firstVarArg valueProfile",
    [op_super_construct_varargs] = "dst callee thisValue arguments firstFree firstVarArg valueProfile",
    [op_iterator_open] = "iterator next symbolIterator iterable stackOffset iterableValueProfile iteratorValueProfile nextValueProfile isImmediatelyStepped",
    [op_async_iterator_open] = "iterator next symbolIterator iterable stackOffset iterableValueProfile iteratorValueProfile nextValueProfile",
    [op_instanceof] = "dst value constructor hasInstanceOrPrototype hasInstanceValueProfile prototypeValueProfile", [op_set_private_brand] = "base brand",
    [op_check_private_brand] = "base brand", [op_put_by_id] = "base property value flags", [op_construct] = "dst callee argc argv valueProfile",
    [op_super_construct] = "dst callee argc argv valueProfile", [op_tail_call] = "dst callee argc argv",
    [op_call_direct_eval] = "dst callee argc argv thisValue scope lexicallyScopedFeatures valueProfile", [op_create_generator] = "dst callee numberOfFrameSlots",
    [op_create_async_generator] = "dst callee numberOfFrameSlots", [op_create_promise] = "dst callee", [op_catch] = "exception thrownValue",
    [op_new_array_with_size] = "dst length", [op_new_array_buffer] = "dst immutableButterfly recommendedIndexingType", [op_get_by_id] = "dst base property valueProfile",
    [op_get_length] = "dst base valueProfile", [op_new_array_with_species] = "dst length array valueProfile", [op_call] = "dst callee argc argv valueProfile",
    [op_call_ignore_result] = "callee argc argv", [op_async_iterator_next] = "dst next iterator driver hasValue stackOffset valueProfile",
    [op_resolve_scope] = "dst scope var resolveType localScopeDepth", [op_get_from_scope] = "dst scope var getPutInfo localScopeDepth offset valueProfile",
    [op_put_to_scope] = "scope var value getPutInfo symbolTableOrScopeDepth offset", [op_create_this] = "dst callee inlineCapacity",
    [op_new_object] = "dst inlineCapacity", [op_new_array] = "dst argv argc recommendedIndexingType", [op_put_private_name] = "base property value putKind",
    [op_get_private_name] = "dst base property valueProfile", [op_get_by_val_with_this] = "dst base thisValue property valueProfile",
    [op_get_by_val] = "dst base property valueProfile", [op_put_by_val] = "base property value ecmaMode", [op_put_by_val_direct] = "base property value ecmaMode",
    [op_in_by_val] = "dst base property", [op_enumerator_next] = "propertyName mode index base enumerator",
    [op_enumerator_in_by_val] = "dst base mode propertyName index enumerator", [op_enumerator_has_own_property] = "dst base mode propertyName index enumerator",
    [op_enumerator_put_by_val] = "base mode propertyName index enumerator value ecmaMode", [op_to_this] = "srcDst ecmaMode valueProfile",
    [op_enumerator_get_by_val] = "dst base mode propertyName index enumerator valueProfile", [op_get_by_id_direct] = "dst base property valueProfile",
    [op_jneq_ptr] = "value specialPointer targetLabel", [op_iterator_close_check] = "iterator next iterable targetLabel", [op_get_argument] = "dst index valueProfile",
    [op_get_from_arguments] = "dst arguments index valueProfile", [op_get_prototype_of] = "dst value valueProfile",
    [op_get_internal_field] = "dst base index valueProfile", [op_get_by_id_with_this] = "dst base thisValue property valueProfile",
    [op_to_object] = "dst operand message valueProfile", [op_in_by_id] = "dst base property", [op_has_private_name] = "dst base property",
    [op_has_private_brand] = "dst base brand", [op_put_by_id_with_this] = "base thisValue property value ecmaMode", [op_del_by_id] = "dst base property ecmaMode",
    [op_put_by_val_with_this] = "base thisValue property value ecmaMode", [op_del_by_val] = "dst base property ecmaMode",
    [op_put_getter_by_id] = "base property attributes accessor", [op_put_setter_by_id] = "base property attributes accessor",
    [op_put_getter_setter_by_id] = "base property attributes getter setter", [op_put_getter_by_val] = "base property attributes accessor",
    [op_put_setter_by_val] = "base property attributes accessor", [op_define_data_property] = "base property value attributes",
    [op_define_accessor_property] = "base property getter setter attributes", [op_jmp] = "targetLabel", [op_jtrue] = "condition targetLabel",
    [op_jfalse] = "condition targetLabel", [op_jeq_null] = "value targetLabel", [op_jneq_null] = "value targetLabel", [op_jundefined_or_null] = "value targetLabel",
    [op_jnundefined_or_null] = "value targetLabel", [op_jeq_ptr] = "value specialPointer targetLabel", [op_jeq] = "lhs rhs targetLabel",
    [op_jstricteq] = "lhs rhs targetLabel", [op_jneq] = "lhs rhs targetLabel", [op_jnstricteq] = "lhs rhs targetLabel", [op_jless] = "lhs rhs targetLabel",
    [op_jlesseq] = "lhs rhs targetLabel", [op_jgreater] = "lhs rhs targetLabel", [op_jgreatereq] = "lhs rhs targetLabel", [op_jnless] = "lhs rhs targetLabel",
    [op_jnlesseq] = "lhs rhs targetLabel", [op_jngreater] = "lhs rhs targetLabel", [op_jngreatereq] = "lhs rhs targetLabel", [op_jbelow] = "lhs rhs targetLabel",
    [op_jbeloweq] = "lhs rhs targetLabel", [op_switch_imm] = "tableIndex scrutinee", [op_switch_char] = "tableIndex scrutinee",
    [op_switch_string] = "tableIndex scrutinee", [op_new_func] = "dst scope functionDecl", [op_new_func_exp] = "dst scope functionDecl",
    [op_new_generator_func] = "dst scope functionDecl", [op_new_generator_func_exp] = "dst scope functionDecl", [op_new_async_func] = "dst scope functionDecl",
    [op_new_async_func_exp] = "dst scope functionDecl", [op_new_async_generator_func] = "dst scope functionDecl",
    [op_new_async_generator_func_exp] = "dst scope functionDecl", [op_set_function_name] = "function name", [op_ret] = "value", [op_strcat] = "dst src count",
    [op_to_primitive] = "dst src", [op_to_property_key] = "dst src", [op_to_property_key_or_number] = "dst src", [op_put_to_arguments] = "arguments index value",
    [op_push_with_scope] = "dst currentScope newScope", [op_create_lexical_environment] = "dst scope symbolTable initialValue", [op_get_parent_scope] = "dst scope",
    [op_throw] = "value", [op_throw_static_error] = "message errorType", [op_get_property_enumerator] = "dst base", [op_create_rest] = "dst numParametersToSkip",
    [op_yield] = "yieldPoint argument", [op_save_generator_locals] = "frame liveLocals firstSlot numberOfSlots",
    [op_restore_generator_locals] = "frame liveLocals firstSlot valueProfile", [op_resolve_scope_for_hoisting_func_decl_in_eval] = "dst scope property",
    [op_put_internal_field] = "base index value", [op_get_scope] = "dst", [op_create_direct_arguments] = "dst", [op_create_scoped_arguments] = "dst scope",
    [op_create_cloned_arguments] = "dst", [op_new_promise] = "dst", [op_new_async_function_generator] = "dst numberOfFrameSlots", [op_argument_count] = "dst",
    [op_check_tdz] = "targetVirtualRegister identifier", [op_new_array_with_spread] = "dst argv argc bitVector", [op_spread] = "dst argument",
    [op_new_reg_exp] = "dst regexp", [op_mov] = "dst src", [op_eq] = "dst lhs rhs", [op_neq] = "dst lhs rhs", [op_stricteq] = "dst lhs rhs",
    [op_nstricteq] = "dst lhs rhs", [op_less] = "dst lhs rhs", [op_lesseq] = "dst lhs rhs", [op_greater] = "dst lhs rhs", [op_greatereq] = "dst lhs rhs",
    [op_below] = "dst lhs rhs", [op_beloweq] = "dst lhs rhs", [op_mod] = "dst lhs rhs", [op_pow] = "dst lhs rhs", [op_urshift] = "dst lhs rhs",
    [op_add] = "dst lhs rhs profileIndex operandTypes", [op_mul] = "dst lhs rhs profileIndex operandTypes", [op_div] = "dst lhs rhs profileIndex operandTypes",
    [op_sub] = "dst lhs rhs profileIndex operandTypes", [op_bitand] = "dst lhs rhs profileIndex operandTypes", [op_bitor] = "dst lhs rhs profileIndex operandTypes",
    [op_bitxor] = "dst lhs rhs profileIndex operandTypes", [op_lshift] = "dst lhs rhs profileIndex", [op_rshift] = "dst lhs rhs profileIndex",
    [op_eq_null] = "dst operand", [op_neq_null] = "dst operand", [op_to_string] = "dst operand", [op_is_empty] = "dst operand", [op_typeof_is_undefined] = "dst operand",
    [op_typeof_is_object] = "dst operand", [op_typeof_is_function] = "dst operand", [op_is_undefined_or_null] = "dst operand", [op_is_boolean] = "dst operand",
    [op_is_number] = "dst operand", [op_is_object] = "dst operand", [op_is_callable] = "dst operand", [op_is_constructor] = "dst operand",
    [op_inc] = "srcDst profileIndex", [op_dec] = "srcDst profileIndex", [op_negate] = "dst operand profileIndex resultType", [op_not] = "dst operand",
    [op_identity_with_profile] = "srcDst topProfile bottomProfile", [op_typeof] = "dst value", [op_is_cell_with_type] = "dst operand type",
    [op_has_structure_with_flags] = "dst operand flags", [op_to_number] = "dst operand profileIndex", [op_to_numeric] = "dst operand profileIndex",
    [op_bitnot] = "dst operand profileIndex", [op_unsigned] = "dst operand profileIndex",
};

#define FOR_EACH_JS_TYPE(X) \
    X(CellType) X(StructureType) X(StringType) X(HeapBigIntType) X(SymbolType) X(GetterSetterType) X(CustomGetterSetterType) X(APIValueWrapperType) \
    X(NativeExecutableType) X(ProgramExecutableType) X(ModuleProgramExecutableType) X(EvalExecutableType) X(FunctionExecutableType) X(UnlinkedFunctionExecutableType) \
    X(UnlinkedProgramCodeBlockType) X(UnlinkedModuleProgramCodeBlockType) X(UnlinkedEvalCodeBlockType) X(UnlinkedFunctionCodeBlockType) X(CodeBlockType) \
    X(JSCellButterflyType) X(JSSourceCodeType) X(JSSlimPromiseReactionType) X(JSFullPromiseReactionType) X(JSPromiseCombinatorsContextType) \
    X(JSPromiseCombinatorsGlobalContextType) X(JSWebAssemblyStreamingContextType) X(JSMicrotaskDispatcherType) X(ModuleRegistryEntryType) X(ModuleLoadingContextType) \
    X(ModuleLoaderPayloadType) X(ModuleGraphLoadingStateType) X(JSModuleLoaderType) X(SentinelType) X(CompiledEnvironmentType) X(ObjectType) X(FinalObjectType) X(JSCalleeType) X(JSFunctionType) X(CompiledClosureType) \
    X(InternalFunctionType) X(NullSetterFunctionType) X(BooleanObjectType) X(NumberObjectType) X(ErrorInstanceType) X(GlobalProxyType) X(DirectArgumentsType) \
    X(ScopedArgumentsType) X(ClonedArgumentsType) X(ArrayType) X(DerivedArrayType) X(ArrayBufferType) X(Int8ArrayType) X(Uint8ArrayType) X(Uint8ClampedArrayType) \
    X(Int16ArrayType) X(Uint16ArrayType) X(Int32ArrayType) X(Uint32ArrayType) X(Float16ArrayType) X(Float32ArrayType) X(Float64ArrayType) X(BigInt64ArrayType) \
    X(BigUint64ArrayType) X(DataViewType) X(GlobalObjectType) X(GlobalLexicalEnvironmentType) X(LexicalEnvironmentType) X(ModuleEnvironmentType) \
    X(StrictEvalActivationType) X(WithScopeType) X(AsyncDisposableStackType) X(DisposableStackType) X(ModuleNamespaceObjectType) X(ShadowRealmType) X(RegExpObjectType) X(JSDateType) \
    X(ProxyObjectType) X(JSGeneratorType) X(JSAsyncFunctionGeneratorType) X(JSAsyncGeneratorType) X(JSArrayIteratorType) X(JSIteratorType) X(JSIteratorHelperType) \
    X(JSMapIteratorType) X(JSSetIteratorType) X(JSStringIteratorType) X(JSWrapForValidIteratorType) X(JSRegExpStringIteratorType) X(JSAsyncFromSyncIteratorType) \
    X(JSPromiseType) X(JSMapType) X(JSSetType) X(JSWeakMapType) X(JSWeakSetType) X(WebAssemblyModuleType) X(WebAssemblyInstanceType) X(WebAssemblyGCObjectType) X(CompiledObjectType) X(SlimClosureType) X(SlimClosureWithPropertiesType) \
    X(StringObjectType) X(DerivedStringObjectType)

static const char *const jsTypeNames[256] = {
#define LOKMA_ONE(name) [name] = #name,
    FOR_EACH_JS_TYPE(LOKMA_ONE)
#undef LOKMA_ONE
};
static const char *const errorTypeNames[] = { "Error", "EvalError", "RangeError", "ReferenceError", "SyntaxError", "TypeError", "URIError", "AggregateError", "SuppressedError", "OutOfMemoryError" };
static const char *const resolveTypeNames[] = {
    "GlobalProperty", "GlobalVar", "GlobalLexicalVar", "ClosureVar", "ResolvedClosureVar", "ModuleVar", "GlobalPropertyWithVarInjectionChecks", "GlobalVarWithVarInjectionChecks",
    "GlobalLexicalVarWithVarInjectionChecks", "ClosureVarWithVarInjectionChecks", "UnresolvedProperty", "UnresolvedPropertyWithVarInjectionChecks", "Dynamic"
};
_Static_assert(sizeof resolveTypeNames / sizeof *resolveTypeNames == Dynamic + 1, "a name for each");
static const char *const resolveModeNames[] = { "ThrowIfNotFound", "DoNotThrowIfNotFound" };
static const char *const initializationModeNames[] = { "Initialization", "ConstInitialization", "NotInitialization", "ScopedArgumentInitialization" };
static const char *const putKindNames[] = { "None", "Set", "Define" };
static const char *const handlerTypeNames[] = { "catch", "finally", "synthesized catch", "synthesized finally" };

#define NAME_OF(names, number) ((uint32_t)(number) < sizeof(names) / sizeof *(names) && (names)[number] ? (names)[number] : "?")

typedef struct Dumper { const UnlinkedCodeBlock *block; const BytecodeDumperNames *names; PrintStream *out; } Dumper;

__attribute__((format(printf, 2, 3))) static void print(PrintStream *out, const char *format, ...) {
    char text[256];
    va_list list;
    va_start(list, format);
    int length = vsnprintf(text, sizeof text, format, list);
    va_end(list);
    if (length > 0)
        out->write(out->opaque, text, (size_t)length < sizeof text ? (size_t)length : sizeof text - 1);
}

static void printText(PrintStream *out, const char *text) { out->write(out->opaque, text, strlen(text)); }

static void printCodePoint(PrintStream *out, uint32_t c) {
    char text[4];
    size_t length = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    static const uint8_t first[] = { 0, 0, 0xc0, 0xe0, 0xf0 };
    for (size_t i = length; i-- > 1; c >>= 6)
        text[i] = (char)(0x80 | (c & 0x3f));
    text[0] = (char)(first[length] | c);
    out->write(out->opaque, text, length);
}

static void printString(PrintStream *out, const StringImpl *s) {
    const uint8_t *narrow = s->data;
    const uint16_t *wide = s->data;
    bool is8Bit = s->hashAndFlags & StringImpl_flagIs8Bit;
    for (uint32_t i = 0; i < s->length; i++) {
        uint32_t c = is8Bit ? narrow[i] : wide[i];
        if (!is8Bit && c >> 10 == 0x36 && i + 1 < s->length && wide[i + 1] >> 10 == 0x37)
            c = 0x10000 + ((c & 0x3ff) << 10) + (wide[++i] & 0x3ff);
        printCodePoint(out, c);
    }
}

static void printValue(const Dumper *d, JSValue v) {
    if (v == ValueEmpty)
        printText(d->out, "<JSValue()>");
    else if (JSValue_isInt32(v))
        print(d->out, "Int32: %d", JSValue_asInt32(v));
    else if (JSValue_isDouble(v)) {
        double number = JSValue_asDouble(v);
        int64_t bits;
        memcpy(&bits, &number, sizeof bits);
        print(d->out, "Double: %lld, ", (long long)bits);
        print(d->out, number > 1e200 || number < -1e200 ? "%e" : "%f", number);
    } else if (v == ValueTrue)
        printText(d->out, "True");
    else if (v == ValueFalse)
        printText(d->out, "False");
    else if (v == ValueNull)
        printText(d->out, "Null");
    else if (v == ValueUndefined)
        printText(d->out, "Undefined");
    else if (JSValue_isShortBigInt(v))
        print(d->out, "BigInt32: %d", (int32_t)(uint32_t)(v >> 16));
    else if (!JSValue_isCell(v))
        print(d->out, "INVALID: 0x%llx", (unsigned long long)v);
    else if (JSValue_asCell(v)->type == StringType && !(((const JSString *)JSValue_asCell(v))->fiber & isRopeInPointer)) {
        const StringImpl *s = (const StringImpl *)((const JSString *)JSValue_asCell(v))->fiber;
        print(d->out, "String%s,%s:(1),length:(%u): ", s->hashAndFlags & StringImpl_flagIsAtom ? " (atomic)" : "", s->hashAndFlags & StringImpl_flagIs8Bit ? "8Bit" : "16Bit", s->length);
        printString(d->out, s);
        print(d->out, ", StructureID: %u", JSValue_asCell(v)->structureID);
    } else if (d->names && d->names->dumpCell)
        d->names->dumpCell(d->names->opaque, d->out, v);
    else
        print(d->out, "Cell: %p", (void *)JSValue_asCell(v));
}

static void printPlainRegister(PrintStream *out, VirtualRegister r) {
    static const char *const headerNames[] = { "callerFrame", "returnPC", "codeBlock", "callee", "argumentCountIncludingThis" };
    if (r == InvalidVirtualRegister)
        printText(out, "<invalid>");
    else if (VirtualRegister_isConstant(r))
        print(out, "const%u", VirtualRegister_toConstantIndex(r));
    else if (VirtualRegister_isLocal(r))
        print(out, "loc%u", VirtualRegister_toLocal(r));
    else if (!VirtualRegister_isArgument(r))
        printText(out, headerNames[r]);
    else if (!VirtualRegister_toArgument(r))
        printText(out, "this");
    else
        print(out, "arg%u", VirtualRegister_toArgument(r));
}

static void printRegister(const Dumper *d, VirtualRegister r) {
    if (!VirtualRegister_isConstant(r)) {
        printPlainRegister(d->out, r);
        return;
    }
    if (VirtualRegister_toConstantIndex(r) >= d->block->constantRegisterCount)
        printText(d->out, "INVALID_CONSTANT");
    else
        printValue(d, d->block->constantRegisters[VirtualRegister_toConstantIndex(r)]);
    printText(d->out, "(");
    printPlainRegister(d->out, r);
    printText(d->out, ")");
}

static bool isName(const char *name, size_t length, const char *wanted) { return strlen(wanted) == length && !memcmp(name, wanted, length); }

static void printOperand(const Dumper *d, uint32_t offset, const JSInstruction *i, uint32_t k, const char *name, size_t length) {
    PrintStream *out = d->out;
    int32_t value = i->operands[k];
    char letter = opcodeTraits[i->opcodeID].operands[k];
    if (strchr("rwxs", letter))
        printRegister(d, value);
    else if (letter == 'j') {
        int32_t target = UnlinkedCodeBlock_jumpOffset(d->block, offset, i);
        print(out, "%d(->%d)", target, target + (int32_t)offset);
    } else if (isName(name, length, "ecmaMode"))
        printText(out, value ? "NotStrictMode" : "StrictMode");
    else if (isName(name, length, "getPutInfo")) {
        uint32_t info = (uint32_t)value;
        print(out, "%u<%s|%s|%s|%s>", info, NAME_OF(resolveModeNames, (info & GetPutInfo_modeBits) >> GetPutInfo_modeShift), NAME_OF(resolveTypeNames, info & GetPutInfo_typeBits),
            NAME_OF(initializationModeNames, (info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift), info & GetPutInfo_isStrictBit ? "StrictMode" : "NotStrictMode");
    } else if (isName(name, length, "operandTypes"))
        print(out, "OperandTypes(%d, %d)", value & 0xff, value >> 8 & 0xff);
    else if (isName(name, length, "resolveType"))
        printText(out, NAME_OF(resolveTypeNames, value));
    else if (isName(name, length, "errorType"))
        printText(out, NAME_OF(errorTypeNames, value));
    else if (isName(name, length, "putKind"))
        printText(out, NAME_OF(putKindNames, value));
    else if (isName(name, length, "type"))
        printText(out, NAME_OF(jsTypeNames, value));
    else if (isName(name, length, "isImmediatelyStepped") || isName(name, length, "hasValue"))
        printText(out, value ? "true" : "false");
    else if (i->opcodeID == op_put_by_id && isName(name, length, "flags"))
        printText(out, value == 3 ? "IsDirect|Strict" : value == 2 ? "Strict" : value == 1 ? "IsDirect" : "");
    else if (letter == 'i')
        print(out, "%d", value);
    else
        print(out, "%u", (uint32_t)value);
}

static uint32_t dumpInstruction(const Dumper *d, uint32_t offset) {
    JSInstruction i = JSInstructionStream_at(d->block->instructions, offset);
    static const char *const stars[] = { "", "", "*", "", "**" };
    int starCount = (int)strlen(stars[i.width]);
    print(d->out, "[%4u] %s%-*s ", offset, stars[i.width], 18 - starCount, opcodeTraits[i.opcodeID].name);
    const char *name = operandNames[i.opcodeID];
    for (uint32_t k = 0; k < i.operandCount; k++) {
        size_t length = strcspn(name, " ");
        if (k)
            printText(d->out, ", ");
        d->out->write(d->out->opaque, name, length);
        printText(d->out, ":");
        printOperand(d, offset, &i, k, name, length);
        name += length + (name[length] == ' ');
    }
    printText(d->out, "\n");
    return offset + i.size;
}

void BytecodeDumper_dumpBytecode(const UnlinkedCodeBlock *code, const BytecodeDumperNames *names, PrintStream *out, uint32_t offset) {
    dumpInstruction(&(Dumper){ code, names, out }, offset);
}

static void dumpHeader(const Dumper *d, const char *title) {
    const UnlinkedCodeBlock *block = d->block;
    uint32_t instructionCount = 0, wide16Count = 0, wide32Count = 0, withMetadataCount = 0;
    uint32_t perOpcode[numberOfBytecodesWithMetadata] = { 0 };
    for (uint32_t offset = 0; offset < block->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(block->instructions, offset);
        instructionCount++;
        wide16Count += i.width == 2;
        wide32Count += i.width == 4;
        withMetadataCount += i.opcodeID < numberOfBytecodesWithMetadata;
        offset += i.size;
        if (i.opcodeID < numberOfBytecodesWithMetadata && (uint32_t)i.metadataID >= perOpcode[i.opcodeID])
            perOpcode[i.opcodeID] = (uint32_t)i.metadataID + 1;
    }
    printText(d->out, title);
    print(d->out, ": %u instructions (%u 16-bit instructions, %u 32-bit instructions, %u instructions with metadata); ", instructionCount, wide16Count, wide32Count, withMetadataCount);
    uint32_t metadataSize = 0;
    for (OpcodeID op = 0; op < numberOfBytecodesWithMetadata; op++)
        metadataSize += perOpcode[op] * opcodeTraits[op].metadataSize;
    print(d->out, "%u bytes (%u metadata bytes); %u parameter(s); %u callee register(s); %u variable(s); scope at ", block->instructionsSize + metadataSize, metadataSize, block->numParameters,
        block->numCalleeLocals, block->numVars);
    printPlainRegister(d->out, block->scopeRegister);
    printText(d->out, "\n");
}

static void dumpIdentifiers(const Dumper *d) {
    if (d->block->identifierCount)
        printText(d->out, "\nIdentifiers:\n");
    for (uint32_t i = 0; i < d->block->identifierCount; i++) {
        print(d->out, "  id%u = ", i);
        if (d->names && d->names->dumpIdentifier)
            d->names->dumpIdentifier(d->names->opaque, d->out, d->block->identifiers[i]);
        else
            print(d->out, "atom<%u>", d->block->identifiers[i]);
        printText(d->out, "\n");
    }
}

static void dumpConstants(const Dumper *d) {
    if (d->block->constantRegisterCount)
        printText(d->out, "\nConstants:\n");
    for (uint32_t i = 0; i < d->block->constantRegisterCount; i++) {
        print(d->out, "   k%u = ", i);
        printValue(d, d->block->constantRegisters[i]);
        printText(d->out, "\n");
    }
}

static void dumpExceptionHandlers(const Dumper *d) {
    if (d->block->exceptionHandlerCount)
        printText(d->out, "\nException Handlers:\n");
    for (uint32_t i = 0; i < d->block->exceptionHandlerCount; i++) {
        const UnlinkedHandlerInfo *h = &d->block->exceptionHandlers[i];
        print(d->out, "\t %u: { start: [%4u] end: [%4u] target: [%4u] } %s\n", i + 1, h->start, h->end, h->target, NAME_OF(handlerTypeNames, h->type));
    }
}

static void dumpSwitchJumpTables(const Dumper *d) {
    if (d->block->switchJumpTableCount)
        printText(d->out, "Switch Jump Tables:\n");
    for (uint32_t i = 0; i < d->block->switchJumpTableCount; i++) {
        const UnlinkedSimpleJumpTable *table = &d->block->unlinkedSwitchJumpTables[i];
        print(d->out, "  %1u = {\n", i);
        for (uint32_t k = 0; k < table->size; k++) {
            if (table->isList) {
                print(d->out, "\t\t%4d => %04d\n", table->branchOffsets[k], table->branchOffsets[k + 1]);
                k++;
            } else if (table->branchOffsets[k])
                print(d->out, "\t\t%4d => %04d\n", (int32_t)k + table->min, table->branchOffsets[k]);
        }
        print(d->out, "\t\tdefault => %04d\n      }\n", table->defaultOffset);
    }
}

static void dumpStringSwitchJumpTables(const Dumper *d) {
    if (d->block->stringSwitchJumpTableCount)
        printText(d->out, "\nString Switch Jump Tables:\n");
    for (uint32_t i = 0; i < d->block->stringSwitchJumpTableCount; i++) {
        const UnlinkedStringJumpTable *table = &d->block->unlinkedStringSwitchJumpTables[i];
        print(d->out, "  %1u = {\n", i);
        for (uint32_t k = 0; k < table->size; k++) {
            printText(d->out, "\t\t\"");
            printString(d->out, table->offsetTable[k].key);
            print(d->out, "\" => %04d\n", table->offsetTable[k].branchOffset);
        }
        print(d->out, "\t\tdefault => %04d\n      }\n", table->defaultOffset);
    }
}

void CodeBlockBytecodeDumper_dumpBlock(const UnlinkedCodeBlock *code, const char *title, const BytecodeDumperNames *names, PrintStream *out) {
    Dumper d = { code, names, out };
    dumpHeader(&d, title);
    for (uint32_t offset = 0; offset < code->instructionsSize;)
        offset = dumpInstruction(&d, offset);
    dumpIdentifiers(&d);
    dumpConstants(&d);
    dumpExceptionHandlers(&d);
    dumpSwitchJumpTables(&d);
    dumpStringSwitchJumpTables(&d);
    printText(out, "\n");
}

void CodeBlockBytecodeDumper_dumpGraph(const UnlinkedCodeBlock *code, const BytecodeGraph *graph, const char *title, const BytecodeDumperNames *names, PrintStream *out) {
    Dumper d = { code, names, out };
    dumpHeader(&d, title);
    printText(out, "\n");
    Vector_for(&graph->basicBlocks, index) {
        const JSBytecodeBasicBlock *block = &graph->basicBlocks.data[index];
        if (JSBytecodeBasicBlock_isEntryBlock(block) || JSBytecodeBasicBlock_isExitBlock(block))
            continue;
        print(out, "bb#%u\nPredecessors: [", index);
        Vector_for(&graph->basicBlocks, from) {
            const JSBytecodeBasicBlock *predecessor = &graph->basicBlocks.data[from];
            bool isPredecessor = false;
            Vector_for(&predecessor->successors, k)
                isPredecessor |= predecessor->successors.data[k] == index;
            if (isPredecessor && !JSBytecodeBasicBlock_isEntryBlock(predecessor))
                print(out, " #%u", from);
        }
        printText(out, " ]\n");
        for (uint32_t offset = block->leaderOffset; offset < block->leaderOffset + block->totalLength;)
            offset = dumpInstruction(&d, offset);
        printText(out, "Successors: [");
        Vector_for(&block->successors, k)
            if (!JSBytecodeBasicBlock_isExitBlock(&graph->basicBlocks.data[block->successors.data[k]]))
                print(out, " #%u", block->successors.data[k]);
        printText(out, " ]\n\n");
    }
    dumpExceptionHandlers(&d);
    dumpSwitchJumpTables(&d);
    dumpStringSwitchJumpTables(&d);
    printText(out, "\n");
}

typedef struct Validation { const UnlinkedCodeBlock *code; PrintStream *out; uint8_t *starts; uint32_t offset; bool ok; } Validation;

__attribute__((format(printf, 2, 3))) static void fail(Validation *v, const char *format, ...) {
    v->ok = false;
    if (!v->out)
        return;
    char text[160];
    va_list list;
    va_start(list, format);
    vsnprintf(text, sizeof text, format, list);
    va_end(list);
    print(v->out, "bytecode is wrong at [%4u]: %s\n", v->offset, text);
}

static bool isStart(const Validation *v, int64_t offset) { return offset >= 0 && offset < v->code->instructionsSize && v->starts[offset / 8] >> offset % 8 & 1; }

static void validateJump(Validation *v, int32_t distance, const char *what) {
    if (!distance)
        fail(v, "%s has no target", what);
    else if (!isStart(v, (int64_t)v->offset + distance))
        fail(v, "%s goes to %lld, where no instruction begins", what, (long long)v->offset + distance);
}

static void validateRegister(void *opaque, VirtualRegister r) {
    Validation *v = opaque;
    bool isGood = VirtualRegister_isConstant(r) ? VirtualRegister_toConstantIndex(r) < v->code->constantRegisterCount
        : VirtualRegister_isLocal(r) ? VirtualRegister_toLocal(r) < v->code->numCalleeLocals
        : VirtualRegister_isArgument(r) ? VirtualRegister_toArgument(r) < v->code->numParameters
        : r != InvalidVirtualRegister;
    if (!isGood)
        fail(v, "register %d does not exist", r);
}

static void validateDef(void *opaque, VirtualRegister r) {
    if (VirtualRegister_isConstant(r))
        fail(opaque, "writes to constant %u", VirtualRegister_toConstantIndex(r));
    else
        validateRegister(opaque, r);
}

static void validateIndex(Validation *v, uint32_t index, uint32_t count, const char *what) {
    if (index >= count)
        fail(v, "%s %u of %u", what, index, count);
}

static bool usesUnaryArithProfile(OpcodeID op) {
    return op == op_inc || op == op_dec || op == op_negate || op == op_to_number || op == op_to_numeric || op == op_bitnot || op == op_unsigned;
}

static void validateTable(Validation *v, OpcodeID op, uint32_t index) {
    const UnlinkedCodeBlock *code = v->code;
    bool isString = op == op_switch_string;
    uint32_t count = isString ? code->stringSwitchJumpTableCount : code->switchJumpTableCount;
    validateIndex(v, index, count, "jump table");
    if (index >= count)
        return;
    if (isString) {
        const UnlinkedStringJumpTable *table = &code->unlinkedStringSwitchJumpTables[index];
        for (uint32_t k = 0; k < table->size; k++)
            validateJump(v, table->offsetTable[k].branchOffset, "a case");
        validateJump(v, table->defaultOffset, "default");
        return;
    }
    const UnlinkedSimpleJumpTable *table = &code->unlinkedSwitchJumpTables[index];
    if (table->isList && table->size % 2) {
        fail(v, "incomplete case in jump table %u", index);
        return;
    }
    for (uint32_t k = table->isList; k < table->size; k += 1 + table->isList)
        if (table->branchOffsets[k])
            validateJump(v, table->branchOffsets[k], "a case");
    validateJump(v, table->defaultOffset, "default");
}

static bool isFunctionExpression(OpcodeID op) { return op == op_new_func_exp || op == op_new_generator_func_exp || op == op_new_async_func_exp || op == op_new_async_generator_func_exp; }

static uint32_t metadataCount(const UnlinkedMetadataTable *m, OpcodeID op) {
    if (!m || !m->rawBuffer)
        return 0;
    if (!m->isFinalized)
        return ((const uint32_t *)(const void *)m->rawBuffer)[op];
    const uint8_t *offsets = m->rawBuffer + sizeof(MetadataTableLinkingData);
    if (m->hasRecords)
        offsets += (size_t)m->numValueProfiles * sizeof(ValueProfile);
    uint32_t start, end;
    if (m->is32Bit) {
        size_t bytes = (numberOfBytecodesWithMetadata + 1) * sizeof(uint16_t);
        const uint32_t *wide = (const uint32_t *)(const void *)(offsets + ((bytes + 3) & ~(size_t)3));
        start = wide[op];
        end = wide[op + 1];
    } else {
        const uint16_t *narrow = (const uint16_t *)(const void *)offsets;
        start = narrow[op];
        end = narrow[op + 1];
    }
    return (end - start) / opcodeTraits[op].metadataSize;
}

static bool validRegisterRange(const UnlinkedCodeBlock *code, OpcodeID op, const int32_t *o) {
    switch ((int)op) {
    case op_call:
    case op_tail_call:
    case op_construct:
    case op_super_construct:
    case op_call_direct_eval:
    case op_call_ignore_result: {
        unsigned k = op == op_call_ignore_result ? 1 : 2;
        int32_t argc = o[k], argv = o[k + 1];
        return argc > 0 && (uint32_t)argc <= code->numCalleeLocals && argv >= (int64_t)CallFrame_thisArgumentOffset + argc;
    }
    case op_async_iterator_next:
        return !o[4] || o[5] >= 0;
    case op_call_varargs_with_spread:
    case op_new_array:
    case op_new_array_with_spread:
    case op_strcat: {
        unsigned k = op == op_call_varargs_with_spread ? 4 : 1;
        int32_t base = o[k], count = o[k + 1];
        return count >= 0 && (uint32_t)count <= code->numCalleeLocals && (int64_t)base - count + 1 >= INT32_MIN;
    }
    default:
        return true;
    }
}

static void validateInstruction(Validation *v, const JSInstruction *i) {
    const UnlinkedCodeBlock *code = v->code;
    OpcodeID op = (OpcodeID)i->opcodeID;
    if (op < numberOfBytecodesWithMetadata)
        validateIndex(v, (uint32_t)i->metadataID, metadataCount(code->metadata, op), "metadata record");
    if (op == op_save_generator_locals || op == op_restore_generator_locals || op == op_new_array_with_spread || op == op_call_varargs_with_spread) {
        unsigned k = op == op_new_array_with_spread ? 3 : op == op_call_varargs_with_spread ? 6 : 1;
        uint32_t index = (uint32_t)i->operands[k];
        if (index >= code->bitVectorCount) {
            fail(v, "bit vector %u of %u", index, code->bitVectorCount);
            return;
        }
    }
    if (!validRegisterRange(code, op, i->operands)) {
        fail(v, "invalid register range for %s", opcodeTraits[op].name);
        return;
    }
    if (op == op_new_reg_exp) {
        if (!VirtualRegister_isConstant(i->operands[1]))
            fail(v, "regexp source is not a constant");
        else
            validateRegister(v, i->operands[1]);
    }
    for (uint32_t k = 0; k < i->operandCount; k++) {
        uint32_t number = (uint32_t)i->operands[k];
        switch (opcodeTraits[op].operands[k]) {
        case 's':
            if (op == op_call_varargs_with_spread ? k == 3 : k == 4)
                validateRegister(v, i->operands[k]);
            break;
        case 'w':
        case 'x':
            validateDef(v, i->operands[k]);
            break;
        case 'j':
            validateJump(v, UnlinkedCodeBlock_jumpOffset(code, v->offset, i), "a jump");
            break;
        case 'a':
            validateIndex(v, number, code->identifierCount, "identifier");
            break;
        case 'f':
            validateIndex(v, number, isFunctionExpression(op) ? code->functionExprCount : code->functionDeclCount, "function");
            break;
        case 't':
            validateTable(v, op, number);
            break;
        case 'v':
            validateIndex(v, number - 1, code->metadata ? code->metadata->numValueProfiles : 0, "value profile (from 0)");
            break;
        case 'p':
            validateIndex(v, number, usesUnaryArithProfile(op) ? code->unaryArithProfileCount : code->binaryArithProfileCount, "arithmetic profile");
            break;
        }
    }
    UseDefVisitor visitor = { v, validateRegister, validateDef };
    uint32_t steps = opcodeTraits[op].checkpointCount ? opcodeTraits[op].checkpointCount : 1;
    for (uint32_t checkpoint = 0; checkpoint < steps; checkpoint++) {
        computeUsesForBytecodeIndex(code, i, checkpoint, &visitor);
        computeDefsForBytecodeIndex(code, i, checkpoint, &visitor);
    }
    if (op == op_catch || op == op_enter)
        for (uint32_t k = 0; k < code->exceptionHandlerCount; k++)
            if (code->exceptionHandlers[k].start <= v->offset && v->offset < code->exceptionHandlers[k].end)
                fail(v, "%s inside of handler %u", opcodeTraits[op].name, k + 1);
}

bool validateBytecode(const UnlinkedCodeBlock *code, PrintStream *out) {
    Arena arena;
    Arena_begin(&arena);
    Validation v = { .code = code, .out = out, .ok = true };
    v.starts = Arena_allocate(&arena, code->instructionsSize / 8 + 1);
    OpcodeID last = op_enter;
    for (uint32_t offset = v.offset = 0; offset < code->instructionsSize; v.offset = offset) {
        uint8_t first = code->instructions[offset];
        bool isWide = first == op_wide16 || first == op_wide32;
        uint32_t width = first == op_wide16 ? 2 : first == op_wide32 ? 4 : 1;
        uint32_t left = code->instructionsSize - offset;
        uint8_t op = !isWide ? first : left > 1 ? code->instructions[offset + 1] : (uint8_t)op_wide16;
        if (op >= numOpcodeIDs || op == op_wide16 || op == op_wide32) {
            fail(&v, "no instruction has the number %u", op);
            break;
        }
        uint32_t size = isWide + 1 + width * ((uint32_t)strlen(opcodeTraits[op].operands) + (op < numberOfBytecodesWithMetadata));
        if (size > left) {
            fail(&v, "%s is cut off", opcodeTraits[op].name);
            break;
        }
        v.starts[offset / 8] |= (uint8_t)(1 << offset % 8);
        last = (OpcodeID)op;
        offset += size;
    }
    if (v.ok) {
        for (v.offset = 0; v.offset < code->instructionsSize;) {
            JSInstruction i = JSInstructionStream_at(code->instructions, v.offset);
            validateInstruction(&v, &i);
            v.offset += i.size;
        }
        if (!isTerminal(last) && !isThrow(last) && !isUnconditionalBranch(last) && last != op_switch_imm && last != op_switch_char && last != op_switch_string)
            fail(&v, "the program runs off the end behind %s", opcodeTraits[last].name);
        for (uint32_t k = 0; k < code->exceptionHandlerCount; k++) {
            const UnlinkedHandlerInfo *h = &code->exceptionHandlers[k];
            v.offset = h->target;
            if (h->start >= h->end || !isStart(&v, h->start) || (h->end != code->instructionsSize && !isStart(&v, h->end)))
                fail(&v, "handler %u is for [%u, %u)", k + 1, h->start, h->end);
            if (!isStart(&v, h->target) || JSInstructionStream_at(code->instructions, h->target).opcodeID != op_catch)
                fail(&v, "handler %u does not point at a catch", k + 1);
        }
    }
    Arena_end(&arena);
    return v.ok;
}
