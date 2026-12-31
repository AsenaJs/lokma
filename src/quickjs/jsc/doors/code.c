/// Door 3 on the new core, the questions of the library to code (borders/doors.h): what an executable says of itself. In the unit of the engine.
JSCode *js_object_code(const JSObject *function)
{
    if (function->cell.type != JSFunctionType)
        return NULL;
    JSCell *executable = JSFunction_executable((const JSFunction *)(const void *)function);
    return executable && executable->type == FunctionExecutableType ? (JSCode *)(void *)executable : NULL;
}
JSCode *js_function_code(JSValue function) { return js_is_object(function) ? js_object_code((const JSObject *)(const void *)JSValue_asCell(function)) : NULL; }

/// What JSFunctionDef_parseMode() made out of the function kind.
int js_code_kind(const JSCode *code)
{
    if (!code->unlinkedExecutable)
        return JS_FUNC_NORMAL;
    switch ((SourceParseMode)code->unlinkedExecutable->parseMode) {
    case SourceParseMode_NormalFunctionMode: case SourceParseMode_GetterMode: case SourceParseMode_SetterMode: case SourceParseMode_MethodMode: case SourceParseMode_ArrowFunctionMode:
    case SourceParseMode_ProgramMode: case SourceParseMode_ModuleAnalyzeMode: case SourceParseMode_ModuleEvaluateMode: case SourceParseMode_ClassFieldInitializerMode:
    case SourceParseMode_ClassStaticBlockMode:
        return JS_FUNC_NORMAL;
    case SourceParseMode_GeneratorBodyMode: case SourceParseMode_GeneratorWrapperFunctionMode: case SourceParseMode_GeneratorWrapperMethodMode:
        return JS_FUNC_GENERATOR;
    case SourceParseMode_AsyncFunctionBodyMode: case SourceParseMode_AsyncArrowFunctionBodyMode: case SourceParseMode_AsyncFunctionMode: case SourceParseMode_AsyncMethodMode:
    case SourceParseMode_AsyncArrowFunctionMode:
        return JS_FUNC_ASYNC;
    case SourceParseMode_AsyncGeneratorBodyMode: case SourceParseMode_AsyncGeneratorWrapperFunctionMode: case SourceParseMode_AsyncGeneratorWrapperMethodMode:
        return JS_FUNC_ASYNC_GENERATOR;
    }
    abort();
}
/// What an arrow function may use is the affair of the function around it; the generator has written it into the code (evalAllows).
bool js_code_is(const JSCode *code, JSCodeFlag flag)
{
    const UnlinkedFunctionExecutable *u = code->unlinkedExecutable;
    if (!u) {
        const UnlinkedCodeBlock *program = code->unlinkedCodeBlock;
        return flag == JSCodeFlag_strict ? program->isStrict : flag == JSCodeFlag_builtin && program->isBuiltinFunction;
    }
    const uint8_t allows = u->unlinkedCodeBlockForCall ? u->unlinkedCodeBlockForCall->evalAllows : 0;
    switch (flag) {
    case JSCodeFlag_strict: return u->isStrict;
    case JSCodeFlag_builtin: return u->isBuiltinFunction;
    case JSCodeFlag_prototype: return u->constructAbility == ConstructAbility_CanConstruct && u->constructorKind == ConstructorKind_None;
    case JSCodeFlag_derivedConstructor: return u->constructorKind == ConstructorKind_Extends;
    case JSCodeFlag_mayUseSuperProperty:
        return allows & EvalAllows_SuperProperty || u->superBinding || u->constructorKind != ConstructorKind_None;
    case JSCodeFlag_mayUseNewTarget: return allows & EvalAllows_NewTarget;
    case JSCodeFlag_mayUseSuperCall: return allows & EvalAllows_SuperCall;
    case JSCodeFlag_mayUseArguments: return allows & EvalAllows_Arguments;
    }
    abort();
}

