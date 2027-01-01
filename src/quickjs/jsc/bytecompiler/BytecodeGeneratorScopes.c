/// The names of the generator: which variable lives in a register and which in a scope, and when a scope is made and left. After the scope half of bytecompiler/BytecodeGenerator.cpp
/// (three-clause BSD). Included by BytecodeGenerator.c behind BytecodeGenerator_emitMove(); it is compiled in one unit with the parser.
///
/// JavaScriptCore finds a variable by name in `lexicalScopeStack`. Here resolve_variables() has found it: a variable of the function itself comes as an index, so each index knows its
/// scope and its place there. A variable of an outer function goes by name, as there.
#include "jsc/runtime/SymbolTable.h"

enum { ScopeKind_VarScope = 0, ScopeKind_LexicalScope = 2, ScopeKind_CatchScope = 3, ScopeKind_CatchScopeWithSimpleParameter = 4, ScopeKind_FunctionNameScope = 5 };
enum { PlaceKind_Scope = 1, PlaceKind_Stack = 2, PlaceKind_DirectArgument = 3 };
enum { ResolveKind_GlobalProperty = 0, ResolveKind_ResolvedClosureVar = 4, ResolveKind_GlobalPropertyWithVarInjectionChecks = 6, ResolveKind_Dynamic = 12 };
enum { Initialization_First = 0, Initialization_Const = 1, Initialization_Not = 2, Initialization_ScopedArgument = 3, ResolveMode_DoNotThrow = 1 };

/// The index of a ResolvedVariable_Global: what the instruction does with the name.
enum { GlobalUse_Access = 0, GlobalUse_Initialization = 1, GlobalUse_Declaration = 2 };

static uint32_t GeneratorScopes_pack(const BytecodeGenerator *g, uint32_t resolveKind, uint32_t initialization, uint32_t mode)
{
    return resolveKind | initialization << 10 | mode << 20 | (uint32_t)g->fd->is_strict_mode << 30;
}

/// A variable that somebody else can see lies in a scope, and all of them if the function has a `with`. What the parser itself put on the list is not a name of the program. The parser marks
/// everything that an `eval` can read, but not the variables of strict eval code with an `eval` inside of it.
static bool BytecodeGenerator_isCaptured(const BytecodeGenerator *g, int index)
{
    const JSFunctionDef *fd = g->fd;
    const JSVarDef *v = &fd->vars[index];
    return v->is_captured || ((g->hasWith || (GeneratorScopes_isEvalCode(fd) && fd->is_strict_mode && fd->has_eval_call)) && v->var_name != JS_ATOM_NULL && index != fd->eval_ret_idx && index != fd->this_var_idx && index != fd->new_target_var_idx &&
        index != fd->this_active_func_var_idx && index != fd->home_object_var_idx);
}

/// Parameters with expressions are variables of a scope of their own: those of the frame are read once and have no name.
static bool BytecodeGenerator_isParameterCaptured(const BytecodeGenerator *g, int index) { return !g->fd->has_parameter_expressions && (g->fd->args[index].is_captured || g->hasWith); }

static bool BytecodeGenerator_isParameterInScope(const BytecodeGenerator *g, int index) { return g->argumentsAreShared || BytecodeGenerator_isParameterCaptured(g, index); }

static bool BytecodeGenerator_usesSloppyEval(const BytecodeGenerator *g) { return g->fd->has_eval_call && !g->fd->is_strict_mode; }

/// The objects of the parser for the names that an eval declares. Here the scope of the variables takes them, or the one around the parameters.
static bool JSVarDef_isObjectOfEval(const JSVarDef *v) { return v->var_name == JS_ATOM__var_ || v->var_name == JS_ATOM__arg_var_; }

static uint32_t BytecodeGenerator_resolveType(const BytecodeGenerator *g)
{
    if (g->isLookedUp)
        return ResolveKind_Dynamic;
    Vector_for(&g->lexicalScopeStack, i) {
        const GeneratorScope *s = &g->scopes[g->lexicalScopeStack.data[i]];
        if (s->isWith || (s->kind == ScopeKind_FunctionNameScope && BytecodeGenerator_usesSloppyEval(g)))
            return ResolveKind_Dynamic;
    }
    return g->fd->has_eval_call && !g->fd->is_strict_mode ? ResolveKind_GlobalPropertyWithVarInjectionChecks : ResolveKind_GlobalProperty;
}

/// How many scopes this function has open here that are objects.
static uint32_t BytecodeGenerator_localScopeDepth(const BytecodeGenerator *g)
{
    uint32_t depth = 0;
    Vector_for(&g->lexicalScopeStack, i)
        depth += g->scopes[g->lexicalScopeStack.data[i]].scope != NULL && !(g->fd->module && g->lexicalScopeStack.data[i] == g->varScope);
    return depth;
}

static GeneratorVariable *BytecodeGenerator_variable(BytecodeGenerator *g, bool isArgument, uint32_t index)
{
    return isArgument ? &g->argumentPlaces[index] : &g->variablePlaces[index];
}

/// The place of a name that this function has itself. NULL: it goes by name.
static GeneratorVariable *BytecodeGenerator_ownPlace(BytecodeGenerator *g, ResolvedVariableKind kind, uint32_t index)
{
    if (g->isLookedUp)
        return NULL;
    if (kind <= ResolvedVariable_Argument)
        return g->part == GeneratorPart_Body && !BytecodeGenerator_variable(g, kind == ResolvedVariable_Argument, index)->kind ? NULL : BytecodeGenerator_variable(g, kind == ResolvedVariable_Argument, index);
    return kind == ResolvedVariable_Closure && g->modulePlaces && g->modulePlaces[index].kind == PlaceKind_Scope ? &g->modulePlaces[index] : NULL;
}

static void BytecodeGenerator_addToScope(BytecodeGenerator *g, uint32_t scope, bool isArgument, uint32_t index)
{
    GeneratorScope *s = &g->scopes[scope];
    JSVarDef *v = isArgument ? &g->fd->args[index] : &g->fd->vars[index];
    if (!s->symbolTable && !(s->symbolTable = SymbolTable_create(g->vm, s->kind, g->fd->has_eval_call && !g->fd->is_strict_mode))) {
        g->isStopped = g->isOutOfMemory = true;
        return;
    }
    uint32_t offset = SymbolTable_takeNextScopeOffset(s->symbolTable);
    *BytecodeGenerator_variable(g, isArgument, index) = (GeneratorVariable){ .kind = PlaceKind_Scope, .scope = scope, .offset = offset };
    if (!SymbolTable_set(s->symbolTable, v->var_name, PlaceKind_Scope, offset, v->is_const))
        g->isStopped = g->isOutOfMemory = true;
}

/// instantiateLexicalVariables(): a class scope with private names has its two brands at fixed places in front of everything else.
enum { PrivateClassBrandOffset = 0, PrivateBrandOffset = 1 };
static void BytecodeGenerator_addBrands(BytecodeGenerator *g, uint32_t scope)
{
    GeneratorScope *s = &g->scopes[scope];
    if (s->hasBrands)
        return;
    s->hasBrands = true;
    if (!(s->symbolTable = SymbolTable_create(g->vm, s->kind, g->fd->has_eval_call && !g->fd->is_strict_mode)) ||
        !SymbolTable_set(s->symbolTable, JS_ATOM_Private_class_brand, PlaceKind_Scope, SymbolTable_takeNextScopeOffset(s->symbolTable), true) ||
        !SymbolTable_set(s->symbolTable, JS_ATOM_Private_brand, PlaceKind_Scope, SymbolTable_takeNextScopeOffset(s->symbolTable), true))
        g->isStopped = g->isOutOfMemory = true;
}

static RegisterID *BytecodeGenerator_newBlockScopeVariable(BytecodeGenerator *g)
{
    while (g->calleeLocals.size > g->firstTemporary && !SegmentedVector_last(&g->calleeLocals)->refCount)
        SegmentedVector_removeLast(&g->calleeLocals);
    return RegisterID_ref(BytecodeGenerator_newRegister(g));
}

