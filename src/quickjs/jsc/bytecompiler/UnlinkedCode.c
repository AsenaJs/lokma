/// From a parsed function to its cells: what js_create_function() of quickjs-ng does behind resolve_variables(), for the new core. After UnlinkedFunctionExecutable.cpp (generateUnlinkedFunctionCodeBlock),
/// CodeCache.cpp (getUnlinkedGlobalCodeBlock) and the end of BytecodeGenerator::generate (two-clause and three-clause BSD). quickjs-ng parses everything at once, so the inner functions get their
/// bytecode here and not at their first call.
///
/// The unit of the engine includes this file behind the parser. A value that js_create_function() gives is protected once, as a count was: an UnlinkedFunctionExecutable for a function, an
/// UnlinkedCodeBlock for a program, a module or an eval.
#include "code_block.h"
#include "executable.h"
#include "SymbolTable.h"
#include "JSSegmentedVariableObject.h"
#include "CodeSpaces.h"
#include "EvalExecutable.h"
#include "JSFunction.h"

/// What the generator asks an inner function, whose cell is there before the text around it is written.
static const UnlinkedFunctionExecutable *UnlinkedCode_inner(const JSFunctionDef *fd, uint32_t place) { return (const UnlinkedFunctionExecutable *)(const void *)JSValue_asCell(fd->cpool[place]); }
static bool UnlinkedCode_needsHomeObject(const JSFunctionDef *fd, uint32_t place) { return UnlinkedCode_inner(fd, place)->superBinding; }
static JSFunctionKindEnum UnlinkedCode_kind(const JSFunctionDef *fd, uint32_t place)
{
    switch ((SourceParseMode)UnlinkedCode_inner(fd, place)->parseMode) {
    case SourceParseMode_GeneratorBodyMode: case SourceParseMode_GeneratorWrapperFunctionMode: case SourceParseMode_GeneratorWrapperMethodMode: return JS_FUNC_GENERATOR;
    case SourceParseMode_AsyncFunctionBodyMode: case SourceParseMode_AsyncArrowFunctionBodyMode: case SourceParseMode_AsyncFunctionMode: case SourceParseMode_AsyncMethodMode:
    case SourceParseMode_AsyncArrowFunctionMode: return JS_FUNC_ASYNC;
    case SourceParseMode_AsyncGeneratorBodyMode: case SourceParseMode_AsyncGeneratorWrapperFunctionMode: case SourceParseMode_AsyncGeneratorWrapperMethodMode: return JS_FUNC_ASYNC_GENERATOR;
    default: return JS_FUNC_NORMAL;
    }
}
#define BytecodeGenerator_generate BytecodeGenerator_write
#include "jsc/bytecompiler/BytecodeGenerator.c"
#undef BytecodeGenerator_generate

/// Which instruction of the parser the generator could not write, with an exception.
static UnlinkedCodeBlock *throwUnwritten(JSContext *ctx, const char *what, int line)
{
    char text[160];
    snprintf(text, sizeof text, "the generator cannot write this yet: %s (line %d)", what, line);
    JS_ThrowInternalError(ctx, "%s", text);
    return NULL;
}

/// The value of a constant, protected once. ValueException without memory.
static JSValue UnlinkedCode_constant(JSContext *ctx, const BytecodeGenerator *g, const GeneratorConstant *c, SourceCodeRepresentation *representation)
{
    *representation = SourceCodeRepresentation_Other;
    switch (c->kind) {
    case GeneratorConstant_Empty: return ValueEmpty;
    case GeneratorConstant_Undefined: return ValueUndefined;
    case GeneratorConstant_Null: return ValueNull;
    case GeneratorConstant_False: return ValueFalse;
    case GeneratorConstant_True: return ValueTrue;
    case GeneratorConstant_Int:
        *representation = SourceCodeRepresentation_Integer;
        return JSValue_fromInt32(c->value);
    case GeneratorConstant_LinkTime:
        *representation = SourceCodeRepresentation_LinkTimeConstant;
        return JSValue_fromInt32(c->value);
    case GeneratorConstant_BigInt: return JS_NewBigInt64(ctx, c->value);
    case GeneratorConstant_Atom: return JS_AtomToValue(ctx, (JSAtom)c->value);
    case GeneratorConstant_Message: return JS_NewString(ctx, generatorMessages[c->value]);
    case GeneratorConstant_SymbolTable: return js_dup(JSValue_fromCell(g->scopes[c->value].symbolTable));
    case GeneratorConstant_Pool:
        if (JSValue_isDouble(g->fd->cpool[c->value]))
            *representation = SourceCodeRepresentation_Double;
        return js_dup(g->fd->cpool[c->value]);
    case GeneratorConstant_RegExp:
        return js_dup(g->fd->cpool[g->regExps.data[c->value].compiled]);
    case GeneratorConstant_OrderedHashTableSentinel: return js_dup(JSValue_fromCell(VM_orderedHashTableSentinel(ctx->rt)));
    case GeneratorConstant_StandIn:
        throwUnwritten(ctx, "a stand-in", g->fd->line_num);
        return ValueException;
    }
    __builtin_trap();
}