JSAtom js_code_name(const JSCode *code) { return code->unlinkedExecutable ? code->unlinkedExecutable->ecmaName : JS_ATOM__eval_; }
JSAtom js_code_file(const JSCode *code) { return ScriptExecutable_sourceURL(code); }
static const JSSourceText *js_code_source(const JSCode *code) { return code->unlinkedExecutable ? code->unlinkedExecutable->source.text : code->unlinkedCodeBlock->sourceText; }
JSAtom js_code_script(const JSCode *code)
{
    const JSSourceText *text = js_code_source(code);
    return text && text->script != JS_ATOM_NULL ? text->script : js_code_file(code);
}
int js_code_line(const JSCode *code) { return code->unlinkedExecutable ? code->unlinkedExecutable->source.line : 1; }
int js_code_column(const JSCode *code) { return code->unlinkedExecutable ? code->unlinkedExecutable->source.column : 1; }
JSGlobalObject *js_code_realm(const JSCode *code) { return code->realm; }

const char *js_code_whole_text(const JSCode *code, size_t *length)
{
    const JSSourceText *text = js_code_source(code);
    *length = text ? (size_t)text->len : 0;
    return text ? text->buf : NULL;
}
size_t js_code_text_length(const JSCode *code)
{
    const JSSourceText *text = js_code_source(code);
    return !text ? 0 : code->unlinkedExecutable ? code->unlinkedExecutable->source.end - code->unlinkedExecutable->source.start : (size_t)text->len;
}
const char *js_code_text(const JSCode *code)
{
    const JSSourceText *text = js_code_source(code);
    return !text || !js_code_text_length(code) ? NULL : text->buf + (code->unlinkedExecutable ? code->unlinkedExecutable->source.start : 0);
}
JSValue js_code_text_value(JSGlobalObject *ctx, const JSCode *code)
{
    const char *text = js_code_is(code, JSCodeFlag_builtin) ? NULL : js_code_text(code);
    return text ? JS_NewStringLen(ctx, text, js_code_text_length(code)) : JS_UNDEFINED;
}
int js_code_argument_count(const JSCode *code) { return code->unlinkedExecutable ? (int)code->unlinkedExecutable->parameterCount : 0; }

/// For the sentences of errors: the text that the offsets of ExpressionInfo count in.
bool CodeBlock_sourceText(const CodeBlock *codeBlock, const char **text, size_t *length)
{
    *text = js_code_whole_text(codeBlock->ownerExecutable, length);
    return *text;
}

UnlinkedCodeBlock *js_compiled_listing(JSValue value)
{
    if (!JSValue_isCell(value))
        return NULL;
    JSCell *cell = JSValue_asCell(value);
    if (cell->type == ObjectType && JS_VALUE_GET_TAG(value) == JS_TAG_MODULE) {
        value = WriteBarrier_get(&((JSModuleDef *)(void *)cell)->func_obj);
        if (!JSValue_isCell(value))
            return NULL;
        cell = JSValue_asCell(value);
    }
    switch (cell->type) {
    case ProgramExecutableType:
    case ModuleProgramExecutableType:
    case EvalExecutableType:
    case FunctionExecutableType:
        return js_code_listing((JSCode *)(void *)cell, false);
    case UnlinkedFunctionExecutableType:
        return ((UnlinkedFunctionExecutable *)(void *)cell)->unlinkedCodeBlockForCall;
    case UnlinkedProgramCodeBlockType:
    case UnlinkedModuleProgramCodeBlockType:
    case UnlinkedEvalCodeBlockType:
    case UnlinkedFunctionCodeBlockType:
        return (UnlinkedCodeBlock *)(void *)cell;
    default:
        return NULL;
    }
}

UnlinkedCodeBlock *js_code_listing(const JSCode *code, bool construct)
{
    const UnlinkedFunctionExecutable *function = code->unlinkedExecutable;
    if (!function)
        return construct ? NULL : code->unlinkedCodeBlock;
    return construct ? function->unlinkedCodeBlockForConstruct : function->unlinkedCodeBlockForCall;
}

bool js_listing_expression(UnlinkedCodeBlock *listing, uint32_t offset, ExpressionInfoEntry *entry)
{
    if (!listing || offset >= listing->instructionsSize || !listing->expressionInfo)
        return false;
    Lock_lock(&listing->lock);
    *entry = ExpressionInfo_entryForInstPC(listing->expressionInfo, &listing->lock, offset);
    Lock_unlock(&listing->lock);
    return entry->line != 0;
}