/// pushLexicalScopeInternal(), the half that writes: a new environment inside of the one that the scope register holds.
static void BytecodeGenerator_emitCreateLexicalEnvironment(BytecodeGenerator *g, uint32_t scope, bool isUnderTDZ)
{
    GeneratorScope *s = &g->scopes[scope];
    RegisterID *table = BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, scope);
    emit(g, op_create_lexical_environment, R(s->scope), R(&g->scopeRegister), R(table), R(BytecodeGenerator_addConstant(g, isUnderTDZ ? GeneratorConstant_Empty : GeneratorConstant_Undefined, 0)));
    BytecodeGenerator_emitMove(g, &g->scopeRegister, s->scope);
    g->last.isValid = false;
}

/// The innermost open scope that is an object goes into the scope register; without one the scope of the function.
static void BytecodeGenerator_restoreScopeRegister(BytecodeGenerator *g)
{
    for (uint32_t i = g->lexicalScopeStack.size; i--;)
        if (g->scopes[g->lexicalScopeStack.data[i]].scope) {
            BytecodeGenerator_emitMove(g, &g->scopeRegister, g->scopes[g->lexicalScopeStack.data[i]].scope);
            g->last.isValid = false;
            return;
        }
    if (g->topLevelScopeRegister)
        BytecodeGenerator_emitMove(g, &g->scopeRegister, g->topLevelScopeRegister);
    else
        emit(g, op_get_scope, R(&g->scopeRegister));
    g->last.isValid = false;
}

/// Registers for what the scope holds, the variables first and then the scope itself.
static void BytecodeGenerator_allocateScope(BytecodeGenerator *g, uint32_t scope)
{
    GeneratorScope *s = &g->scopes[scope];
    if (s->hasRegisters)
        return;
    s->hasRegisters = true;
    if (scope && !s->isWith && scope < (uint32_t)g->fd->scope_count)
        for (int i = 0; i < g->fd->var_count; i++)
            if (g->fd->vars[i].scope_level == (int)scope && !g->variables[i] && g->variablePlaces[i].kind != PlaceKind_Scope)
                g->variables[i] = BytecodeGenerator_newBlockScopeVariable(g);
    if (s->symbolTable || s->isWith)
        s->scope = BytecodeGenerator_newBlockScopeVariable(g);
}

/// The registers go back, unless a place inside of the scope is still to be written.
static void BytecodeGenerator_releaseScope(BytecodeGenerator *g, uint32_t scope)
{
    GeneratorScope *s = &g->scopes[scope];
    if (!s->hasRegisters)
        return;
    for (uint32_t i = 0; i < g->pictures.labelCount; i++)
        if (g->labels[i].isReached && !g->labels[i].isBound && g->pictures.labels[i].position >= s->enter && g->pictures.labels[i].position < s->leave)
            return;
    s->hasRegisters = false;
    for (int i = g->fd->scopes[scope].first; i >= 0 && g->fd->vars[i].scope_level == (int)scope; i = g->fd->vars[i].scope_next)
        if (g->variables[i] && !g->variables[i]->isTemporary && g->variables[i] != &g->thisRegister) {
            RegisterID_deref(g->variables[i]);
            g->variables[i] = NULL;
        }
    RegisterID_deref(s->scope);
    s->scope = NULL;
}

static bool BytecodeGenerator_isLexical(uint32_t mark) { return mark <= JS_MARK_SCOPE_FRESH; }

static bool GeneratorScopes_isClosureMade(const BytecodeGenerator *g, uint32_t from, uint32_t to)
{
    const uint8_t *code = g->fd->byte_code.buf;
    for (; from < to;) {
        int op = code[from];
        if (op == OP_fclosure || op == OP_define_class || op == OP_define_class_computed || op == OP_eval || op == OP_apply_eval)
            return true;
        from += (op == OP_is_undefined ? &short_opcode_info(op) : &opcode_info[op])->size;
    }
    return false;
}

/// prepareLexicalScopeForNextForLoopIteration(): a new environment in the same register, with the old values if `copies`.
static void BytecodeGenerator_prepareLexicalScopeForNextTurn(BytecodeGenerator *g, uint32_t scope, bool copies)
{
    GeneratorScope *s = &g->scopes[scope];
    uint32_t depth = BytecodeGenerator_localScopeDepth(g), count = 0;
    if (!s->scope)
        return;
    RegisterID *values[SymbolTable_scopeSize(s->symbolTable) + 1];
    for (int step = 0; step < 2; step++) {
        count = 0;
        for (int i = 0; copies && i < g->fd->var_count; i++) {
            GeneratorVariable *v = &g->variablePlaces[i];
            if (v->kind != PlaceKind_Scope || v->scope != scope)
                continue;
            JSAtom atom = g->fd->vars[i].var_name;
            uint32_t info = GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Not, ResolveMode_DoNotThrow);
            BytecodeGenerator_resolve(g, ResolvedVariable_Local, i);
            if (!step) {
                values[count] = BytecodeGenerator_newBlockScopeVariable(g);
                emit(g, op_get_from_scope, R(values[count]), R(s->scope), (int32_t)atom, info, depth, v->offset);
            } else {
                emit(g, op_put_to_scope, R(s->scope), (int32_t)atom, R(values[count]), info, VirtualRegister_toConstantIndex(R(BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, scope))), v->offset);
                RegisterID_deref(values[count]);
            }
            count++;
        }
        if (!step) {
            emit(g, op_get_parent_scope, R(&g->scopeRegister), R(s->scope));
            BytecodeGenerator_emitCreateLexicalEnvironment(g, scope, true);
        }
    }
    g->last.isValid = false;
}

static void BytecodeGenerator_pushLexicalScope(BytecodeGenerator *g, uint32_t scope, bool isUnderTDZ)
{
    BytecodeGenerator_allocateScope(g, scope);
    Vector_append(g->arena, &g->lexicalScopeStack, scope);
    if (g->scopes[scope].scope)
        BytecodeGenerator_emitCreateLexicalEnvironment(g, scope, isUnderTDZ);
}

/// emitPushWithScope()
static void BytecodeGenerator_pushWithScope(BytecodeGenerator *g, uint32_t variable, RegisterID *object)
{
    uint32_t scope = g->fd->vars[variable].scope_level;
    BytecodeGenerator_resolve(g, ResolvedVariable_Local, variable);
    BytecodeGenerator_allocateScope(g, scope);
    *HashMap_add(g->arena, &g->resolvedAt, g->codeBlock.writer.position, 0, NULL) = g->resolved.size - 1;
    emit(g, op_push_with_scope, R(g->scopes[scope].scope), R(&g->scopeRegister), R(object));
    BytecodeGenerator_emitMove(g, &g->scopeRegister, g->scopes[scope].scope);
    Vector_append(g->arena, &g->lexicalScopeStack, scope);
    g->last.isValid = false;
}

static bool BytecodeGenerator_isOpen(const BytecodeGenerator *g, uint32_t scope)
{
    Vector_for(&g->lexicalScopeStack, i)
        if (g->lexicalScopeStack.data[i] == scope)
            return true;
    return false;
}

/// What the marks in front of the instruction at `position` ask for.
static void BytecodeGenerator_emitScopeMarks(BytecodeGenerator *g, uint32_t position)
{
    const JSFunctionDef *fd = g->fd;
    uint32_t low = 0, high = fd->mark_count;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if ((uint32_t)fd->marks[middle].pos < position)
            low = middle + 1;
        else
            high = middle;
    }
    bool isJump = fd->byte_code.buf[position] != OP_gosub;
    g->isInitialization = false;
    for (; low < (uint32_t)fd->mark_count && (uint32_t)fd->marks[low].pos == position; low++) {
        uint32_t mark = js_source_mark(fd->marks[low].operand), scope = js_source_mark_value(fd->marks[low].operand);
        g->isInitialization |= mark == JS_MARK_INITIALIZATION;
        if (!BytecodeGenerator_isLexical(mark) || !scope)
            continue;
        GeneratorScope *s = &g->scopes[scope];
        switch ((JSMark)mark) {
        case JS_MARK_SCOPE_ENTER:
            if (!s->isWith && !BytecodeGenerator_isOpen(g, scope))
                BytecodeGenerator_pushLexicalScope(g, scope, true);
            continue;
        case JS_MARK_SCOPE_COPY:
            if (s->isTurned || GeneratorScopes_isClosureMade(g, s->enter, position))
                BytecodeGenerator_prepareLexicalScopeForNextTurn(g, scope, true);
            s->isTurned = true;
            continue;
        case JS_MARK_SCOPE_FRESH:
            BytecodeGenerator_prepareLexicalScopeForNextTurn(g, scope, false);
            continue;
        case JS_MARK_SCOPE_LEAVE:
        case JS_MARK_SCOPE_LEAVE_JUMP:
            if (scope == ARG_SCOPE_INDEX && fd->has_parameter_expressions) {
                if (g->part == GeneratorPart_Body)
                    continue;
                BytecodeGenerator_pushLexicalScope(g, g->varScope, false);
                continue;
            }
            if (!g->lexicalScopeStack.size || Vector_last(&g->lexicalScopeStack) != scope)
                continue;
            Vector_removeLast(&g->lexicalScopeStack);
            if (mark == JS_MARK_SCOPE_LEAVE) {
                if (s->scope) {
                    emit(g, op_get_parent_scope, R(&g->scopeRegister), R(s->isWith ? &g->scopeRegister : s->scope));
                    g->last.isValid = false;
                }
                BytecodeGenerator_releaseScope(g, scope);
            } else
                g->mustRestoreScope |= s->scope != NULL;
            continue;
        default:
            continue;
        }
    }
    if (g->mustRestoreScope && isJump) {
        g->mustRestoreScope = false;
        BytecodeGenerator_restoreScopeRegister(g);
    }
}