static bool UnlinkedCode_enterConstants(JSContext *ctx, BytecodeGenerator *g, UnlinkedCodeBlock *u)
{
    u->constantRegisters = Arena_allocate(g->arena, (g->constants.size + 1) * sizeof *u->constantRegisters);
    u->constantsSourceCodeRepresentation = Arena_allocate(g->arena, g->constants.size + 1);
    u->constantRegisterCount = 0;
    for (uint32_t i = 0; i < g->constants.size; i++) {
        SourceCodeRepresentation representation;
        JSValue value = UnlinkedCode_constant(ctx, g, SegmentedVector_at(&g->constants, i), &representation);
        if (value == ValueException)
            return false;
        u->constantRegisters[i] = value;
        u->constantsSourceCodeRepresentation[i] = (uint8_t)representation;
        u->constantRegisterCount = i + 1;
    }
    for (uint32_t i = 0; i < u->stringSwitchJumpTableCount; i++) {
        for (uint32_t k = 0; k < u->unlinkedStringSwitchJumpTables[i].size; k++) {
            StringImpl *key = JSAtom_string(ctx->rt, g->switchKeys.data[i][k]);
            if (!key) {
                JS_ThrowOutOfMemory(ctx);
                return false;
            }
            u->unlinkedStringSwitchJumpTables[i].offsetTable[k].key = key;
        }
    }
    return true;
}

/// `body`: what stands at the place GeneratorFunction_Body.
static UnlinkedFunctionExecutable **UnlinkedCode_functions(BytecodeGenerator *g, const uint32_t *places, uint32_t count, UnlinkedFunctionExecutable *body)
{
    UnlinkedFunctionExecutable **functions = Arena_allocate(g->arena, (count + 1) * sizeof *functions);
    for (uint32_t i = 0; i < count; i++)
        functions[i] = places[i] == GeneratorFunction_Body ? body : (UnlinkedFunctionExecutable *)(void *)JSValue_asCell(g->fd->cpool[places[i]]);
    return functions;
}

/// The body of a function that waits, NULL for any other function: no text but the one around it names it.
static UnlinkedFunctionExecutable *UnlinkedFunctionExecutable_body(const UnlinkedFunctionExecutable *u)
{
    const UnlinkedCodeBlock *wrapper = u->unlinkedCodeBlockForCall;
    for (uint32_t i = wrapper->functionExprCount; i--;)
        if (isGeneratorOrAsyncFunctionBodyParseMode(wrapper->functionExprs[i]->parseMode))
            return wrapper->functionExprs[i];
    return NULL;
}

static void UnlinkedCode_enterDeclarations(BytecodeGenerator *g, UnlinkedCodeBlock *u)
{
    const JSFunctionDef *fd = g->fd;
    if (!fd->is_global_var && !fd->module)
        return;
    u->declarations = Arena_allocate(g->arena, (fd->global_var_count + 1) * sizeof *u->declarations);
    for (int i = 0; i < fd->global_var_count; i++) {
        const JSGlobalVar *v = &fd->global_vars[i];
        if (v->var_name == JS_ATOM__default_ && v->cpool_idx >= 0) {
            UnlinkedFunctionExecutable *function = (UnlinkedFunctionExecutable *)UnlinkedCode_inner(fd, (uint32_t)v->cpool_idx);
            if (function->ecmaName == JS_ATOM_empty_string)
                function->ecmaName = JS_DupAtom(g->ctx, JS_ATOM_default);
        }
        u->declarations[u->declarationCount++] = (UnlinkedDeclaration){ .name = v->var_name, .isLexical = v->is_lexical, .isConst = v->is_const, .isFunction = v->cpool_idx >= 0 && (!v->is_lexical || fd->module),
            .isFunctionHoistingCandidate = v->is_hoisting_candidate };
    }
}

static void UnlinkedCode_enterIdentifierSets(BytecodeGenerator *g, UnlinkedCodeBlock *u)
{
    u->constantIdentifierSets = Arena_allocate(g->arena, (g->identifierSets.size + 1) * sizeof *u->constantIdentifierSets);
    u->constantIdentifierSetCount = g->identifierSets.size;
    Vector_for(&g->identifierSets, i) {
        u->constantIdentifierSets[i].names = g->identifierSets.data[i].names;
        u->constantIdentifierSets[i].count = g->identifierSets.data[i].count;
    }
}

