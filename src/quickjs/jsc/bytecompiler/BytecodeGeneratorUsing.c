/// `using` and `await using`. After emitPrepareDisposable() and emitUsingBodyScope() of bytecompiler/BytecodeGenerator.cpp (three-clause BSD).
/// A scope with `using` is a `try` with one `finally`. The parser marks it so and keeps three hidden variables of each resource beside each other: the value, its method and, for `await using`,
/// whether the declaration was reached. In the `finally` it says OP_using_dispose_init, the resources from the last one to the first, OP_using_dispose_end.
typedef enum UsingSlot { UsingSlot_Value, UsingSlot_Method, UsingSlot_Reached } UsingSlot;

static void BytecodeGenerator_loadBoolean(BytecodeGenerator *g, RegisterID *dst, bool value)
{
    BytecodeGenerator_emitMove(g, dst, BytecodeGenerator_addConstant(g, value ? GeneratorConstant_True : GeneratorConstant_False, 0));
}

static RegisterID *BytecodeGenerator_newBoolean(BytecodeGenerator *g)
{
    RegisterID *r = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_loadBoolean(g, r, false);
    return r;
}

static void BytecodeGenerator_emitUsingCheck(BytecodeGenerator *g, bool isAsync, uint32_t name)
{
    StackEntry value = BytecodeGenerator_pop(g);
    RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
    RegisterID *arguments[2] = { BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), value.reg };
    BytecodeGenerator_emitLinkTimeCall(g, dst, isAsync ? LinkTimeConstant_getAsyncDisposeMethod : LinkTimeConstant_getDisposeMethod, 2, arguments);
    RegisterID_deref(value.reg);
    BytecodeGenerator_push(g, name, dst);
}

static void BytecodeGenerator_beginDisposal(BytecodeGenerator *g, bool hasAwaitUsing)
{
    FinallyContext *f = BytecodeGenerator_finallyContext(g, Vector_last(&g->stack).name & ~StackName_ReturnAddress);
    GeneratorDisposal *d = &g->disposal;
    GeneratorLabel *afterInit = BytecodeGenerator_newLabel(g);

    *d = (GeneratorDisposal){ .thrownValue = f->thrownValue, .hasAwaitUsing = hasAwaitUsing };
    d->pendingError = BytecodeGenerator_newTemporary(g);
    d->hasError = BytecodeGenerator_newTemporary(g);
    d->disposeThrew = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, d->pendingError, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    BytecodeGenerator_loadBoolean(g, d->hasError, false);
    BytecodeGenerator_loadBoolean(g, d->disposeThrew, false);
    BytecodeGenerator_emitCompletionJump(g, f, op_jnstricteq, CompletionType_Throw, afterInit);
    BytecodeGenerator_emitMove(g, d->pendingError, d->thrownValue);
    BytecodeGenerator_loadBoolean(g, d->hasError, true);
    BytecodeGenerator_bind(g, afterInit);
    if (hasAwaitUsing) {
        d->needsAwait = BytecodeGenerator_newBoolean(g);
        d->hasAwaited = BytecodeGenerator_newBoolean(g);
    }
    d->caughtException = BytecodeGenerator_newTemporary(g);
    d->caughtValue = BytecodeGenerator_newTemporary(g);
    d->suppressedError = BytecodeGenerator_newTemporary(g);
}

static void BytecodeGenerator_jumpIfUndefined(BytecodeGenerator *g, RegisterID *value, bool condition, GeneratorLabel *label)
{
    OpcodeID op = condition ? op_jstricteq : op_jnstricteq;
    BytecodeGenerator_recordJump(g, emit(g, op, R(value), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)), 0), op, label);
}

/// Await(undefined), if a resource without a value wants one and nobody has waited yet.
static void BytecodeGenerator_emitAwaitIfNeeded(BytecodeGenerator *g, bool isLast)
{
    GeneratorDisposal *d = &g->disposal;
    GeneratorLabel *skipAwait = BytecodeGenerator_newLabel(g);
    BytecodeGenerator_emitFormJump(g, op_jfalse, d->needsAwait, skipAwait);
    BytecodeGenerator_emitFormJump(g, op_jtrue, d->hasAwaited, skipAwait);
    RegisterID *nothing = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, nothing, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
    BytecodeGenerator_emitAwaitInto(g, nothing);
    RegisterID_deref(nothing);
    if (!isLast)
        BytecodeGenerator_loadBoolean(g, d->needsAwait, false);
    BytecodeGenerator_bind(g, skipAwait);
}