/// At a label the scopes are those that are open in the text there, whatever way led to it.
static void BytecodeGenerator_enterScopesOf(BytecodeGenerator *g, uint32_t position)
{
    uint32_t kept = g->outerScopeCount;
    g->mustRestoreScope = false;
    Vector(uint32_t) wanted = { 0 };
    for (uint32_t i = 0; i < g->scopeOrder.size; i++) {
        GeneratorScope *s = &g->scopes[g->scopeOrder.data[i]];
        if (s->enter < position && position <= s->leave)
            Vector_append(g->arena, &wanted, g->scopeOrder.data[i]);
        if (g->scopeOrder.data[i] == ARG_SCOPE_INDEX && g->fd->has_parameter_expressions && g->part != GeneratorPart_Body && position > s->leave) {
            Vector_append(g->arena, &wanted, ARG_SCOPE_INDEX);
            Vector_append(g->arena, &wanted, g->varScope);
        }
    }
    for (uint32_t i = g->lexicalScopeStack.size; i-- > kept;) {
        uint32_t scope = g->lexicalScopeStack.data[i];
        bool isWanted = false;
        Vector_for(&wanted, k)
            isWanted |= wanted.data[k] == scope;
        if (!isWanted && scope < (uint32_t)g->fd->scope_count)
            BytecodeGenerator_releaseScope(g, scope);
    }
    g->lexicalScopeStack.size = kept;
    Vector_for(&wanted, i) {
        BytecodeGenerator_allocateScope(g, wanted.data[i]);
        Vector_append(g->arena, &g->lexicalScopeStack, wanted.data[i]);
    }
}

/// The name of a function expression may be hidden by a variable that an eval made, and in the body a parameter that lies in a scope of its own: both are looked up then.
static bool BytecodeGenerator_isHidden(const BytecodeGenerator *g, ResolvedVariableKind kind, uint32_t index)
{
    if (kind != ResolvedVariable_Local || !BytecodeGenerator_usesSloppyEval(g))
        return false;
    return (int)index == g->fd->func_var_idx || (g->fd->has_parameter_expressions && g->fd->vars[index].scope_level == ARG_SCOPE_INDEX &&
        g->lexicalScopeStack.size && Vector_last(&g->lexicalScopeStack) != ARG_SCOPE_INDEX);
}

static void BytecodeGenerator_getFromScope(BytecodeGenerator *g, uint32_t name, ResolvedVariableKind kind, uint32_t index, JSAtom atom, bool isChecked)
{
    bool wasLookedUp = g->isLookedUp;
    g->isLookedUp |= BytecodeGenerator_isHidden(g, kind, index);
    RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
    uint32_t depth = BytecodeGenerator_localScopeDepth(g);
    BytecodeGenerator_resolve(g, kind, index);
    GeneratorVariable *v = BytecodeGenerator_ownPlace(g, kind, index);
    if (v) {
        if (v->kind == PlaceKind_DirectArgument)
            emit(g, op_get_from_arguments, R(dst), R(g->argumentsRegister), index);
        else
            emit(g, op_get_from_scope, R(dst), R(g->scopes[v->scope].scope), (int32_t)atom, GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Not, 0), depth, v->offset);
    } else {
        uint32_t type = BytecodeGenerator_resolveType(g);
        emit(g, op_resolve_scope, R(dst), R(&g->scopeRegister), (int32_t)atom, type, depth);
        emit(g, op_get_from_scope, R(dst), R(dst), (int32_t)atom, GeneratorScopes_pack(g, type, Initialization_Not, kind == ResolvedVariable_GlobalOrUndefined), depth, 0);
    }
    g->isLookedUp = wasLookedUp;
    if (isChecked)
        emit(g, op_check_tdz, R(dst), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, atom)));
    BytecodeGenerator_push(g, name, dst);
}

/// `import.meta` is a variable of the environment of the module, whoever links the module puts the object there. The module itself reads it by its place, a function inside of it by name.
static void BytecodeGenerator_emitImportMeta(BytecodeGenerator *g, uint32_t name)
{
    enum { ImportMetaOffset = 1 };
    if (!StackPictures_info(&g->pictures, name)->useCount) {
        BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), false);
        return;
    }
    RegisterID *dst = BytecodeGenerator_destination(g, name, NULL), *scope = g->topLevelScopeRegister;
    uint32_t depth = BytecodeGenerator_localScopeDepth(g), type = g->modulePlaces ? ResolveKind_ResolvedClosureVar : BytecodeGenerator_resolveType(g);
    BytecodeGenerator_resolve(g, ResolvedVariable_ImportMeta, 0);
    if (!g->modulePlaces)
        emit(g, op_resolve_scope, R(scope = dst), R(&g->scopeRegister), JS_ATOM_Private_import_meta, type, depth);
    emit(g, op_get_from_scope, R(dst), R(scope), JS_ATOM_Private_import_meta, GeneratorScopes_pack(g, type, Initialization_Not, 0), depth, g->modulePlaces ? ImportMetaOffset : 0);
    BytecodeGenerator_push(g, name, dst);
}

static void BytecodeGenerator_emitDynamicTDZCheck(BytecodeGenerator *g, RegisterID *scope, ResolvedVariableKind kind, uint32_t index, JSAtom atom, uint32_t type, uint32_t depth)
{
    GeneratorLabel *check = Arena_allocate(g->arena, sizeof *check), *done = Arena_allocate(g->arena, sizeof *done);
    RegisterID *isLexical = BytecodeGenerator_newTemporary(g);
    emit(g, op_is_cell_with_type, R(isLexical), R(scope), LexicalEnvironmentType);
    BytecodeGenerator_recordJump(g, emit(g, op_jtrue, R(isLexical), 0), op_jtrue, check);
    emit(g, op_is_cell_with_type, R(isLexical), R(scope), ModuleEnvironmentType);
    BytecodeGenerator_recordJump(g, emit(g, op_jfalse, R(isLexical), 0), op_jfalse, done);
    BytecodeGenerator_bind(g, check);
    BytecodeGenerator_resolve(g, kind, index);
    emit(g, op_get_from_scope, R(isLexical), R(scope), (int32_t)atom, GeneratorScopes_pack(g, type, Initialization_Not, ResolveMode_DoNotThrow), depth, 0);
    emit(g, op_check_tdz, R(isLexical), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, atom)));
    BytecodeGenerator_bind(g, done);
    RegisterID_deref(isLexical);
}