/// The body of a method has its name too; one that an assignment gave belongs to the wrapper alone, and the stack of an error shows it.
/// What a function is called and that it is the constructor of a class stands in the text around it: BytecodeGenerator::emitNewFunctionExpression with an ecmaName.
static void UnlinkedCode_nameFunctions(JSContext *ctx, const BytecodeGenerator *g)
{
    for (uint32_t i = 0; i < g->functionNames.size; i++) {
        UnlinkedFunctionExecutable *u = (UnlinkedFunctionExecutable *)(void *)JSValue_asCell(g->fd->cpool[g->functionNames.entries[i].key]);
        bool isMethod = u->parseMode == SourceParseMode_GeneratorWrapperMethodMode || u->parseMode == SourceParseMode_AsyncMethodMode || u->parseMode == SourceParseMode_AsyncGeneratorWrapperMethodMode;
        for (; u; u = isMethod ? UnlinkedFunctionExecutable_body(u) : NULL) {
            JSAtom old = u->ecmaName;
            u->ecmaName = JS_DupAtom(ctx, (JSAtom)g->functionNames.entries[i].value);
            JS_FreeAtom(ctx, old);
        }
    }
    for (uint32_t i = 0; i < g->classConstructors.size; i++) {
        UnlinkedFunctionExecutable *u = (UnlinkedFunctionExecutable *)(void *)JSValue_asCell(g->fd->cpool[g->classConstructors.entries[i].key]);
        ASSERT(u->constructorKind != ConstructorKind_None);
        u->constructAbility = ConstructAbility_CanConstruct;
    }
}

/// What a text parsed later in reach of these names has to know of them: SymbolTableEntry.attributes beside SymbolTableEntry_ReadOnly. The bit of a static private name lies between those and the kind.
enum { SymbolTableEntry_StaticPrivate = 8 };
static void UnlinkedCode_describe(SymbolTable *table, const JSVarDef *v)
{
    SymbolTableEntry *e = SymbolTable_get(table, v->var_name);
    if (e)
        e->attributes |= (v->is_lexical ? SymbolTableEntry_Lexical : 0) | (v->is_static_private ? SymbolTableEntry_StaticPrivate : 0) | (uint8_t)(v->var_kind << SymbolTableEntry_varKindShift);
}
static void UnlinkedCode_describeNames(BytecodeGenerator *g)
{
    for (int i = 0; i < g->fd->var_count; i++)
        if (g->variablePlaces[i].kind == PlaceKind_Scope)
            UnlinkedCode_describe(g->scopes[g->variablePlaces[i].scope].symbolTable, &g->fd->vars[i]);
    for (int i = 0; i < g->fd->closure_var_count && g->modulePlaces; i++) {
        SymbolTableEntry *e = g->modulePlaces[i].kind == PlaceKind_Scope ? SymbolTable_get(g->scopes[g->varScope].symbolTable, g->fd->closure_var[i].var_name) : NULL;
        if (e && g->fd->closure_var[i].is_lexical)
            e->attributes |= SymbolTableEntry_Lexical;
    }
}

/// One text on the arena of the caller; `g` holds what the next part asks of it. NULL with an exception. The cell is protected once.
static UnlinkedCodeBlock *UnlinkedCode_write(BytecodeGenerator *g, UnlinkedFunctionExecutable *body)
{
    JSContext *ctx = g->ctx;
    JSFunctionDef *fd = g->fd;
    JSRuntime *rt = ctx->rt;
    UnlinkedCodeBlock *result = NULL;
    if (!BytecodeGenerator_write(g)) {
        if (g->isOutOfMemory)
            JS_ThrowOutOfMemory(ctx);
        else
            throwUnwritten(ctx, g->pictures.fault ? "stack code that cannot be read" : opcode_info[g->unwritten].name, fd->line_num);
        if (g->unlinkedCodeBlock && g->unlinkedCodeBlock->metadata)
            UnlinkedMetadataTable_deref(g->unlinkedCodeBlock->metadata);
        goto done;
    }
    UnlinkedCodeBlock *u = g->unlinkedCodeBlock;
    u->functionDecls = UnlinkedCode_functions(g, g->functionDecls.data, g->functionDecls.size, NULL);
    u->functionExprs = UnlinkedCode_functions(g, g->functions.data, g->functions.size, body);
    UnlinkedCode_nameFunctions(ctx, g);
    UnlinkedCode_enterDeclarations(g, u);
    UnlinkedCode_describeNames(g);
    u->evalAllows = (fd->new_target_allowed ? EvalAllows_NewTarget : 0) | (fd->super_call_allowed ? EvalAllows_SuperCall : 0) | (fd->super_allowed ? EvalAllows_SuperProperty : 0) |
        (fd->arguments_allowed ? EvalAllows_Arguments : 0);
    UnlinkedCode_enterIdentifierSets(g, u);
    u->expressionInfo = ExpressionInfoEncoder_createExpressionInfo(&g->codeBlock.expressionInfoEncoder);
    bool isGood = UnlinkedCodeBlock_allocateSharedProfiles(u, u->binaryArithProfileCount, u->unaryArithProfileCount) && UnlinkedMetadataTable_finalize(u->metadata);
    if (!isGood)
        JS_ThrowOutOfMemory(ctx);
    if (isGood && UnlinkedCode_enterConstants(ctx, g, u)) {
        u->instructions = JSInstructionStreamWriter_finalize(&g->codeBlock.writer, &u->instructionsSize);
        result = UnlinkedCodeBlock_create(rt, u);
        if (result)
            result->sourceURL = JS_DupAtom(ctx, fd->filename), result->sourceText = fd->parent ? NULL : fd->text, fd->text->ref_count += !fd->parent, Heap_protectCell(rt, &result->cell);
        else
            JS_ThrowOutOfMemory(ctx);
        free(u->instructions);
        u->instructions = g->codeBlock.writer.buffer;
    }
    if (!result) {
        UnlinkedMetadataTable_deref(u->metadata);
        ExpressionInfo_destroy(u->expressionInfo);
    }
    free(u->binaryArithProfiles);
    free(u->unaryArithProfiles);
    free(u->arrayProfiles);
    for (uint32_t i = 0; i < u->constantRegisterCount; i++)
        JS_FreeValueRT(rt, u->constantRegisters[i]);
    for (uint32_t i = 0; i < u->stringSwitchJumpTableCount; i++) {
        for (uint32_t k = 0; k < u->unlinkedStringSwitchJumpTables[i].size; k++) {
            if (u->unlinkedStringSwitchJumpTables[i].offsetTable[k].key)
                StringImpl_deref(rt, u->unlinkedStringSwitchJumpTables[i].offsetTable[k].key);
        }
    }
done:
    Vector_for(&g->ownedNames, i)
        JS_FreeAtom(ctx, g->ownedNames.data[i]);
    for (int i = 0; g->scopes && i < fd->scope_count + 3; i++) {
        if (g->scopes[i].symbolTable)
            SymbolTable_release(rt, g->scopes[i].symbolTable);
    }
    return result;
}

