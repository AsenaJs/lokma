/// Interpreter::executeEval (interpreter/Interpreter.cpp, three-clause BSD). A strict eval has no names of its own in the scope around it: our parser makes them variables of its text, so no
/// StrictEvalActivation is needed.
#include "EvalExecutable.h"
#include "JSGlobalObject.h"
#include "Interpreter.h"
#include "ExceptionsWanted.h"
#include "JSGlobalObjectWatch.h"
#include "JSSegmentedVariableObject.h"
#include "PropertyMethods.h"
#include "Births.h"

static bool isVarScope(const JSScope *s) { return s->object.cell.type == LexicalEnvironmentType && ((const JSSymbolTableObject *)(const void *)s)->symbolTable->scopeType == SymbolTable_VarScope; }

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

static bool ensureBindingExists(JSGlobalObject *ctx, JSObject *variableObject, JSAtom ident)
{
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_GetOwnProperty;
    bool isThere = JSObject_getOwnPropertySlot(ctx, variableObject, ident, &slot);
    if (!isThere && !VM_fields(JSGlobalObject_vm(ctx))->exception)
        JSObject_put(ctx, variableObject, ident, ValueUndefined, JSValue_fromCell(variableObject), NULL);
    return !VM_fields(JSGlobalObject_vm(ctx))->exception;
}

/// All names are checked before the first one is made. False: an exception.
static bool declare(JSGlobalObject *ctx, const UnlinkedCodeBlock *u, JSScope *scope)
{
    static const FireDetail executed = { "Executed eval, fired VarInjection watchpoint", NULL, false, NULL };
    VM *vm = JSGlobalObject_vm(ctx);
    VMFields *fields = VM_fields(vm);
    JSScope *node = scope;
    while (node->object.cell.type != GlobalObjectType && !isVarScope(node))
        node = node->next;
    JSObject *variableObject = &node->object;
    bool isGlobal = node->object.cell.type == GlobalObjectType;
    if (Structure_isUncacheableDictionary(JSCell_structure(&variableObject->cell)))
        Structure_flattenDictionaryStructure(vm, JSCell_structure(&variableObject->cell), variableObject);
    if (!isGlobal)
        WatchpointSet_fireAll(vm, JSGlobalObject_variables(ctx)->fields.varInjectionWatchpointSet, &executed);
    for (int functions = 0; functions < 2; functions++) {
        for (uint32_t i = 0; i < u->declarationCount; i++) {
            const UnlinkedDeclaration *d = &u->declarations[i];
            if (d->isFunctionHoistingCandidate || d->isFunction != functions)
                continue;
            JSObject *resolved = JSScope_resolveScopeForHoistingFuncDeclInEval(ctx, scope, d->name);
            if (fields->exception)
                return false;
            if (!resolved)
                return throwAbout(ctx, true, "Can't create duplicate variable in eval: '%s'", d->name);
        }
    }
    for (int functions = 1; isGlobal && functions >= 0; functions--) {
        for (uint32_t i = 0; i < u->declarationCount && (functions || !Structure_isStructureExtensible(JSCell_structure(&variableObject->cell))); i++) {
            const UnlinkedDeclaration *d = &u->declarations[i];
            if (d->isFunctionHoistingCandidate || d->isFunction != functions)
                continue;
            bool canDeclare = functions ? JSGlobalObject_canDeclareGlobalFunction(ctx, d->name) : JSGlobalObject_canDeclareGlobalVar(ctx, d->name);
            if (fields->exception)
                return false;
            if (!canDeclare)
                return throwAbout(ctx, false, functions ? "Can't declare global function '%s': property must be either configurable or both writable and enumerable" :
                    "Can't declare global variable '%s': global object must be extensible", d->name);
        }
    }
    for (uint32_t i = 0; i < u->declarationCount; i++) {
        const UnlinkedDeclaration *d = &u->declarations[i];
        if (!d->isFunctionHoistingCandidate)
            continue;
        JSObject *resolved = JSScope_resolveScopeForHoistingFuncDeclInEval(ctx, scope, d->name);
        if (fields->exception)
            return false;
        if (!resolved)
            continue;
        if (!isGlobal) {
            if (!ensureBindingExists(ctx, variableObject, d->name))
                return false;
            continue;
        }
        if (JSGlobalObject_canDeclareGlobalVar(ctx, d->name) && !fields->exception)
            JSGlobalObject_createGlobalVarBinding(ctx, d->name, BindingCreationContext_Eval);
        if (fields->exception)
            return false;
    }
    for (int functions = 1; functions >= 0; functions--) {
        for (uint32_t i = 0; i < u->declarationCount; i++) {
            const UnlinkedDeclaration *d = &u->declarations[i];
            if (d->isFunctionHoistingCandidate || d->isFunction != functions)
                continue;
            if (!isGlobal)
                ensureBindingExists(ctx, variableObject, d->name);
            else if (functions)
                JSGlobalObject_createGlobalFunctionBinding(ctx, d->name, BindingCreationContext_Eval);
            else
                JSGlobalObject_createGlobalVarBinding(ctx, d->name, BindingCreationContext_Eval);
            if (fields->exception)
                return false;
        }
    }
    return true;
}

JSValue Interpreter_executeEval(JSGlobalObject *ctx, FunctionExecutable *eval, JSValue thisValue, JSScope *scope)
{
    VM *vm = JSGlobalObject_vm(ctx);
    if (!VM_isSafeToRecurseSoft(vm)) {
        throwStackOverflowError(ctx);
        return ValueException;
    }
    if (eval->unlinkedCodeBlock->declarationCount && !declare(ctx, eval->unlinkedCodeBlock, scope))
        return ValueException;
    JSScope *previous = ctx->evalCallee->scopeChain;
    JSCallee_setScope(vm, ctx->evalCallee, scope);
    JSValue result = Interpreter_executeCode(eval, ctx->evalCallee, thisValue, NULL, 0, NULL);
    JSCallee_setScope(vm, ctx->evalCallee, previous);
    ensureStillAlive(eval);
    return result;
}