static void BytecodeGenerator_emitPutToScope(BytecodeGenerator *g, RegisterID *value, ResolvedVariableKind kind, uint32_t index, JSAtom atom, bool isChecked, uint32_t initialization, uint32_t mode)
{
    uint32_t depth = BytecodeGenerator_localScopeDepth(g);
    GeneratorVariable *v = BytecodeGenerator_ownPlace(g, kind, index);
    RegisterID *found = !v || isChecked ? BytecodeGenerator_newTemporary(g) : NULL;
    if (v) {
        if (isChecked) {
            BytecodeGenerator_resolve(g, kind, index);
            emit(g, op_get_from_scope, R(found), R(g->scopes[v->scope].scope), (int32_t)atom, GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Not, ResolveMode_DoNotThrow), depth, v->offset);
            emit(g, op_check_tdz, R(found), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, atom)));
        }
        BytecodeGenerator_resolve(g, kind, index);
        if (v->kind == PlaceKind_DirectArgument)
            emit(g, op_put_to_arguments, R(g->argumentsRegister), index, R(value));
        else
            emit(g, op_put_to_scope, R(g->scopes[v->scope].scope), (int32_t)atom, R(value), GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, initialization, mode),
                VirtualRegister_toConstantIndex(R(BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, v->scope))), v->offset);
    } else {
        uint32_t type = BytecodeGenerator_resolveType(g);
        emit(g, op_resolve_scope, R(found), R(&g->scopeRegister), (int32_t)atom, type, depth);
        if (isChecked)
            BytecodeGenerator_emitDynamicTDZCheck(g, found, kind, index, atom, type, depth);
        BytecodeGenerator_resolve(g, kind, index);
        emit(g, op_put_to_scope, R(found), (int32_t)atom, R(value), GeneratorScopes_pack(g, type, initialization, mode), depth, 0);
    }
    RegisterID_deref(found);
}

static void BytecodeGenerator_putToScope(BytecodeGenerator *g, const StackEntry *e, ResolvedVariableKind kind, uint32_t index, JSAtom atom, bool isChecked)
{
    bool isClosure = kind == ResolvedVariable_Closure, wasLookedUp = g->isLookedUp;
    g->isLookedUp |= !g->isInitialization && !g->isInPrologue && BytecodeGenerator_isHidden(g, kind, index);
    bool isFirst = !isChecked && !g->isLookedUp && (isClosure ? g->fd->closure_var[index].is_lexical : kind == ResolvedVariable_Local && g->fd->vars[index].is_lexical);
    bool isConst = isFirst && (isClosure ? g->fd->closure_var[index].is_const : g->fd->vars[index].is_const);
    BytecodeGenerator_emitPutToScope(g, e->reg, kind, index, atom, isChecked, isFirst ? isConst ? Initialization_Const : Initialization_First : g->isInitialization ? Initialization_First : Initialization_Not,
        g->isInPrologue || g->fd->is_strict_mode ? 0 : ResolveMode_DoNotThrow);
    g->isLookedUp = wasLookedUp;
}

static void BytecodeGenerator_emitGetByVal(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, RegisterID *key);
static void BytecodeGenerator_emitPutByVal(BytecodeGenerator *g, RegisterID *base, RegisterID *key, RegisterID *value);
/// What the plain access behind all questions is about. An error or nothing at all stands for a name that only the scopes know.
static NameReference StackCode_plainName(const JSFunctionDef *fd, uint32_t position)
{
    const uint8_t *code = fd->byte_code.buf;
    if (code[position] == OP_undefined)
        position += opcode_info[OP_undefined].size;
    switch (code[position]) {
    case OP_get_loc: case OP_get_loc_check: case OP_put_loc: case OP_put_loc_check: return (NameReference){ ResolvedVariable_Local, get_u16(code + position + 1), 0, false };
    case OP_get_arg: case OP_put_arg: return (NameReference){ ResolvedVariable_Argument, get_u16(code + position + 1), 0, false };
    case OP_get_var_ref: case OP_get_var_ref_check: case OP_put_var_ref: case OP_put_var_ref_check: return (NameReference){ ResolvedVariable_Closure, get_u16(code + position + 1), 0, false };
    case OP_make_loc_ref: return (NameReference){ ResolvedVariable_Local, get_u16(code + position + 5), 0, false };
    case OP_make_arg_ref: return (NameReference){ ResolvedVariable_Argument, get_u16(code + position + 5), 0, false };
    case OP_make_var_ref_ref: return (NameReference){ ResolvedVariable_Closure, get_u16(code + position + 5), 0, false };
    case OP_get_var_undef: return (NameReference){ ResolvedVariable_GlobalOrUndefined, 0, 0, false };
    }
    return (NameReference){ ResolvedVariable_Global, 0, 0, false };
}

static bool BytecodeGenerator_isUninitialized(const BytecodeGenerator *g, const NameReference *n)
{
    if (n->kind == ResolvedVariable_Closure)
        return g->fd->closure_var[n->index].is_lexical;
    return n->kind == ResolvedVariable_Local && g->fd->vars[n->index].is_lexical && !(g->pictures.initialized[n->index / 64] >> n->index % 64 & 1);
}

static RegisterID *BytecodeGenerator_ownRegister(BytecodeGenerator *g, const NameReference *n)
{
    if (n->isLookedUp || n->kind > ResolvedVariable_Argument)
        return NULL;
    if (n->kind == ResolvedVariable_Argument)
        return BytecodeGenerator_isParameterInScope(g, n->index) ? NULL : &g->parameters[n->index];
    return g->variables[n->index];
}

static void BytecodeGenerator_pushUndefined(BytecodeGenerator *g, uint32_t name) { BytecodeGenerator_push(g, name, RegisterID_ref(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0))); }

/// The scope is looked for once, in front of the value: what follows reads from it and writes to it.
static void BytecodeGenerator_pushReference(BytecodeGenerator *g, uint32_t name, NameReference n)
{
    n.isLookedUp |= BytecodeGenerator_isHidden(g, n.kind, n.index);
    g->isLookedUp = n.isLookedUp;
    if (BytecodeGenerator_ownRegister(g, &n) || BytecodeGenerator_ownPlace(g, n.kind, n.index))
        BytecodeGenerator_pushUndefined(g, name);
    else {
        RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_resolve_scope, R(dst), R(&g->scopeRegister), (int32_t)n.name, BytecodeGenerator_resolveType(g), BytecodeGenerator_localScopeDepth(g));
        BytecodeGenerator_push(g, name, dst);
    }
    g->isLookedUp = false;
    *HashMap_add(g->arena, &g->referenceOfName, name, 0, NULL) = g->references.size;
    Vector_append(g->arena, &g->references, n);
    BytecodeGenerator_pushUndefined(g, name + 1);
}

static void BytecodeGenerator_makeReference(BytecodeGenerator *g, uint32_t name, uint32_t position, bool isLookedUp)
{
    NameReference n = StackCode_plainName(g->fd, position);
    n.name = get_u32(g->fd->byte_code.buf + position + 1);
    n.isLookedUp = isLookedUp;
    BytecodeGenerator_pushReference(g, name, n);
}

static const NameReference *BytecodeGenerator_referenceOf(BytecodeGenerator *g, uint32_t name)
{
    uint64_t *found = HashMap_find(&g->referenceOfName, name);
    return found ? &g->references.data[*found] : NULL;
}

/// `scope` holds what resolve_scope gave.
static void BytecodeGenerator_emitGetFromFoundScope(BytecodeGenerator *g, RegisterID *dst, RegisterID *scope, const NameReference *n, uint32_t mode)
{
    g->isLookedUp = n->isLookedUp;
    uint32_t type = BytecodeGenerator_resolveType(g);
    g->isLookedUp = false;
    BytecodeGenerator_resolve(g, n->kind, n->index);
    emit(g, op_get_from_scope, R(dst), R(scope), (int32_t)n->name, GeneratorScopes_pack(g, type, Initialization_Not, mode), BytecodeGenerator_localScopeDepth(g), 0);
    if (BytecodeGenerator_isUninitialized(g, n))
        emit(g, op_check_tdz, R(dst), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, n->name)));
}

static void BytecodeGenerator_emitGetReference(BytecodeGenerator *g, uint32_t name)
{
    StackEntry *scope = &g->stack.data[g->stack.size - 2], *key = scope + 1;
    const NameReference *n = BytecodeGenerator_referenceOf(g, scope->name);
    if (!n) {
        RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitGetByVal(g, dst, scope->reg, key->reg);
        BytecodeGenerator_push(g, name, dst);
        return;
    }
    RegisterID *variable = BytecodeGenerator_ownRegister(g, n);
    if (variable) {
        if (BytecodeGenerator_isUninitialized(g, n))
            emit(g, op_check_tdz, R(variable), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, n->name)));
        BytecodeGenerator_pushRegister(g, name, variable, true);
    } else if (!n->isLookedUp && BytecodeGenerator_ownPlace(g, n->kind, n->index))
        BytecodeGenerator_getFromScope(g, name, n->kind, n->index, n->name, BytecodeGenerator_isUninitialized(g, n));
    else {
        RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitGetFromFoundScope(g, dst, scope->reg, n, 0);
        BytecodeGenerator_push(g, name, dst);
    }
}