static UnlinkedFunctionExecutable *UnlinkedCode_executable(JSContext *ctx, const JSFunctionDef *fd, UnlinkedCodeBlock *forCall, UnlinkedCodeBlock *forConstruct, bool isBody);

/// NULL with an exception. The cell is protected once. A function that waits is two, the body first: BytecodeGenerator::emitNewGeneratorBodyFunction makes the inner one, which only this text names.
UnlinkedCodeBlock *BytecodeGenerator_generate(JSContext *ctx, JSFunctionDef *fd, CodeSpecializationKind kind)
{
    Arena arena;
    GeneratorParts parts;
    UnlinkedCodeBlock *result = NULL;
    Arena_begin(&arena);
    GeneratorParts_begin(&parts, &arena, fd);
    BytecodeGenerator body = { .ctx = ctx, .fd = fd, .arena = &arena, .vm = ctx->rt, .specializationKind = CodeForCall, .part = GeneratorPart_Body, .parts = &parts };
    BytecodeGenerator g = { .ctx = ctx, .fd = fd, .arena = &arena, .vm = ctx->rt, .specializationKind = kind };
    if (parts.isSplit) {
        UnlinkedCodeBlock *code = UnlinkedCode_write(&body, NULL);
        if (code) {
            UnlinkedFunctionExecutable *executable = UnlinkedCode_executable(ctx, fd, code, NULL, true);
            Heap_unprotectCell(ctx->rt, &code->cell);
            g.part = GeneratorPart_Wrapper;
            g.parts = &parts;
            g.body = &body;
            result = UnlinkedCode_write(&g, executable);
            Heap_unprotectCell(ctx->rt, &executable->cell);
        }
    } else {
        g.part = fd->module && fd->module->has_tla ? GeneratorPart_Body : GeneratorPart_Whole;
        result = UnlinkedCode_write(&g, NULL);
    }
    GeneratorParts_end(&parts, fd);
    Arena_end(&arena);
    return result;
}

static ConstructorKind JSFunctionDef_constructorKind(const JSFunctionDef *fd)
{
    if (fd->func_type == JS_PARSE_FUNC_DERIVED_CLASS_CONSTRUCTOR || fd->is_derived_class_constructor)
        return ConstructorKind_Extends;
    return fd->func_type == JS_PARSE_FUNC_CLASS_CONSTRUCTOR ? ConstructorKind_Base : ConstructorKind_None;
}

static bool JSFunctionDef_canConstruct(const JSFunctionDef *fd) { return fd->func_kind == JS_FUNC_NORMAL && (fd->has_prototype || JSFunctionDef_constructorKind(fd) != ConstructorKind_None); }

