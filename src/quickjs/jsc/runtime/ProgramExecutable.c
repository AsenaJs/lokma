/// A program from its text to its first instruction. After runtime/ProgramExecutable.cpp, the first and last part of Interpreter::executeProgram (interpreter/Interpreter.cpp) and the texts of
/// runtime/ExceptionHelpers.cpp (two-clause and three-clause BSD). Left out: the short way for a program that is only JSON (JSONP).
#include "JSGlobalObject.h"
#include "Interpreter.h"
#include "ExceptionsWanted.h"
#include "JSGlobalObjectWatch.h"
#include "JSSegmentedVariableObject.h"
#include "PropertyMethods.h"
#include "VMTraps.h"

void JSGlobalObject_addLexicalVariable(VM *vm, JSGlobalObject *ctx, JSAtom ident, bool isConst);
bool JSGlobalObject_hasLexicalVariable(JSGlobalObject *ctx, JSAtom ident);

static bool throwAbout(JSGlobalObject *ctx, bool isSyntaxError, const char *format, JSAtom ident)
{
    const char *name = JS_AtomToCString(ctx, ident);
    if (!name)
        return false;
    if (isSyntaxError)
        JS_ThrowSyntaxError(ctx, format, name);
    else
        JS_ThrowTypeError(ctx, format, name);
    JS_FreeCString(ctx, name);
    return false;
}
static bool throwDuplicate(JSGlobalObject *ctx, JSAtom ident) { return throwAbout(ctx, true, "Can't create duplicate variable: '%s'", ident); }

/// hasRestrictedGlobalProperty: a property of the global object that no declaration may hide.
static bool hasRestrictedGlobalProperty(JSGlobalObject *ctx, JSAtom ident)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    return JSObject_getOwnPropertySlot(ctx, (JSObject *)(void *)JSGlobalObject_cell(ctx), ident, &slot) && slot.attributes & DontDelete;
}

/// A Proxy may stand behind the global object, as in Bun: what follows asks only for own properties.
static bool mayDeclare(VM *vm, JSGlobalObject *ctx, const UnlinkedCodeBlock *u)
{
    VMFields *fields = VM_fields(vm);
    const JSObject *global = (const JSObject *)(const void *)JSGlobalObject_cell(ctx);
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isLexical)
            continue;
        if (JSGlobalObject_hasLexicalVariable(ctx, d->name))
            return throwDuplicate(ctx, d->name);
        bool isRestricted = hasRestrictedGlobalProperty(ctx, d->name);
        if (fields->exception)
            return false;
        if (isRestricted)
            return throwAbout(ctx, true, "Can't create duplicate variable that shadows a global property: '%s'", d->name);
    }
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isLexical && !d->isFunctionHoistingCandidate && JSGlobalObject_hasLexicalVariable(ctx, d->name))
            return throwDuplicate(ctx, d->name);
    }
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isFunction || d->isLexical)
            continue;
        bool canDeclare = JSGlobalObject_canDeclareGlobalFunction(ctx, d->name);
        if (fields->exception)
            return false;
        if (!canDeclare)
            return throwAbout(ctx, false, "Can't declare global function '%s': property must be either configurable or both writable and enumerable", d->name);
    }
    for (uint32_t i = 0; i < u->declarationCount && !Structure_isStructureExtensible(JSCell_structure(&global->cell)); i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (d->isLexical || d->isFunction || d->isFunctionHoistingCandidate)
            continue;
        bool canDeclare = JSGlobalObject_canDeclareGlobalVar(ctx, d->name);
        if (fields->exception)
            return false;
        if (!canDeclare)
            return throwAbout(ctx, false, "Can't declare global variable '%s': global object must be extensible", d->name);
    }
    return true;
}

static bool declare(VM *vm, JSGlobalObject *ctx, const UnlinkedCodeBlock *u)
{
    static const FireDetail shadows = { "Lexical binding shadows an existing global property", NULL, false, NULL };
    VMFields *fields = VM_fields(vm);
    for (uint32_t i = 0; i < u->declarationCount && !u->isStrict; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isFunctionHoistingCandidate || JSGlobalObject_hasLexicalVariable(ctx, d->name))
            continue;
        bool canDeclare = JSGlobalObject_canDeclareGlobalVar(ctx, d->name);
        if (canDeclare && !fields->exception)
            JSGlobalObject_createGlobalVarBinding(ctx, d->name, BindingCreationContext_Global);
        if (fields->exception)
            return false;
    }
    for (int functions = 1; functions >= 0; functions--) {
        for (uint32_t i = 0; i < u->declarationCount; i++) {
            const UnlinkedDeclaration *d = &u->declarations[i];
            if (d->isLexical || d->isFunctionHoistingCandidate || d->isFunction != functions)
                continue;
            if (functions)
                JSGlobalObject_createGlobalFunctionBinding(ctx, d->name, BindingCreationContext_Global);
            else
                JSGlobalObject_createGlobalVarBinding(ctx, d->name, BindingCreationContext_Global);
            if (fields->exception)
                return false;
        }
    }
    bool hasLexical = false;
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isLexical)
            continue;
        JSGlobalObject_addLexicalVariable(vm, ctx, d->name, d->isConst);
        hasLexical = true;
    }
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        WatchpointSet *set = u->declarations[i].isLexical ? JSGlobalObject_getReferencedPropertyWatchpointSet(ctx, u->declarations[i].name) : NULL;
        if (set)
            WatchpointSet_fireAll(vm, set, &shadows);
    }
    if (hasLexical)
        JSGlobalObject_bumpGlobalLexicalBindingEpoch(vm, ctx);
    return true;
}

bool ProgramExecutable_initializeGlobalProperties(VM *vm, JSGlobalObject *ctx, FunctionExecutable *program)
{
    const UnlinkedCodeBlock *u = program->unlinkedCodeBlock;
    ASSERT(program->codeType == GlobalCode);
    if (VM_hasExceptionsAfterHandlingTraps(ctx))
        return false;
    VMTraps_deferTermination(vm);
    bool isDone = mayDeclare(vm, ctx, u) && declare(vm, ctx, u);
    VMTraps_undoDeferTermination(vm, false);
    return isDone;
}

CodeBlock *ProgramExecutable_prepare(VM *vm, JSGlobalObject *ctx, FunctionExecutable *program)
{
    if (!ProgramExecutable_initializeGlobalProperties(vm, ctx, program) || VM_hasPendingTerminationException(vm))
        return NULL;
    JSScope *scope = JSGlobalObject_globalScope(ctx);
    CodeBlock *code = FunctionExecutable_prepareForExecution(ctx, program, NULL, scope, CodeForCall);
    ASSERT(!code || code->numParameters == 1);
    return code;
}

JSValue Interpreter_executeProgram(JSGlobalObject *ctx, UnlinkedCodeBlock *unlinkedCodeBlock, JSValue thisValue)
{
    VM *vm = JSGlobalObject_vm(ctx);
    VM_ENTRY_SCOPE(vm);
    FunctionExecutable *program = ScriptExecutable_create(ctx, GlobalCode, unlinkedCodeBlock);
    if (!VM_isSafeToRecurseSoft(vm)) {
        throwStackOverflowError(ctx);
        return ValueException;
    }
    if (!ProgramExecutable_prepare(vm, ctx, program))
        return ValueException;
    JSCallee_setScope(vm, ctx->globalCallee, JSGlobalObject_globalScope(ctx));
    return Interpreter_executeCode(program, ctx->globalCallee, thisValue, NULL, 0, NULL);
}