static void BytecodeGenerator_emitPutToFoundScope(BytecodeGenerator *g, RegisterID *scope, RegisterID *value, const NameReference *n)
{
    uint32_t depth = BytecodeGenerator_localScopeDepth(g);
    g->isLookedUp = n->isLookedUp;
    uint32_t type = BytecodeGenerator_resolveType(g);
    g->isLookedUp = false;
    if (BytecodeGenerator_isUninitialized(g, n))
        BytecodeGenerator_emitDynamicTDZCheck(g, scope, n->kind, n->index, n->name, type, depth);
    BytecodeGenerator_resolve(g, n->kind, n->index);
    emit(g, op_put_to_scope, R(scope), (int32_t)n->name, R(value), GeneratorScopes_pack(g, type, g->isInitialization ? Initialization_First : Initialization_Not, g->fd->is_strict_mode ? 0 : ResolveMode_DoNotThrow), depth, 0);
}

static void BytecodeGenerator_emitPutReference(BytecodeGenerator *g)
{
    StackEntry value = BytecodeGenerator_pop(g), key = BytecodeGenerator_pop(g), scope = BytecodeGenerator_pop(g);
    const NameReference *n = BytecodeGenerator_referenceOf(g, scope.name);
    RegisterID *variable = n ? BytecodeGenerator_ownRegister(g, n) : NULL;
    if (!n)
        BytecodeGenerator_emitPutByVal(g, scope.reg, key.reg, value.reg);
    else if (variable) {
        if (BytecodeGenerator_isUninitialized(g, n))
            emit(g, op_check_tdz, R(variable), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, n->name)));
        BytecodeGenerator_assign(g, variable, &value);
    } else if (!n->isLookedUp && BytecodeGenerator_ownPlace(g, n->kind, n->index))
        BytecodeGenerator_emitPutToScope(g, value.reg, n->kind, n->index, n->name, BytecodeGenerator_isUninitialized(g, n), Initialization_Not, g->fd->is_strict_mode ? 0 : ResolveMode_DoNotThrow);
    else
        BytecodeGenerator_emitPutToFoundScope(g, scope.reg, value.reg, n);
    RegisterID_deref(value.reg);
    RegisterID_deref(key.reg);
    RegisterID_deref(scope.reg);
}

/// A name behind a `with` or behind the variables of an eval: resolveScope, and what is done with it there. A call gets the scope as its `this`.
static bool BytecodeGenerator_isCalledAsEval(BytecodeGenerator *g, uint32_t name)
{
    uint32_t user = StackPictures_info(&g->pictures, name)->lastUse;
    return user < g->fd->byte_code.size && (g->fd->byte_code.buf[user] == OP_eval || g->fd->byte_code.buf[user] == OP_apply_eval);
}

/// The object of a `with` in which the callee of `eval(...)` was found, for a function that is not the realm's own. NULL without `with`. The caller gives it back.
static RegisterID *BytecodeGenerator_takeEvalScope(BytecodeGenerator *g, uint32_t name)
{
    uint64_t *scope = HashMap_find(&g->evalScopes, name);
    RegisterID *found = scope ? (RegisterID *)(uintptr_t)*scope : NULL;
    if (scope)
        *scope = 0;
    return found;
}

static void BytecodeGenerator_emitNameAccess(BytecodeGenerator *g, const NameAccess *a)
{
    uint32_t name = (a->first + 1) << 3;
    NameReference n = StackCode_plainName(g->fd, a->plain);
    n.name = a->name;
    n.isLookedUp = a->isBehindWith || BytecodeGenerator_isHidden(g, n.kind, n.index);
    StackEntry value = { 0 };
    RegisterID *scope, *dst;
    switch (a->op) {
    case OP_with_make_ref:
        BytecodeGenerator_pushReference(g, name, n);
        return;
    case OP_with_put_var:
        value = BytecodeGenerator_pop(g);
        scope = BytecodeGenerator_newTemporary(g);
        break;
    case OP_with_get_ref: case OP_with_delete_var:
        scope = BytecodeGenerator_destination(g, name, NULL);
        break;
    case OP_with_get_var: case OP_with_get_ref_undef:
        scope = BytecodeGenerator_newTemporary(g);
        break;
    default: abort();
    }
    g->isLookedUp = n.isLookedUp;
    emit(g, op_resolve_scope, R(scope), R(&g->scopeRegister), (int32_t)n.name, BytecodeGenerator_resolveType(g), BytecodeGenerator_localScopeDepth(g));
    g->isLookedUp = false;
    switch (a->op) {
    case OP_with_put_var:
        BytecodeGenerator_emitPutToFoundScope(g, scope, value.reg, &n);
        RegisterID_deref(value.reg);
        break;
    case OP_with_delete_var:
        emit(g, op_del_by_id, R(scope), R(scope), (int32_t)n.name, g->fd->is_strict_mode);
        BytecodeGenerator_push(g, name, scope);
        return;
    case OP_with_get_var:
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitGetFromFoundScope(g, dst, scope, &n, n.kind == ResolvedVariable_GlobalOrUndefined ? ResolveMode_DoNotThrow : 0);
        BytecodeGenerator_push(g, name, dst);
        if (n.name == JS_ATOM_eval && BytecodeGenerator_isCalledAsEval(g, name)) {
            *HashMap_add(g->arena, &g->evalScopes, name, 0, NULL) = (uintptr_t)scope;
            return;
        }
        break;
    case OP_with_get_ref_undef:
        BytecodeGenerator_pushUndefined(g, name);
        dst = BytecodeGenerator_destination(g, name + 1, NULL);
        BytecodeGenerator_emitGetFromFoundScope(g, dst, scope, &n, 0);
        BytecodeGenerator_push(g, name + 1, dst);
        break;
    default:
        BytecodeGenerator_push(g, name, RegisterID_ref(scope));
        dst = BytecodeGenerator_destination(g, name + 1, NULL);
        BytecodeGenerator_emitGetFromFoundScope(g, dst, scope, &n, 0);
        BytecodeGenerator_push(g, name + 1, dst);
    }
    RegisterID_deref(scope);
}

/// `arguments` of sloppy code with simple parameters shares them: in the scope if one of them is captured, else in the object itself. In all other code it is a copy.
static void BytecodeGenerator_emitCreateArguments(BytecodeGenerator *g)
{
    if (!g->argumentsAreShared)
        emit(g, op_create_cloned_arguments, R(g->argumentsRegister));
    else if (g->argumentsAreScoped)
        emit(g, op_create_scoped_arguments, R(g->argumentsRegister), R(g->scopes[g->varScope].scope));
    else
        emit(g, op_create_direct_arguments, R(g->argumentsRegister));
    g->last.isValid = false;
}

/// The numbers of CodeType (executable.h), which this unit cannot include.
static uint8_t BytecodeGenerator_codeType(const JSFunctionDef *fd)
{
    enum { Global, Eval, Function, Module };
    return !fd->is_eval ? Function : fd->module ? Module : fd->eval_type == JS_EVAL_TYPE_GLOBAL ? Global : Eval;
}

static const JSGlobalVar *GeneratorScopes_declaration(const JSFunctionDef *fd, JSAtom name)
{
    for (int i = 0; i < fd->global_var_count; i++)
        if (fd->global_vars[i].var_name == name)
            return &fd->global_vars[i];
    return NULL;
}

/// The first name with this spelling, as the parser finds it.
static uint32_t GeneratorScopes_moduleVariable(const JSFunctionDef *fd, JSAtom name)
{
    uint32_t i = 0;
    while (i < fd->closure_var_count && fd->closure_var[i].var_name != name)
        i++;
    return i;
}