/// UnlinkedFunctionExecutable's constructor. It holds a reference on the text of its program.
static UnlinkedFunctionExecutable *UnlinkedCode_executable(JSContext *ctx, const JSFunctionDef *fd, UnlinkedCodeBlock *forCall, UnlinkedCodeBlock *forConstruct, bool isBody)
{
    JSRuntime *rt = ctx->rt;
    Structure *structure = VM_structureForCellType(rt, UnlinkedFunctionExecutableType);
    UnlinkedFunctionExecutable *u = VM_allocateCellFor(rt, structure);
    memset((char *)u + sizeof u->cell, 0, sizeof *u - sizeof u->cell);
    u->parseMode = JSFunctionDef_parseMode(fd, isBody);
    u->constructorKind = JSFunctionDef_constructorKind(fd);
    u->constructAbility = JSFunctionDef_canConstruct(fd) ? ConstructAbility_CanConstruct : ConstructAbility_CannotConstruct;
    u->superBinding = fd->need_home_object || fd->home_object_var_idx >= 0;
    u->isStrict = fd->is_strict_mode;
    u->usesNonSimpleParameterList = !fd->has_simple_parameter_list;
    u->isFunctionExpression = fd->is_func_expr;
    for (const JSFunctionDef *outer = fd; outer; outer = outer->parent)
        u->isInModule |= outer->module != NULL;
    for (int i = 0; i < fd->var_count; i++)
        u->hasCapturedVariables |= fd->vars[i].is_captured;
    u->name = u->ecmaName = fd->func_name == JS_ATOM_NULL ? JS_ATOM_empty_string : fd->func_name;
    JS_DupAtom(ctx, u->name);
    JS_DupAtom(ctx, u->name);
    u->parameterCount = isBody ? JSGeneratorArgument_ResumeMode : fd->arg_count;
    u->functionLength = fd->defined_arg_count;
    u->source.fileName = JS_DupAtom(ctx, fd->filename);
    u->source.line = fd->line_num;
    u->source.column = fd->col_num;
    u->source.start = fd->source ? (uint32_t)(fd->source - fd->text->buf) : 0;
    u->source.end = u->source.start + fd->source_len;
    u->source.text = fd->text;
    fd->text->ref_count++;
    u->unlinkedCodeBlockForCall = forCall;
    u->unlinkedCodeBlockForConstruct = forConstruct;
    JSCell_initialize(&u->cell, structure);
    Heap_protectCell(rt, &u->cell);
    return JSCell_finishCreation(rt, u);
}
void UnlinkedFunctionExecutable_releaseSource(VM *vm, UnlinkedFunctionExecutable *u)
{
    JS_FreeAtomRT(vm, u->name);
    JS_FreeAtomRT(vm, u->ecmaName);
    JS_FreeAtomRT(vm, u->source.fileName);
    js_free_source_text(vm, u->source.text);
}

void UnlinkedCodeBlock_releaseSource(VM *vm, UnlinkedCodeBlock *u)
{
    JS_FreeAtomRT(vm, u->sourceURL);
    js_free_source_text(vm, u->sourceText);
}

/// The chain of variables of each scope, anew: the parser has added some behind the others.
static void JSFunctionDef_linkScopes(JSFunctionDef *fd)
{
    for (int scope = 0; scope < fd->scope_count; scope++)
        fd->scopes[scope].first = -1;
    if (fd->has_parameter_expressions)
        fd->scopes[ARG_SCOPE_INDEX].first = ARG_SCOPE_END;
    for (int i = 0; i < fd->var_count; i++) {
        JSVarDef *v = &fd->vars[i];
        v->scope_next = fd->scopes[v->scope_level].first;
        fd->scopes[v->scope_level].first = i;
    }
    for (int scope = 2; scope < fd->scope_count; scope++) {
        if (fd->scopes[scope].first < 0)
            fd->scopes[scope].first = fd->scopes[fd->scopes[scope].parent].first;
    }
    for (int i = 0; i < fd->var_count; i++) {
        JSVarDef *v = &fd->vars[i];
        if (v->scope_next < 0 && v->scope_level > 1)
            v->scope_next = fd->scopes[fd->scopes[v->scope_level].parent].first;
    }
}

/// The one inner function of `code` with this place in the text, NULL if there is none or several.
static UnlinkedFunctionExecutable *UnlinkedCode_existing(const UnlinkedCodeBlock *code, const JSFunctionDef *fd)
{
    UnlinkedFunctionExecutable *found = NULL;
    uint32_t start = fd->source ? (uint32_t)(fd->source - fd->text->buf) : 0;
    for (uint32_t i = 0; i < code->functionDeclCount + code->functionExprCount; i++) {
        UnlinkedFunctionExecutable *u = i < code->functionDeclCount ? code->functionDecls[i] : code->functionExprs[i - code->functionDeclCount];
        if (u->source.start != start || u->source.end != start + fd->source_len || u->source.text != fd->text || u->parseMode != JSFunctionDef_parseMode(fd, false))
            continue;
        if (found)
            return NULL;
        found = u;
    }
    return found;
}