/// The `catch` around one call: the error becomes the pending one, or a SuppressedError made of it and the one before.
static void BytecodeGenerator_emitSuppressedErrorCatch(BytecodeGenerator *g, GeneratorLabel *catchLabel)
{
    GeneratorDisposal *d = &g->disposal;
    GeneratorLabel *firstError = BytecodeGenerator_newLabel(g), *afterCatch = BytecodeGenerator_newLabel(g);
    FormCall c;

    BytecodeGenerator_bind(g, catchLabel);
    BytecodeGenerator_emitFormJump(g, op_jfalse, d->hasError, firstError);
    BytecodeGenerator_emitMove(g, d->suppressedError, BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, LinkTimeConstant_SuppressedError));
    FormCall_begin(g, &c, 3);
    BytecodeGenerator_emitMove(g, c.slots[1], d->caughtValue);
    BytecodeGenerator_emitMove(g, c.slots[2], d->pendingError);
    BytecodeGenerator_emitMove(g, c.slots[0], d->suppressedError);
    FormCall_reserveFrame(g, &c);
    emit(g, op_construct, R(d->pendingError), R(d->suppressedError), 3, FormCall_stackOffset(&c));
    FormCall_end(&c);
    BytecodeGenerator_emitJump(g, afterCatch);
    BytecodeGenerator_bind(g, firstError);
    BytecodeGenerator_emitMove(g, d->pendingError, d->caughtValue);
    BytecodeGenerator_loadBoolean(g, d->hasError, true);
    BytecodeGenerator_bind(g, afterCatch);
    BytecodeGenerator_loadBoolean(g, d->disposeThrew, true);
}

static void BytecodeGenerator_emitDispose(BytecodeGenerator *g, uint32_t slot, bool isAsync)
{
    GeneratorDisposal *d = &g->disposal;
    GeneratorLabel *skipSlot = BytecodeGenerator_newLabel(g), *catchLabel = BytecodeGenerator_newLabel(g);
    RegisterID *method = g->variables[slot + UsingSlot_Method], *result;
    uint32_t outer = g->coverHandler, handler;

    if (isAsync) {
        d->sawAsync = true;
        BytecodeGenerator_emitFormJump(g, op_jfalse, g->variables[slot + UsingSlot_Reached], skipSlot);
    } else if (d->sawAsync)
        BytecodeGenerator_emitAwaitIfNeeded(g, false);
    if (isAsync) {
        GeneratorLabel *methodDefined = BytecodeGenerator_newLabel(g);
        BytecodeGenerator_jumpIfUndefined(g, method, false, methodDefined);
        BytecodeGenerator_loadBoolean(g, d->needsAwait, true);
        BytecodeGenerator_emitJump(g, skipSlot);
        BytecodeGenerator_bind(g, methodDefined);
    } else
        BytecodeGenerator_jumpIfUndefined(g, method, true, skipSlot);

    BytecodeGenerator_coverUpToHere(g);
    handler = g->handlers.size;
    Vector_append(g->arena, &g->handlers, (GeneratorHandler){ .label = ValueUse_None, .outer = outer, .type = Handler_SynthesizedCatch, .catchLabel = catchLabel,
        .exceptionRegister = R(d->caughtException), .thrownValueRegister = R(d->caughtValue) });
    Vector_append(g->arena, &g->exceptionHandlersToEmit, handler);
    g->coverHandler = handler;
    result = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitCallWith(g, isAsync ? result : NULL, method, g->variables[slot + UsingSlot_Value], NULL);
    if (isAsync) {
        BytecodeGenerator_loadBoolean(g, d->hasAwaited, true);
        BytecodeGenerator_emitAwaitInto(g, result);
    }
    RegisterID_deref(result);
    BytecodeGenerator_emitJump(g, skipSlot);
    BytecodeGenerator_coverUpToHere(g);
    g->coverHandler = outer;
    BytecodeGenerator_emitSuppressedErrorCatch(g, catchLabel);
    BytecodeGenerator_bind(g, skipSlot);
    d->isLastAsync = isAsync;
}

static void BytecodeGenerator_endDisposal(BytecodeGenerator *g)
{
    GeneratorDisposal *d = &g->disposal;
    GeneratorLabel *afterDisposeCheck = BytecodeGenerator_newLabel(g);
    RegisterID *registers[] = { d->suppressedError, d->caughtValue, d->caughtException, d->hasAwaited, d->needsAwait, d->disposeThrew, d->hasError, d->pendingError, d->thrownValue };

    if (d->hasAwaitUsing && d->isLastAsync)
        BytecodeGenerator_emitAwaitIfNeeded(g, true);
    BytecodeGenerator_emitFormJump(g, op_jfalse, d->disposeThrew, afterDisposeCheck);
    emit(g, op_throw, R(d->pendingError));
    BytecodeGenerator_bind(g, afterDisposeCheck);
    for (uint32_t i = 0; i < countof(registers); i++)
        if (registers[i])
            RegisterID_deref(registers[i]);
}