/// lookUpVarKind() for each name of a module: exported, captured and namespaces live in its environment, the others in registers. These become variables of the function here, in the stack code
/// too, before anybody reads it. Imported names have no place, whoever links the module finds them by name. False: no memory.
static bool BytecodeGenerator_placeModuleVariables(BytecodeGenerator *g)
{
    enum { ToLocal_none = -1 };
    JSFunctionDef *fd = g->fd;
    if (!fd->module)
        return true;
    int32_t *locals = Arena_allocate(g->arena, (fd->closure_var_count + 1) * sizeof *locals);
    bool *isFunction = Arena_allocate(g->arena, (fd->closure_var_count + 1) * sizeof *isFunction);
    g->modulePlaces = Arena_allocate(g->arena, (fd->closure_var_count + 1) * sizeof *g->modulePlaces);
    for (int i = 0; i < fd->closure_var_count; i++) {
        locals[i] = ToLocal_none;
        g->modulePlaces[i].kind = fd->closure_var[i].closure_type != JS_CLOSURE_MODULE_DECL ? 0 : fd->closure_var[i].is_captured || fd->has_eval_call ? PlaceKind_Scope : PlaceKind_Stack;
    }
    for (int i = 0; i < fd->module->import_entries_count; i++)
        if (g->modulePlaces[fd->module->import_entries[i].var_idx].kind)
            g->modulePlaces[fd->module->import_entries[i].var_idx].kind = PlaceKind_Scope;
    for (int i = 0; i < fd->module->export_entries_count; i++) {
        const JSExportEntry *e = &fd->module->export_entries[i];
        if (e->export_type == JS_EXPORT_TYPE_LOCAL)
            g->modulePlaces[e->u.local.var_idx].kind = PlaceKind_Scope;
    }
    for (int i = 0; i < fd->closure_var_count; i++) {
        if (g->modulePlaces[i].kind != PlaceKind_Stack || GeneratorScopes_moduleVariable(fd, fd->closure_var[i].var_name) != (uint32_t)i)
            continue;
        if ((locals[i] = add_var(g->ctx, fd, fd->closure_var[i].var_name)) < 0)
            return false;
        g->modulePlaces[i].offset = locals[i];
        fd->vars[locals[i]].is_lexical = fd->closure_var[i].is_lexical;
        fd->vars[locals[i]].is_const = fd->closure_var[i].is_const;
        const JSGlobalVar *v = GeneratorScopes_declaration(fd, fd->closure_var[i].var_name);
        isFunction[i] = v && v->cpool_idx >= 0;
    }
    for (uint8_t *code = fd->byte_code.buf, *end = code + fd->byte_code.size; code < end; code += opcode_info[*code].size) {
        if (*code == OP_make_var_ref_ref) {
            if (locals[get_u16(code + 5)] != ToLocal_none) {
                put_u16(code + 5, locals[get_u16(code + 5)]);
                *code = OP_make_loc_ref;
            }
            continue;
        }
        if (opcode_info[*code].fmt != OP_FMT_var_ref || locals[get_u16(code + 1)] == ToLocal_none)
            continue;
        bool isMade = isFunction[get_u16(code + 1)];
        put_u16(code + 1, locals[get_u16(code + 1)]);
        switch (*code) {
        case OP_get_var_ref: *code = OP_get_loc; break;
        case OP_put_var_ref: *code = OP_put_loc; break;
        case OP_set_var_ref: *code = OP_set_loc; break;
        case OP_get_var_ref_check: *code = isMade ? OP_get_loc : OP_get_loc_check; break;
        case OP_put_var_ref_check: *code = isMade ? OP_put_loc : OP_put_loc_check; break;
        case OP_put_var_ref_check_init: *code = OP_put_loc_check_init; break;
        default: abort();
        }
    }
    return true;
}

/// The table of the environment of a module. Its first name is the one under which whoever links the module keeps the namespace object.
static void BytecodeGenerator_createModuleEnvironment(BytecodeGenerator *g)
{
    const JSFunctionDef *fd = g->fd;
    GeneratorScope *s = &g->scopes[g->varScope];
    if (!s->symbolTable && !(s->symbolTable = SymbolTable_create(g->vm, ScopeKind_LexicalScope, false))) {
        g->isStopped = g->isOutOfMemory = true;
        return;
    }
    s->scope = g->topLevelScopeRegister;
    s->hasRegisters = true;
    bool isGood = SymbolTable_set(s->symbolTable, JS_ATOM__star_, PlaceKind_Scope, SymbolTable_takeNextScopeOffset(s->symbolTable), 0);
    if (fd->module->has_import_meta)
        isGood &= SymbolTable_set(s->symbolTable, JS_ATOM_Private_import_meta, PlaceKind_Scope, SymbolTable_takeNextScopeOffset(s->symbolTable), 0);
    for (int i = 0; i < fd->closure_var_count; i++) {
        if (g->modulePlaces[i].kind != PlaceKind_Scope || GeneratorScopes_moduleVariable(fd, fd->closure_var[i].var_name) != (uint32_t)i)
            continue;
        g->modulePlaces[i].scope = g->varScope;
        g->modulePlaces[i].offset = SymbolTable_takeNextScopeOffset(s->symbolTable);
        isGood &= SymbolTable_set(s->symbolTable, fd->closure_var[i].var_name, PlaceKind_Scope, g->modulePlaces[i].offset, fd->closure_var[i].is_const);
    }
    if (!isGood)
        g->isStopped = g->isOutOfMemory = true;
    BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, g->varScope);
    Vector_append(g->arena, &g->lexicalScopeStack, g->varScope);
}

/// Functions in the environment are made by whoever links the module, before any module runs: they stand first in `functionDecls`. The others are made here, behind the dead zones.
static void BytecodeGenerator_initializeModuleVariables(BytecodeGenerator *g)
{
    const JSFunctionDef *fd = g->fd;
    for (int i = 0; i < fd->global_var_count; i++) {
        const JSGlobalVar *v = &fd->global_vars[i];
        if (v->cpool_idx >= 0 && g->modulePlaces[GeneratorScopes_moduleVariable(fd, v->var_name)].kind == PlaceKind_Scope)
            BytecodeGenerator_addFunctionDecl(g, v->cpool_idx);
    }
    for (int i = 0; i < fd->closure_var_count; i++)
        if (g->modulePlaces[i].kind == PlaceKind_Stack && fd->closure_var[i].is_lexical)
            BytecodeGenerator_emitMove(g, g->variables[g->modulePlaces[i].offset], BytecodeGenerator_addConstant(g, GeneratorConstant_Empty, 0));
    for (int i = 0; i < fd->global_var_count; i++) {
        const JSGlobalVar *v = &fd->global_vars[i];
        const GeneratorVariable *place = &g->modulePlaces[GeneratorScopes_moduleVariable(fd, v->var_name)];
        if (v->cpool_idx < 0 || place->kind == PlaceKind_Scope)
            continue;
        emit(g, op_new_func, R(g->variables[place->offset]), R(&g->scopeRegister), v->cpool_idx);
        g->pictures.initialized[place->offset / 64] |= UINT64_C(1) << place->offset % 64;
    }
    g->last.isValid = false;
}

static void BytecodeGenerator_emitResolveScopeForHoistingFuncDeclInEval(BytecodeGenerator *g, RegisterID *dst, JSAtom name)
{
    RegisterID *scope = BytecodeGenerator_newTemporary(g);
    if (g->topLevelScopeRegister)
        BytecodeGenerator_emitMove(g, scope, g->topLevelScopeRegister);
    else
        emit(g, op_get_scope, R(scope));
    emit(g, op_resolve_scope_for_hoisting_func_decl_in_eval, R(dst), R(scope), (int32_t)name);
    RegisterID_deref(scope);
}

/// hoistSloppyModeFunctionIfNecessary() for a program and an eval: the function of a block goes to the variable outside, if nothing stands between them.
static void BytecodeGenerator_putHoistedFunction(BytecodeGenerator *g, JSAtom name)
{
    StackEntry function = BytecodeGenerator_pop(g);
    RegisterID *found = BytecodeGenerator_newTemporary(g);
    GeneratorLabel *isNotVarScope = Arena_allocate(g->arena, sizeof *isNotVarScope);
    BytecodeGenerator_emitResolveScopeForHoistingFuncDeclInEval(g, found, name);
    BytecodeGenerator_recordJump(g, emit(g, op_jstricteq, R(found), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)), 0), op_jstricteq, isNotVarScope);
    BytecodeGenerator_resolve(g, ResolvedVariable_Global, GlobalUse_Declaration);
    emit(g, op_put_to_scope, R(found), (int32_t)name, R(function.reg), GeneratorScopes_pack(g, ResolveKind_Dynamic, Initialization_Not, ResolveMode_DoNotThrow), 0, 0);
    BytecodeGenerator_bind(g, isNotVarScope);
    RegisterID_deref(found);
    RegisterID_deref(function.reg);
}