static JSValue js_create_function(JSContext *ctx, JSFunctionDef *fd);
/// The names of `fd` and of all functions in it, and the cells of these. The variables that a sloppy eval declares go into the scope of the function, as in JavaScriptCore, so the object that
/// the parser wants for them is not made. `existing`: another text of the same function, whose inner functions are taken over. `asksForCells`: false if only the names count.
static bool UnlinkedCode_resolve(JSContext *ctx, JSFunctionDef *fd, const UnlinkedCodeBlock *existing, bool asksForCells)
{
    struct list_head *el, *next;
    if (dbuf_error(&fd->byte_code)) {
        JS_ThrowOutOfMemory(ctx);
        return false;
    }
    JSFunctionDef_linkScopes(fd);
    if (fd->has_eval_call) {
        add_eval_variables(ctx, fd);
        fd->var_object_idx = fd->arg_var_object_idx = -1;
    }
    if (fd->module && add_module_variables(ctx, fd))
        return false;
    list_for_each_safe(el, next, &fd->child_list) {
        JSFunctionDef *inner = list_entry(el, JSFunctionDef, link);
        int place = inner->parent_cpool_idx;
        if (place < 0) {
            JS_ThrowOutOfMemory(ctx);
            return false;
        }
        UnlinkedFunctionExecutable *u = existing ? UnlinkedCode_existing(existing, inner) : NULL;
        if (asksForCells && !u) {
            JSValue function = js_create_function(ctx, inner);
            if (function == ValueException)
                return false;
            fd->cpool[place] = function;
            continue;
        }
        bool isGood = UnlinkedCode_resolve(ctx, inner, NULL, false);
        js_free_function_def(ctx, inner);
        if (!isGood)
            return false;
        if (u)
            fd->cpool[place] = js_dup(JSValue_fromCell(u));
    }
    return !resolve_variables(ctx, fd) && !fd->has_compile_error;
}

/// The text for `new` of an ordinary function waits for the first `new`: UnlinkedFunctionExecutable_generate(). That of a class is made here, for there the one for calls only throws.
static bool JSFunctionDef_hasBothTexts(const JSFunctionDef *fd) { return JSFunctionDef_constructorKind(fd) != ConstructorKind_None; }

/// What an import is called in its own module: the linker finds it by that name.
static void UnlinkedCode_nameImports(JSContext *ctx, const JSFunctionDef *fd)
{
    for (int i = 0; fd->module && i < fd->module->import_entries_count; i++) {
        JSImportEntry *mi = &fd->module->import_entries[i];
        if (mi->local_name == JS_ATOM_NULL)
            mi->local_name = JS_DupAtom(ctx, fd->closure_var[mi->var_idx].var_name);
    }
}

/// Takes `fd` and everything in it.
static JSValue js_create_function(JSContext *ctx, JSFunctionDef *fd)
{
    JSValue result = JS_EXCEPTION;
    if (!UnlinkedCode_resolve(ctx, fd, NULL, true))
        goto done;
    UnlinkedCode_nameImports(ctx, fd);
    UnlinkedCodeBlock *code = BytecodeGenerator_generate(ctx, fd, CodeForCall), *forConstruct = NULL;
    if (!code)
        goto done;
    if (fd->parent) {
        if (!JSFunctionDef_hasBothTexts(fd) || (forConstruct = BytecodeGenerator_generate(ctx, fd, CodeForConstruct)))
            result = JSValue_fromCell(UnlinkedCode_executable(ctx, fd, code, forConstruct, false));
        Heap_unprotectCell(ctx->rt, &code->cell);
        if (forConstruct)
            Heap_unprotectCell(ctx->rt, &forConstruct->cell);
    } else
        result = JSValue_fromCell(code);
done:
    js_free_function_def(ctx, fd);
    return result;
}

/// Adds what the scopes around know of `name`, once: JSScope::collectClosureVariablesUnderTDZ, but only for names that the text says. The variables of the global scopes go by name anyway.
static bool UnlinkedCode_addOuterName(JSContext *ctx, JSFunctionDef *root, JSScope *scope, JSAtom name)
{
    for (; scope; scope = scope->next) {
        JSType type = (JSType)scope->object.cell.type;
        if (type != LexicalEnvironmentType && type != ModuleEnvironmentType)
            continue;
        SymbolTable *table = ((JSSymbolTableObject *)(void *)scope)->symbolTable;
        Lock_lock(&table->lock);
        const SymbolTableEntry *e = SymbolTable_get(table, name);
        uint8_t attributes = e ? e->attributes : 0;
        Lock_unlock(&table->lock);
        JSModuleEnvironment *from;
        uint32_t offset;
        if (!e && type == ModuleEnvironmentType) {
            int isImported = JSModuleEnvironment_resolveImport(ctx, (JSModuleEnvironment *)(void *)scope, name, &from, &offset);
            if (isImported < 0)
                return false;
            if (isImported)
                attributes = SymbolTableEntry_ReadOnly | SymbolTableEntry_Lexical;
            else
                continue;
        } else if (!e)
            continue;
        JSVarDef from_table = { .var_kind = attributes >> SymbolTableEntry_varKindShift, .is_static_private = (attributes & SymbolTableEntry_StaticPrivate) != 0 };
        int index = add_closure_var(ctx, root, JS_CLOSURE_REF, root->closure_var_count, name, attributes & SymbolTableEntry_ReadOnly, attributes & SymbolTableEntry_Lexical,
            (JSVarKindEnum)from_table.var_kind);
        if (index < 0)
            return false;
        set_private_method(&root->closure_var[index], &from_table);
        return true;
    }
    return true;
}
static bool UnlinkedCode_addOuterNames(JSContext *ctx, Arena *arena, HashMap *known, JSFunctionDef *root, const JSFunctionDef *fd, JSScope *scope)
{
    const uint8_t *code = fd->byte_code.buf;
    struct list_head *el;
    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size) {
        switch ((int)opcode_info[code[position]].fmt) {
        case OP_FMT_atom: case OP_FMT_atom_u8: case OP_FMT_atom_u16: case OP_FMT_atom_label_u8: case OP_FMT_atom_label_u16:
            break;
        default:
            continue;
        }
        bool isNew;
        JSAtom name = get_u32(code + position + 1);
        HashMap_add(arena, known, name + UINT64_C(1), 0, &isNew);
        if (isNew && !UnlinkedCode_addOuterName(ctx, root, scope, name))
            return false;
        if (code[position] != OP_scope_put_private_field && code[position] != OP_scope_in_private_field)
            continue;
        HashMap_add(arena, known, (name + UINT64_C(1)) | UINT64_C(1) << 40, 0, &isNew);
        JSAtom setter = isNew ? get_private_setter_name(ctx, name) : JS_ATOM_NULL;
        bool isGood = !isNew || (setter != JS_ATOM_NULL && UnlinkedCode_addOuterName(ctx, root, scope, setter));
        JS_FreeAtom(ctx, setter);
        if (!isGood)
            return false;
    }
    list_for_each(el, &fd->child_list)
        if (!UnlinkedCode_addOuterNames(ctx, arena, known, root, list_entry(el, JSFunctionDef, link), scope))
            return false;
    return true;
}
/// `this` and its kin are asked for without a word of the program.
static bool UnlinkedCode_enterScope(JSContext *ctx, JSFunctionDef *root, JSScope *scope)
{
    static const JSAtom hidden[] = { JS_ATOM_this, JS_ATOM_new_target, JS_ATOM_this_active_func, JS_ATOM_home_object, JS_ATOM_arguments };
    Arena arena;
    HashMap known = { 0 };
    bool isGood = true;
    Arena_begin(&arena);
    for (size_t i = 0; i < sizeof hidden / sizeof *hidden && isGood; i++) {
        HashMap_add(&arena, &known, hidden[i] + UINT64_C(1), 0, NULL);
        isGood = UnlinkedCode_addOuterName(ctx, root, scope, hidden[i]);
    }
    isGood = isGood && UnlinkedCode_addOuterNames(ctx, &arena, &known, root, root, scope);
    Arena_end(&arena);
    return isGood;
}

/// The text around a text that is parsed later: a direct eval, or an ordinary function again. NULL with an exception. Takes a count of `text`.
static JSFunctionDef *UnlinkedCode_newRoot(JSParseState *s, JSSourceText *text, bool isStrict, uint8_t allows)
{
    JSFunctionDef *fd = js_new_function_def(s->ctx, NULL, true, false, s->filename, s->line_num, 1);
    if (!fd) {
        js_free_source_text(s->ctx->rt, text);
        return NULL;
    }
    fd->text = text;
    fd->eval_type = JS_EVAL_TYPE_DIRECT;
    fd->new_target_allowed = allows & EvalAllows_NewTarget;
    fd->super_call_allowed = allows & EvalAllows_SuperCall;
    fd->super_allowed = allows & EvalAllows_SuperProperty;
    fd->arguments_allowed = allows & EvalAllows_Arguments;
    fd->is_strict_mode = isStrict;
    fd->func_name = JS_DupAtom(s->ctx, JS_ATOM__eval_);
    s->cur_func = fd;
    return fd;
}