/// The declarations of a program, a module or an eval. Names are none of the bytecode's business: whoever links the program makes them (ProgramExecutable::initializeGlobalProperties, executeEval,
/// the environment of the module), from BytecodeGenerator_declarations(). The code makes the functions, and in a module not even these. Returns the position behind what the parser wrote for it.
static uint32_t BytecodeGenerator_emitDeclarations(BytecodeGenerator *g, uint32_t position)
{
    const JSFunctionDef *fd = g->fd;
    bool shouldHoistInEval = GeneratorScopes_isEvalCode(fd) && !fd->is_strict_mode;
    RegisterID *topLevelScope = NULL;
    int first = 0, last;

    while (first < fd->mark_count && js_source_mark(fd->marks[first].operand) != JS_MARK_DECLARATIONS)
        first++;
    if (first == fd->mark_count || (uint32_t)fd->marks[first].pos != position || g->areDeclarationsWritten)
        return position;
    g->areDeclarationsWritten = true;
    for (last = first; js_source_mark(fd->marks[last].operand) != JS_MARK_DECLARATIONS_END; last++) { }
    if ((uint32_t)fd->marks[last].pos != position)
        BytecodeGenerator_emitScopeMarks(g, position);
    if (fd->module)
        BytecodeGenerator_initializeModuleVariables(g);
    for (int i = 0; i < fd->global_var_count && !fd->module; i++) {
        const JSGlobalVar *v = &fd->global_vars[i];
        if (v->cpool_idx < 0)
            continue;
        RegisterID *function = BytecodeGenerator_newTemporary(g);
        emit(g, op_new_func, R(function), R(&g->scopeRegister), v->cpool_idx);
        if (!topLevelScope) {
            RegisterID *found = BytecodeGenerator_newTemporary(g);
            if (shouldHoistInEval)
                BytecodeGenerator_emitResolveScopeForHoistingFuncDeclInEval(g, found, v->var_name);
            else {
                BytecodeGenerator_resolve(g, ResolvedVariable_Global, GlobalUse_Declaration);
                emit(g, op_resolve_scope, R(found), R(&g->scopeRegister), (int32_t)v->var_name, BytecodeGenerator_resolveType(g), 0);
            }
            topLevelScope = BytecodeGenerator_newTemporary(g);
            BytecodeGenerator_emitMove(g, topLevelScope, found);
            RegisterID_deref(found);
        }
        BytecodeGenerator_resolve(g, ResolvedVariable_Global, GlobalUse_Declaration);
        emit(g, op_put_to_scope, R(topLevelScope), (int32_t)v->var_name, R(function),
            GeneratorScopes_pack(g, shouldHoistInEval ? ResolveKind_Dynamic : BytecodeGenerator_resolveType(g), Initialization_Not, 0), BytecodeGenerator_localScopeDepth(g), 0);
        RegisterID_deref(function);
    }
    RegisterID_deref(topLevelScope);
    g->last.isValid = false;
    return fd->marks[last].pos;
}

/// The text is compiled against the scope register: all names in reach of it are in scopes. `resolved` keeps the number that the parser gave the scope.
static void BytecodeGenerator_emitCallDirectEval(BytecodeGenerator *g, RegisterID *dst, RegisterID *function, uint32_t argc, int32_t argv, uint32_t scope)
{
    enum { NoLexicallyScopedFeatures = 0, StrictModeLexicallyScopedFeature = 1 };
    BytecodeGenerator_resolve(g, ResolvedVariable_Global, eval_scope_operand_decode(scope));
    *HashMap_add(g->arena, &g->resolvedAt, g->codeBlock.writer.position, 0, NULL) = g->resolved.size - 1;
    emit(g, op_call_direct_eval, R(dst), R(function), (int32_t)argc, argv, R(&g->thisRegister), R(&g->scopeRegister),
        g->fd->is_strict_mode ? StrictModeLexicallyScopedFeature : NoLexicallyScopedFeatures);
}

/// The instructions of the parser that are about names and that no other part knows. False: it is none of these.
static bool BytecodeGenerator_emitNameInstruction(BytecodeGenerator *g, int op, const uint8_t *operands)
{
    if (op == OP_check_define_var)
        return true;
    if (op == OP_return_async && g->fd->module && !g->fd->module->has_tla) {
        StackEntry result = BytecodeGenerator_pop(g);
        emit(g, op_ret, R(result.reg));
        RegisterID_deref(result.reg);
        return true;
    }
    if (op == OP_put_hoisted_var) {
        BytecodeGenerator_putHoistedFunction(g, get_u32(operands));
        return true;
    }
    if (op != OP_put_var_init)
        return false;
    StackEntry e = BytecodeGenerator_pop(g);
    JSAtom name = get_u32(operands);
    const JSGlobalVar *v = GeneratorScopes_declaration(g->fd, name);
    BytecodeGenerator_emitPutToScope(g, e.reg, ResolvedVariable_Global, GlobalUse_Initialization, name, false, v && v->is_const ? Initialization_Const : Initialization_First,
        g->fd->is_strict_mode ? 0 : ResolveMode_DoNotThrow);
    RegisterID_deref(e.reg);
    return true;
}

/// What a `with` statement makes: its scope is open from where its object is stored.
static void BytecodeGenerator_findWithScopes(BytecodeGenerator *g)
{
    JSFunctionDef *fd = g->fd;
    const uint8_t *code = fd->byte_code.buf;
    for (int i = 0; i < fd->var_count; i++)
        if (fd->vars[i].var_name == JS_ATOM__with_)
            g->hasWith = g->scopes[fd->vars[i].scope_level].isWith = true;
    for (uint32_t position = 0; g->hasWith && position < fd->byte_code.size; position += opcode_info[code[position]].size)
        if (code[position] == OP_put_loc && fd->vars[get_u16(code + position + 1)].var_name == JS_ATOM__with_)
            g->scopes[fd->vars[get_u16(code + position + 1)].scope_level].enter = position;
}

/// A scope for names that an eval declares, though it holds none yet.
static void BytecodeGenerator_makeScopeForEval(BytecodeGenerator *g, uint32_t scope)
{
    GeneratorScope *s = &g->scopes[scope];
    if (!s->symbolTable && !(s->symbolTable = SymbolTable_create(g->vm, s->kind, true)))
        g->isStopped = g->isOutOfMemory = true;
}

/// shouldGetArgumentsDotLengthFast(): `arguments` is read only as `arguments.length`, never shadowed, captured, or exposed to `eval` or `with`.
static bool BytecodeGenerator_argumentsLengthOnly(const BytecodeGenerator *g, int arguments)
{
    const JSFunctionDef *fd = g->fd;
    if (arguments < 0 || g->part != GeneratorPart_Whole || fd->is_eval || fd->is_global_var || fd->module || !fd->has_arguments_binding ||
        fd->func_kind != JS_FUNC_NORMAL || fd->has_parameter_expressions || fd->has_eval_call || g->hasWith ||
        BytecodeGenerator_isCaptured(g, arguments) || fd->vars[arguments].func_pool_idx >= 0)
        return false;
    const uint8_t *code = fd->byte_code.buf;
    bool seen = false;
    for (uint32_t pos = 0; pos < fd->byte_code.size;) {
        int op = code[pos];
        const JSOpCode *info = op == OP_is_undefined ? &short_opcode_info(op) : &opcode_info[op];
        if (op == OP_make_loc_ref && get_u16(code + pos + 5) == (uint32_t)arguments)
            return false;
        if (info->fmt == OP_FMT_loc && get_u16(code + pos + 1) == (uint32_t)arguments) {
            if (op != OP_get_loc)
                return false;
            uint32_t next = pos + info->size;
            while (next < fd->byte_code.size && (code[next] == OP_source_loc || code[next] == OP_source_range)) {
                if (HashMap_find(&g->pictures.splits, next))
                    return false;
                next += opcode_info[code[next]].size;
            }
            if (next >= fd->byte_code.size || HashMap_find(&g->pictures.splits, next))
                return false;
            int nextOp = code[next];
            if (nextOp != OP_get_length && (nextOp != OP_get_field || get_u32(code + next + 1) != JS_ATOM_length))
                return false;
            seen = true;
        }
        pos += info->size;
    }
    return seen;
}