/// generateUnlinkedFunctionCodeBlock() for `new`: the function is parsed again where it stands. Inner functions keep the cells that the text for calls has. The text for calls is there from the start. NULL with an exception; protected once.
UnlinkedCodeBlock *UnlinkedFunctionExecutable_generate(JSGlobalObject *ctx, UnlinkedFunctionExecutable *u, JSScope *scope, CodeSpecializationKind kind)
{
    JSParseState state, *s = &state;
    JSSourceText *text = u->source.text;
    UnlinkedCodeBlock *result = NULL;
    if (kind != CodeForConstruct) {
        JS_ThrowInternalError(ctx, "a function without code");
        return NULL;
    }
    const char *fileName = JS_AtomToCString(ctx, u->source.fileName);
    if (!fileName)
        return NULL;
    js_parse_init(ctx, s, text->buf, text->len, fileName, u->source.line);
    s->buf_ptr = s->mark = s->eol = s->line_start = (const uint8_t *)text->buf + u->source.start;
    while (s->line_start > s->buf_start && s->line_start[-1] != '\n' && s->line_start[-1] != '\r')
        s->line_start--;
    s->asks_at = (uintptr_t)s->buf_ptr + 0x10000;
    s->columns_at_callee_end = text->script != JS_ATOM_NULL;
    s->is_module = u->isInModule;
    s->allow_html_comments = !u->isInModule;
    text->ref_count++;
    JSFunctionDef *root = UnlinkedCode_newRoot(s, text, u->isStrict, EvalAllows_NewTarget | EvalAllows_Arguments);
    if (!root)
        goto done;
    push_scope(s);
    root->body_scope = root->scope_level;
    if (next_token(s) || js_parse_function_decl(s, JS_PARSE_FUNC_EXPR, JS_FUNC_NORMAL, JS_ATOM_NULL, s->token.ptr, u->source.line, u->source.column))
        goto fail;
    JSFunctionDef *fd = list_entry(root->child_list.next, JSFunctionDef, link);
    fd->is_func_expr = u->isFunctionExpression;
    JSFunctionDef_linkScopes(root);
    if (UnlinkedCode_enterScope(ctx, root, scope) && UnlinkedCode_resolve(ctx, fd, u->unlinkedCodeBlockForCall, true))
        result = BytecodeGenerator_generate(ctx, fd, CodeForConstruct);
fail:
    free_token(s, &s->token);
    js_free_function_def(ctx, root);
done:
    JS_FreeCString(ctx, fileName);
    return result;
}

/// Whether a function around the eval has kept `this` for it. A program and a module keep none.
static bool UnlinkedCode_hasOuterThis(const JSFunctionDef *fd)
{
    for (int i = 0; i < fd->closure_var_count; i++)
        if (fd->closure_var[i].var_name == JS_ATOM_this)
            return true;
    return false;
}
/// generateUnlinkedCodeBlockForDirectEval(). NULL with an exception; protected once.
UnlinkedCodeBlock *UnlinkedCode_generateForDirectEval(JSGlobalObject *ctx, const char *input, size_t length, const UnlinkedCodeBlock *caller, JSScope *scope)
{
    JSParseState state, *s = &state;
    js_parse_init(ctx, s, input, length, "<input>", 1);
    skip_shebang(&s->buf_ptr, s->buf_end);
    s->columns_at_callee_end = true;
    s->allow_html_comments = true;
    JSSourceText *text = js_new_source_text(ctx, input, length);
    JSFunctionDef *fd = text ? UnlinkedCode_newRoot(s, text, caller->isStrict, caller->evalAllows) : NULL;
    if (!fd)
        return NULL;
    text->script = js_running_script(ctx);
    push_scope(s);
    fd->body_scope = fd->scope_level;
    JSValue code = JS_EXCEPTION;
    if (js_parse_program(s) || !UnlinkedCode_enterScope(ctx, fd, scope)) {
        free_token(s, &s->token);
        js_free_function_def(ctx, fd);
    } else {
        fd->has_this_binding = !UnlinkedCode_hasOuterThis(fd);
        code = js_create_function(ctx, fd);
    }
    return code == JS_EXCEPTION ? NULL : (UnlinkedCodeBlock *)(void *)JSValue_asCell(code);
}

/// Takes `fun_obj`.
static JSValue JS_EvalFunctionInternal(JSContext *ctx, JSValue fun_obj, JSValueConst this_obj, CallFrame *caller)
{
    (void)caller;
    if (JS_VALUE_GET_TAG(fun_obj) == JS_TAG_MODULE) {
        JSModuleDef *m = JS_VALUE_GET_PTR(fun_obj);
        JS_FreeValue(ctx, fun_obj);
        return js_create_module_function(ctx, m) < 0 || js_link_module(ctx, m) < 0 ? ValueException : js_evaluate_module(ctx, m);
    }
    UnlinkedCodeBlock *code = (UnlinkedCodeBlock *)(void *)JSValue_asCell(fun_obj);
    JSValue result = code->codeType == EvalCode ? Interpreter_executeEval(ctx, ScriptExecutable_create(ctx, EvalCode, code), this_obj, JSGlobalObject_globalScope(ctx)) :
        Interpreter_executeProgram(ctx, code, this_obj);
    JS_FreeValue(ctx, fun_obj);
    return result;
}

/// A program as an UnlinkedCodeBlock, protected once; it does not run. For the test and for whoever fills an image.
JSValue UnlinkedCode_compileProgram(JSContext *ctx, const char *input, size_t length, const char *fileName)
{
    return __JS_EvalInternal(ctx, ctx->global_obj, input, length, fileName, 1, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY, -1);
}