/// The constructor for a function: its own names get registers or places in a scope, and the scopes around the body are made. Behind `enter`.
static void BytecodeGenerator_initializeScopes(BytecodeGenerator *g)
{
    JSFunctionDef *fd = g->fd;
    bool isBody = g->part == GeneratorPart_Body, isSimple = !fd->has_parameter_expressions || isBody;
    enum { ParameterVarScope = 0 };
    uint32_t nameScope = fd->scope_count + 1, contextScope = fd->scope_count + 2;
    int arguments = isBody ? -1 : isSimple ? fd->arguments_var_idx : fd->arguments_arg_idx;

    g->varScope = fd->scope_count;
    g->scopes = Arena_allocate(g->arena, (fd->scope_count + 3) * sizeof *g->scopes);
    g->variablePlaces = Arena_allocate(g->arena, (fd->var_count + 1) * sizeof *g->variablePlaces);
    g->argumentPlaces = Arena_allocate(g->arena, (fd->arg_count + 1) * sizeof *g->argumentPlaces);
    for (int i = 0; i < fd->scope_count; i++)
        g->scopes[i] = (GeneratorScope){ .kind = fd->scopes[i].is_catch_pattern ? ScopeKind_CatchScope : ScopeKind_LexicalScope, .enter = UINT32_MAX, .leave = UINT32_MAX };
    for (int i = 0; i < fd->var_count; i++)
        if (fd->vars[i].var_kind == JS_VAR_CATCH)
            g->scopes[fd->vars[i].scope_level].kind = ScopeKind_CatchScopeWithSimpleParameter;
    g->scopes[nameScope].kind = ScopeKind_FunctionNameScope;
    g->scopes[contextScope].kind = ScopeKind_LexicalScope;
    for (int i = 0; i < fd->mark_count; i++) {
        uint32_t mark = js_source_mark(fd->marks[i].operand), scope = js_source_mark_value(fd->marks[i].operand);
        if (mark == JS_MARK_SCOPE_ENTER && scope) {
            g->scopes[scope].enter = fd->marks[i].pos;
            Vector_append(g->arena, &g->scopeOrder, scope);
        } else if (mark == JS_MARK_SCOPE_LEAVE)
            g->scopes[scope].leave = fd->marks[i].pos;
    }
    if (!isSimple)
        g->scopes[ARG_SCOPE_INDEX].enter = 0;
    g->scopes[ParameterVarScope].kind = ScopeKind_VarScope;
    BytecodeGenerator_findWithScopes(g);
    g->argumentsVar = -1;
    if (BytecodeGenerator_argumentsLengthOnly(g, arguments)) {
        g->argumentsLengthOnly = true;
        g->argumentsVar = arguments;
        arguments = -1;
    }
    g->argumentsAreShared = arguments >= 0 && !fd->is_strict_mode && fd->has_simple_parameter_list;
    for (int i = 0; i < fd->arg_count; i++)
        g->argumentsAreScoped |= g->argumentsAreShared && BytecodeGenerator_isParameterCaptured(g, i);
    for (int i = 0; i < fd->arg_count && !isBody; i++) {
        if (BytecodeGenerator_isParameterCaptured(g, i) || g->argumentsAreScoped)
            BytecodeGenerator_addToScope(g, g->varScope, true, i);
        else
            g->argumentPlaces[i].kind = g->argumentsAreShared ? PlaceKind_DirectArgument : PlaceKind_Stack;
    }
    if (g->argumentsAreScoped && !g->isStopped) {
        SymbolTable *table = g->scopes[g->varScope].symbolTable;
        bool isGood = SymbolTable_trySetArgumentsLength(g->vm, table, fd->arg_count);
        for (int i = 0; isGood && i < fd->arg_count; i++)
            isGood = SymbolTable_trySetArgumentOffset(g->vm, table, i, g->argumentPlaces[i].offset);
        g->isStopped |= !isGood;
        g->isOutOfMemory |= !isGood;
    }
    for (int i = 0; i < fd->var_count && !g->isStopped; i++)
        if (fd->vars[i].var_kind >= JS_VAR_PRIVATE_FIELD && fd->vars[i].var_kind <= JS_VAR_PRIVATE_GETTER_SETTER)
            BytecodeGenerator_addBrands(g, fd->vars[i].scope_level);
    for (int i = 0; i < fd->var_count && !g->isStopped; i++) {
        if (g->part != GeneratorPart_Whole && g->parts && g->parts->variables && g->parts->variables[i].owner != GeneratorPart_Whole && g->parts->variables[i].owner != g->part)
            continue;
        if (JSVarDef_isObjectOfEval(&fd->vars[i]) || fd->vars[i].var_name == JS_ATOM__with_ || (g->argumentsLengthOnly && i == g->argumentsVar))
            continue;
        int level = fd->vars[i].scope_level;
        bool isContext = i == fd->this_var_idx || i == fd->new_target_var_idx || i == fd->this_active_func_var_idx || i == fd->home_object_var_idx;
        uint32_t scope = i == fd->func_var_idx ? nameScope : isContext && (!isSimple || fd->is_eval) ? contextScope : level <= 0 || g->scopes[level].enter == UINT32_MAX ? g->varScope : (uint32_t)level;
        if (BytecodeGenerator_isCaptured(g, i))
            BytecodeGenerator_addToScope(g, scope, false, i);
        else if (scope >= g->varScope && i != fd->this_var_idx)
            g->variables[i] = RegisterID_ref(BytecodeGenerator_newRegister(g));
    }
    g->varObject = fd->var_object_idx + 1;
    g->parameterVarObject = fd->arg_var_object_idx + 1;
    bool isDeclaredInto = BytecodeGenerator_usesSloppyEval(g) && !fd->is_eval;
    if (isDeclaredInto && g->part != GeneratorPart_Wrapper)
        BytecodeGenerator_makeScopeForEval(g, g->varScope);
    if (isDeclaredInto && !isSimple)
        BytecodeGenerator_makeScopeForEval(g, ParameterVarScope);
    if (GeneratorScopes_isEvalCode(fd) || fd->module) {
        g->topLevelScopeRegister = RegisterID_ref(BytecodeGenerator_newRegister(g));
        emit(g, op_mov, R(g->topLevelScopeRegister), R(&g->scopeRegister));
    }
    if (arguments >= 0)
        g->argumentsRegister = RegisterID_ref(BytecodeGenerator_newRegister(g));
    if (g->isStopped)
        return;
    if (fd->module)
        BytecodeGenerator_createModuleEnvironment(g);
    if (g->scopes[nameScope].symbolTable)
        BytecodeGenerator_pushLexicalScope(g, nameScope, false);
    if (g->scopes[contextScope].symbolTable)
        BytecodeGenerator_pushLexicalScope(g, contextScope, true);
    if (!isSimple && g->scopes[ParameterVarScope].symbolTable)
        BytecodeGenerator_pushLexicalScope(g, ParameterVarScope, false);
    if (isSimple) {
        if (!fd->module)
            BytecodeGenerator_pushLexicalScope(g, g->varScope, false);
    } else
        BytecodeGenerator_allocateScope(g, g->varScope);
    g->outerScopeCount = g->lexicalScopeStack.size;
    g->firstTemporary = g->calleeLocals.size;
    if (!isSimple)
        BytecodeGenerator_pushLexicalScope(g, ARG_SCOPE_INDEX, true);
    for (int i = 0; isSimple && i < fd->arg_count; i++)
        if (g->argumentPlaces[i].kind == PlaceKind_Scope)
            BytecodeGenerator_emitPutToScope(g, &g->parameters[i], ResolvedVariable_Argument, i, fd->args[i].var_name, false, g->argumentsAreScoped ? Initialization_ScopedArgument : Initialization_Not, 0);
    if (arguments >= 0)
        BytecodeGenerator_emitCreateArguments(g);
}
