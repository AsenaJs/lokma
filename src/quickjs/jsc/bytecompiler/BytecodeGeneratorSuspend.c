/// Functions that wait: generators and `async`. After emitYieldPoint(), emitYield(), emitAwait(), emitDelegateYield(), the constructor and emitCreateGeneratorObject() of
/// bytecompiler/BytecodeGenerator.cpp (three-clause BSD), and the text that the stock bun prints; NodesCodegen.cpp (LGPL licence) was not opened. Included by BytecodeGenerator.c.
///
/// JavaScriptCore makes two functions of one: the wrapper takes the parameters, makes the generator object and gives it back or, for `async`, calls the body the first time itself; the body is
/// called with the generator, its state, a value and how to go on. The parser of quickjs-ng has one function for both. So the generator writes it twice, up to where the scope of the body
/// begins and from there on, and what the body reads of the wrapper is a captured variable of the wrapper's scope. An `async` function without `await` stays one function.

/// AbstractModuleRecord::Field and the sixth argument of a module that waits; borders/layout.h does not have them yet.
enum { ModuleRecordField_State, ModuleRecordField_Frame, ModuleArgument_Frame = JSGeneratorArgument_ResumeMode + 1 };
/// The place in `functions` that stands for the body of this very function: `body` is its generator.
enum { GeneratorFunction_Body = UINT32_MAX };

static RegisterID *BytecodeGenerator_addInt(BytecodeGenerator *g, int32_t value) { return BytecodeGenerator_addConstant(g, GeneratorConstant_Int, value); }

/// Where an awaited value would be waited for twice: the driver of an async generator does it for the operand of `yield` and for the value of a `return()`.
static bool StackCode_isAwaitOfDriver(const JSFunctionDef *fd, uint32_t position)
{
    return fd->func_kind == JS_FUNC_ASYNC_GENERATOR && fd->byte_code.buf[StackCode_behind(fd, position)] == OP_yield;
}

/// A `finally` that waits for what `await using` has opened.
static bool StackCode_isAwaitingDisposal(const uint8_t *code) { return code[0] == OP_using_dispose_init && code[1]; }

/// How a function is written: in two parts if it is a generator or waits. `split`: where the body begins. Afterwards every variable of the wrapper that the body reads counts as captured;
/// GeneratorParts_end() takes that back, today's engine still reads it.
static void GeneratorParts_begin(GeneratorParts *parts, Arena *arena, JSFunctionDef *fd)
{
    const uint8_t *code = fd->byte_code.buf;
    bool isWaiting = fd->func_kind != JS_FUNC_ASYNC;

    *parts = (GeneratorParts){ .split = UINT32_MAX };
    if (fd->func_kind == JS_FUNC_NORMAL || fd->module)
        return;
    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size)
        isWaiting |= code[position] == OP_await || StackCode_isAwaitingDisposal(code + position);
    if (!isWaiting)
        return;
    for (int i = 0; i < fd->mark_count && parts->split == UINT32_MAX; i++)
        if (js_source_mark(fd->marks[i].operand) == JS_MARK_SCOPE_ENTER && (int)js_source_mark_value(fd->marks[i].operand) == fd->body_scope)
            parts->split = fd->marks[i].pos;
    if (parts->split == UINT32_MAX)
        abort();
    parts->isSplit = true;
    parts->variables = Arena_allocate(arena, (fd->var_count + 1) * sizeof *parts->variables);
    parts->arguments = Arena_allocate(arena, (fd->arg_count + 1) * sizeof *parts->arguments);
    for (int i = 0; i < fd->var_count; i++)
        if (i == fd->this_var_idx || i == fd->new_target_var_idx || i == fd->this_active_func_var_idx || i == fd->home_object_var_idx)
            parts->variables[i].owner = GeneratorPart_Whole;
        else if (i < fd->parameter_var_count || i == fd->arguments_var_idx || i == fd->arguments_arg_idx || i == fd->func_var_idx || i == fd->arg_var_object_idx)
            parts->variables[i].owner = GeneratorPart_Wrapper;
        else
            parts->variables[i].owner = GeneratorPart_Body;
    for (int i = 0; i < fd->arg_count; i++)
        parts->arguments[i].owner = GeneratorPart_Wrapper;
    for (uint32_t position = 0; position < fd->byte_code.size; position += opcode_info[code[position]].size) {
        int format = opcode_info[code[position]].fmt, op = code[position];
        bool isAtom = op == OP_make_loc_ref || op == OP_make_arg_ref;
        GeneratorPartVariable *v = NULL;
        if (format == OP_FMT_loc || op == OP_make_loc_ref)
            v = &parts->variables[get_u16(code + position + 1 + 4 * isAtom)];
        else if (format == OP_FMT_arg || op == OP_make_arg_ref)
            v = &parts->arguments[get_u16(code + position + 1 + 4 * isAtom)];
        if (!v || v->owner == GeneratorPart_Whole)
            continue;
        if (position < parts->split)
            v->owner = GeneratorPart_Wrapper;
        else
            v->isReadByBody = true;
    }
    for (int i = 0; i < fd->var_count; i++) {
        parts->variables[i].wasCaptured = fd->vars[i].is_captured;
        fd->vars[i].is_captured |= parts->variables[i].owner == GeneratorPart_Wrapper && parts->variables[i].isReadByBody;
    }
    for (int i = 0; i < fd->arg_count; i++) {
        parts->arguments[i].wasCaptured = fd->args[i].is_captured;
        fd->args[i].is_captured |= parts->arguments[i].isReadByBody;
    }
}

static void GeneratorParts_end(GeneratorParts *parts, JSFunctionDef *fd)
{
    if (!parts->isSplit)
        return;
    for (int i = 0; i < fd->var_count; i++)
        fd->vars[i].is_captured = parts->variables[i].wasCaptured;
    for (int i = 0; i < fd->arg_count; i++)
        fd->args[i].is_captured = parts->arguments[i].wasCaptured;
}

/// The registers in which the body finds its arguments, and those of a module that waits.
static void BytecodeGenerator_beginBody(BytecodeGenerator *g)
{
    for (int i = 0; i <= ModuleArgument_Frame; i++)
        g->bodyArguments[i] = (RegisterID){ virtualRegisterForArgumentIncludingThis(i), 1, false };
    g->generatorRegister = &g->bodyArguments[JSGeneratorArgument_Generator];
    if (g->fd->module)
        emit(g, op_put_internal_field, R(g->generatorRegister), ModuleRecordField_Frame, R(&g->bodyArguments[ModuleArgument_Frame]));
}

static void BytecodeGenerator_emitEqualityJump(BytecodeGenerator *g, OpcodeID op, RegisterID *value, int32_t expected, GeneratorLabel *label)
{
    BytecodeGenerator_recordJump(g, emit(g, op, R(value), R(BytecodeGenerator_addInt(g, expected)), 0), op, label);
}

static void BytecodeGenerator_emitResumeModeJump(BytecodeGenerator *g, int32_t mode, GeneratorLabel *label)
{
    BytecodeGenerator_emitEqualityJump(g, op_jstricteq, &g->bodyArguments[JSGeneratorArgument_ResumeMode], mode, label);
}

static GeneratorLabel *BytecodeGenerator_newLabel(BytecodeGenerator *g) { return Arena_allocate(g->arena, sizeof(GeneratorLabel)); }

/// What was written since `coverStart` belongs to the handler of this place; from here on somebody else says it.
static void BytecodeGenerator_coverUpToHere(BytecodeGenerator *g)
{
    BytecodeGenerator_cover(g, g->coverStart, g->coverHandler);
    g->coverStart = g->coveredUntil = g->codeBlock.writer.position;
}

/// The body begins with how it is entered: `return()` and `throw()` before the first `next()`.
static void BytecodeGenerator_emitFirstResume(BytecodeGenerator *g)
{
    GeneratorLabel *normalLabel = BytecodeGenerator_newLabel(g), *throwLabel = BytecodeGenerator_newLabel(g);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_NormalMode, normalLabel);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_ThrowMode, throwLabel);
    emit(g, op_ret, R(&g->bodyArguments[JSGeneratorArgument_Value]));
    BytecodeGenerator_bind(g, throwLabel);
    emit(g, op_throw, R(&g->bodyArguments[JSGeneratorArgument_Value]));
    BytecodeGenerator_bind(g, normalLabel);
}

static void BytecodeGenerator_emitYieldPoint(BytecodeGenerator *g, RegisterID *argument, int32_t reason)
{
    uint32_t yieldPointIndex = g->yieldPoints++;
    int32_t state = (int32_t)yieldPointIndex + 1;
    if (g->fd->func_kind == JS_FUNC_ASYNC_GENERATOR)
        state = state << JSAsyncGenerator_reasonShift | reason;
    emit(g, op_put_internal_field, R(g->generatorRegister), g->fd->module ? (int)ModuleRecordField_State : (int)JSGenerator_State, R(BytecodeGenerator_addInt(g, state)));
    BytecodeGenerator_coverUpToHere(g);
    emit(g, op_yield, (int32_t)yieldPointIndex, R(argument));
    g->last.isValid = false;
    g->coverStart = g->coveredUntil = g->codeBlock.writer.position;
}

/// Behind it the value lies in the argument `value` of the body, until the next yield point.
static void BytecodeGenerator_emitAwait(BytecodeGenerator *g, RegisterID *argument)
{
    GeneratorLabel *normalLabel = BytecodeGenerator_newLabel(g);
    BytecodeGenerator_emitYieldPoint(g, argument, JSAsyncGenerator_Await);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_NormalMode, normalLabel);
    emit(g, op_throw, R(&g->bodyArguments[JSGeneratorArgument_Value]));
    BytecodeGenerator_bind(g, normalLabel);
}

static void BytecodeGenerator_emitAwaitInto(BytecodeGenerator *g, RegisterID *value)
{
    BytecodeGenerator_emitAwait(g, value);
    BytecodeGenerator_emitMove(g, value, &g->bodyArguments[JSGeneratorArgument_Value]);
    g->last.isValid = false;
}

/// The value that came back goes on the picture under `name`; it needs a register of its own if a yield point stands in front of its last use.
static void BytecodeGenerator_pushSentValue(BytecodeGenerator *g, uint32_t name, uint32_t behind)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t lastUse = StackPictures_info(&g->pictures, name)->lastUse;
    bool needsCopy = lastUse < behind;
    for (uint32_t position = behind; position < lastUse && !needsCopy; position += opcode_info[code[position]].size)
        needsCopy = code[position] == OP_yield || code[position] == OP_await || code[position] == OP_yield_star || code[position] == OP_async_yield_star || StackCode_isAwaitingDisposal(code + position);
    StackPictures_info(&g->pictures, name)->mustCopy |= needsCopy;
    BytecodeGenerator_pushRegister(g, name, &g->bodyArguments[JSGeneratorArgument_Value], needsCopy);
}

/// The way of a `return()` into a suspended function, from `position` on with `value` on the picture; it goes through every `finally`. Afterwards the picture is the one of before.
static void BytecodeGenerator_emitReturnWay(BytecodeGenerator *g, uint32_t position, uint32_t name, RegisterID *value)
{
    uint32_t depth = g->stack.size, words = g->pictures.variableWords, start = g->coverStart, handler = g->coverHandler, scope = g->position;
    StackEntry before[depth + 1];
    uint64_t *initialized = Arena_allocate(g->arena, (words + 1) * sizeof *initialized);

    memcpy(before, g->stack.data, depth * sizeof *before);
    memcpy(initialized, g->pictures.initialized, words * sizeof *initialized);
    for (uint32_t i = 0; i < depth; i++)
        RegisterID_ref(before[i].reg);
    if (value == &g->bodyArguments[JSGeneratorArgument_Value])
        BytecodeGenerator_pushSentValue(g, name, position);
    else
        Vector_append(g->arena, &g->stack, (StackEntry){ .reg = RegisterID_ref(value), .name = name, .compare = StackEntry_noCompare });
    BytecodeGenerator_cover(g, start, handler);
    uint32_t follows = BytecodeGenerator_emitWay(g, position, ValueUse_None);
    if (follows != ValueUse_None)
        BytecodeGenerator_emitJump(g, &g->labels[follows]);
    BytecodeGenerator_enterScopesOf(g, StackCode_behind(g->fd, scope));
    g->stack.size = 0;
    for (uint32_t i = 0; i < depth; i++)
        Vector_append(g->arena, &g->stack, before[i]);
    memcpy(g->pictures.initialized, initialized, words * sizeof *initialized);
    g->position = scope;
    g->last.isValid = false;
    g->coverStart = g->coveredUntil = g->codeBlock.writer.position;
    g->coverHandler = handler;
}

/// `yield` of the parser and the test behind it, which asks whether the value came by return(). Returns the label at which the normal way goes on.
static uint32_t BytecodeGenerator_emitYield(BytecodeGenerator *g, uint32_t position, uint32_t name)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t test = StackCode_behind(g->fd, position), next = get_u32(code + test + 1), wayBack = StackCode_skipPositions(g->fd, test + 5);
    GeneratorLabel *throwLabel = BytecodeGenerator_newLabel(g);
    RegisterID *sent = &g->bodyArguments[JSGeneratorArgument_Value];

    if (code[test] != OP_if_false)
        abort();
    StackEntry argument = BytecodeGenerator_pop(g);
    BytecodeGenerator_emitYieldPoint(g, argument.reg, JSAsyncGenerator_Yield);
    RegisterID_deref(argument.reg);
    BytecodeGenerator_pushSentValue(g, name, position);
    BytecodeGenerator_reach(g, next, false);
    BytecodeGenerator_drop(g);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_NormalMode, &g->labels[next]);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_ThrowMode, throwLabel);
    if (g->fd->func_kind == JS_FUNC_ASYNC_GENERATOR && code[wayBack] == OP_await)
        name = (wayBack + 1) << 3, wayBack = StackCode_behind(g->fd, wayBack);
    BytecodeGenerator_emitReturnWay(g, wayBack, name, sent);
    BytecodeGenerator_bind(g, throwLabel);
    emit(g, op_throw, R(sent));
    return next;
}

/// `yield*` as the parser writes it, a loop of its own: where `return()` goes on with the value, and where the text goes on behind it.
static void StackPictures_findDelegates(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    uint32_t size = fd->byte_code.size;
    for (uint32_t position = 0; position < size; position += opcode_info[code[position]].size) {
        if (code[position] == OP_call_method && code[StackCode_behind(fd, position)] == OP_await && code[StackCode_behind(fd, StackCode_behind(fd, position))] == OP_iterator_get_value_done)
            HashMap_add(p->arena, &p->asyncNexts, position, 0, NULL);
        if (code[position] != OP_for_of_start && code[position] != OP_for_await_of_start)
            continue;
        uint32_t at = position + 1;
        if (code[at] != OP_drop || code[at + 1] != OP_undefined || code[at + 2] != OP_undefined)
            continue;
        GeneratorDelegate d = { 0 };
        while (code[at] != OP_nip)
            at += opcode_info[code[at]].size;
        d.wayBack = at + 3;
        while (code[at] != OP_throw_error || code[at + 5] != JS_THROW_ERROR_ITERATOR_THROW)
            at += opcode_info[code[at]].size;
        while (code[at] != OP_nip)
            at += opcode_info[code[at]].size;
        d.end = at + 3;
        d.label = p->labelCount++;
        HashMap_add(p->arena, &p->splits, d.wayBack, d.label, NULL);
        HashMap_add(p->arena, &p->delegates, position, p->delegateList.size, NULL);
        Vector_append(p->arena, &p->delegateList, d);
    }
}

/// `yield*` takes what is iterated and leaves the result, on both ways under the same name. Returns where the text goes on, 0 if nothing of this kind begins at `position`.
static uint32_t StackPictures_followDelegate(StackPictures *p, uint32_t position)
{
    uint64_t *index = HashMap_find(&p->delegates, position);
    if (!index || !p->stack.size)
        return 0;
    const GeneratorDelegate *d = &p->delegateList.data[*index];
    uint32_t name = (position + 1) << 3, operand = Vector_takeLast(&p->stack);
    if (p->collects) {
        StackPictures_use(p, operand, position, ValueUse_None, 0);
        StackPictures_info(p, name)->start = StackPictures_info(p, operand)->start;
    }
    Vector_append(p->arena, &p->stack, name);
    StackPictures_reach(p, d->label, 0, 0, 0, position);
    return d->end;
}

static void BytecodeGenerator_emitCallWith(BytecodeGenerator *g, RegisterID *dst, RegisterID *function, RegisterID *self, RegisterID *argument)
{
    FormCall c;
    FormCall_begin(g, &c, argument ? 2 : 1);
    BytecodeGenerator_emitMove(g, c.slots[0], self);
    if (argument)
        BytecodeGenerator_emitMove(g, c.slots[1], argument);
    FormCall_reserveFrame(g, &c);
    if (dst)
        emit(g, op_call, R(dst), R(function), argument ? 2 : 1, FormCall_stackOffset(&c));
    else
        emit(g, op_call_ignore_result, R(function), argument ? 2 : 1, FormCall_stackOffset(&c));
    FormCall_end(&c);
}

static void BytecodeGenerator_emitCheckIteratorResult(BytecodeGenerator *g, RegisterID *value)
{
    GeneratorLabel *typeIsObject = BytecodeGenerator_newLabel(g);
    RegisterID *isObject = BytecodeGenerator_newTemporary(g);
    emit(g, op_is_object, R(isObject), R(value));
    BytecodeGenerator_emitFormJump(g, op_jtrue, isObject, typeIsObject);
    RegisterID_deref(isObject);
    BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_IteratorResultIsNoObject, ErrorType_TypeError);
    BytecodeGenerator_bind(g, typeIsObject);
}

/// emitGetGenericAsyncIterator() and emitAsyncIteratorOpen().
static void BytecodeGenerator_emitGetGenericAsyncIterator(BytecodeGenerator *g, RegisterID *iterator, RegisterID *next, RegisterID *subject)
{
    FormCall c;
    RegisterID *symbolAsyncIterator = BytecodeGenerator_newTemporary(g);
    emit(g, op_get_by_id, R(symbolAsyncIterator), R(subject), JS_ATOM_Symbol_asyncIterator);
    FormCall_begin(g, &c, 1);
    BytecodeGenerator_emitMove(g, c.slots[0], subject);
    FormCall_reserveFrame(g, &c);
    emit(g, op_async_iterator_open, R(iterator), R(next), R(symbolAsyncIterator), R(c.slots[0]), FormCall_stackOffset(&c));
    FormCall_end(&c);
    RegisterID_deref(symbolAsyncIterator);
}

static void BytecodeGenerator_emitAsyncIteratorNext(BytecodeGenerator *g, RegisterID *dst, RegisterID *next, RegisterID *iterator, RegisterID *value)
{
    FormCall c;
    FormCall_begin(g, &c, value ? 2 : 1);
    BytecodeGenerator_emitMove(g, c.slots[0], iterator);
    if (value)
        BytecodeGenerator_emitMove(g, c.slots[1], value);
    FormCall_reserveFrame(g, &c);
    emit(g, op_async_iterator_next, R(dst), R(next), R(c.slots[0]), R(g->generatorRegister), value != NULL, FormCall_stackOffset(&c));
    FormCall_end(&c);
}

static void BytecodeGenerator_emitIteratorGenericClose(BytecodeGenerator *g, RegisterID *iterator, bool isAsync)
{
    GeneratorLabel *done = BytecodeGenerator_newLabel(g);
    RegisterID *returnMethod = BytecodeGenerator_newTemporary(g), *value = BytecodeGenerator_newTemporary(g);
    emit(g, op_get_by_id, R(returnMethod), R(iterator), JS_ATOM_return);
    BytecodeGenerator_emitFormJump(g, op_jundefined_or_null, returnMethod, done);
    BytecodeGenerator_emitCallWith(g, value, returnMethod, iterator, NULL);
    if (isAsync)
        BytecodeGenerator_emitAwaitInto(g, value);
    BytecodeGenerator_emitCheckIteratorResult(g, value);
    RegisterID_deref(value);
    RegisterID_deref(returnMethod);
    BytecodeGenerator_bind(g, done);
}

/// emitDelegateYield(). Returns where the text of the parser goes on.
static uint32_t BytecodeGenerator_emitDelegateYield(BytecodeGenerator *g, uint32_t position, uint32_t name)
{
    const GeneratorDelegate *d = &g->pictures.delegateList.data[*HashMap_find(&g->pictures.delegates, position)];
    bool isAsync = g->fd->func_kind == JS_FUNC_ASYNC_GENERATOR;
    StackEntry argument = BytecodeGenerator_pop(g);
    RegisterID *value = BytecodeGenerator_newTemporary(g), *iterator = BytecodeGenerator_newTemporary(g), *nextMethod = BytecodeGenerator_newTemporary(g), *sent = &g->bodyArguments[JSGeneratorArgument_Value], *t;
    GeneratorLabel *loopDone = BytecodeGenerator_newLabel(g), *nextElement = BytecodeGenerator_newLabel(g), *loopStart = BytecodeGenerator_newLabel(g), *branchOnResult = BytecodeGenerator_newLabel(g);
    GeneratorLabel *normalLabel = BytecodeGenerator_newLabel(g), *returnLabel = BytecodeGenerator_newLabel(g), *throwMethodFound = BytecodeGenerator_newLabel(g);
    GeneratorLabel *returnMethodFound = BytecodeGenerator_newLabel(g), *returnSequence = BytecodeGenerator_newLabel(g), *returnFromGenerator = BytecodeGenerator_newLabel(g);

    if (isAsync)
        BytecodeGenerator_emitGetGenericAsyncIterator(g, iterator, nextMethod, argument.reg);
    else {
        emit(g, op_get_by_id, R(iterator), R(argument.reg), JS_ATOM_Symbol_iterator);
        BytecodeGenerator_emitCallWith(g, iterator, iterator, argument.reg, NULL);
        emit(g, op_get_by_id, R(nextMethod), R(iterator), JS_ATOM_next);
    }
    RegisterID_deref(argument.reg);
    emit(g, op_mov, R(value), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)));
    BytecodeGenerator_emitJump(g, nextElement);
    BytecodeGenerator_bind(g, loopStart);
    emit(g, op_loop_hint, 0);
    emit(g, op_check_traps, 0);
    BytecodeGenerator_emitYieldPoint(g, value, JSAsyncGenerator_YieldNoAwait);
    emit(g, op_mov, R(value), R(sent));
    g->last.isValid = false;
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_NormalMode, normalLabel);
    BytecodeGenerator_emitResumeModeJump(g, JSGenerator_ReturnMode, returnLabel);

    t = BytecodeGenerator_newTemporary(g);
    emit(g, op_get_by_id, R(t), R(iterator), JS_ATOM_throw);
    BytecodeGenerator_emitFormJump(g, op_jnundefined_or_null, t, throwMethodFound);
    BytecodeGenerator_emitIteratorGenericClose(g, iterator, isAsync);
    BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_DelegateHasNoThrow, ErrorType_TypeError);
    BytecodeGenerator_bind(g, throwMethodFound);
    BytecodeGenerator_emitCallWith(g, value, t, iterator, value);
    BytecodeGenerator_emitJump(g, branchOnResult);

    BytecodeGenerator_bind(g, returnLabel);
    emit(g, op_get_by_id, R(t), R(iterator), JS_ATOM_return);
    BytecodeGenerator_emitFormJump(g, op_jnundefined_or_null, t, returnMethodFound);
    if (isAsync)
        BytecodeGenerator_emitAwaitInto(g, value);
    BytecodeGenerator_emitJump(g, returnSequence);
    BytecodeGenerator_bind(g, returnMethodFound);
    BytecodeGenerator_emitCallWith(g, value, t, iterator, value);
    if (isAsync)
        BytecodeGenerator_emitAwaitInto(g, value);
    BytecodeGenerator_emitCheckIteratorResult(g, value);
    emit(g, op_get_by_id, R(t), R(value), JS_ATOM_done);
    BytecodeGenerator_emitFormJump(g, op_jtrue, t, returnFromGenerator);
    emit(g, op_get_by_id, R(value), R(value), JS_ATOM_value);
    BytecodeGenerator_emitJump(g, loopStart);
    BytecodeGenerator_bind(g, returnFromGenerator);
    emit(g, op_get_by_id, R(value), R(value), JS_ATOM_value);
    BytecodeGenerator_bind(g, returnSequence);
    BytecodeGenerator_emitReturnWay(g, d->wayBack, name, value);

    BytecodeGenerator_bind(g, normalLabel);
    BytecodeGenerator_bind(g, nextElement);
    if (isAsync)
        BytecodeGenerator_emitAsyncIteratorNext(g, value, nextMethod, iterator, value);
    else
        BytecodeGenerator_emitCallWith(g, value, nextMethod, iterator, value);
    BytecodeGenerator_bind(g, branchOnResult);
    if (isAsync)
        BytecodeGenerator_emitAwaitInto(g, value);
    BytecodeGenerator_emitCheckIteratorResult(g, value);
    emit(g, op_get_by_id, R(t), R(value), JS_ATOM_done);
    BytecodeGenerator_emitFormJump(g, op_jtrue, t, loopDone);
    emit(g, op_get_by_id, R(value), R(value), JS_ATOM_value);
    BytecodeGenerator_emitJump(g, loopStart);
    BytecodeGenerator_bind(g, loopDone);
    RegisterID *dst = BytecodeGenerator_destination(g, name, value);
    emit(g, op_get_by_id, R(dst), R(value), JS_ATOM_value);
    g->last.isValid = false;
    BytecodeGenerator_push(g, name, dst);
    RegisterID_deref(t);
    RegisterID_deref(nextMethod);
    RegisterID_deref(iterator);
    RegisterID_deref(value);
    return d->end;
}

/// An error goes to `settle` with its value in `thrownValue`; `completionType` is written if it is a register.
static uint32_t BytecodeGenerator_addSettleHandler(BytecodeGenerator *g, uint32_t outer, GeneratorLabel *settle, RegisterID *thrownValue, RegisterID *completionType)
{
    Vector_append(g->arena, &g->handlers, (GeneratorHandler){ .label = ValueUse_None, .outer = outer, .settle = settle, .thrownValueRegister = R(thrownValue), .completionTypeRegister = completionType });
    return g->handlers.size - 1;
}

static void BytecodeGenerator_emitSettleHandler(BytecodeGenerator *g, const GeneratorHandler *h, RegisterID *exception)
{
    emit(g, op_catch, R(exception), h->thrownValueRegister);
    if (h->completionTypeRegister)
        emit(g, op_mov, R(h->completionTypeRegister), R(BytecodeGenerator_addInt(g, CompletionType_Throw)));
    BytecodeGenerator_emitJump(g, h->settle);
}

/// An `async` function: the promise in front of the parameters, whose errors reject it. Without `await` the whole body is one `try`, whose completion makes the promise.
static void BytecodeGenerator_beginAsync(BytecodeGenerator *g)
{
    if (g->fd->func_kind != JS_FUNC_ASYNC || g->fd->module || g->part == GeneratorPart_Body)
        return;
    if (g->part == GeneratorPart_Whole) {
        g->settleType = RegisterID_ref(BytecodeGenerator_newRegister(g));
        g->settleValue = RegisterID_ref(BytecodeGenerator_newRegister(g));
        emit(g, op_mov, R(g->settleType), R(BytecodeGenerator_addInt(g, CompletionType_Normal)));
        emit(g, op_mov, R(g->settleValue), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)));
    } else {
        g->promiseRegister = RegisterID_ref(BytecodeGenerator_newRegister(g));
        g->settleValue = RegisterID_ref(BytecodeGenerator_newRegister(g));
        emit(g, op_new_promise, R(g->promiseRegister));
    }
    g->last.isValid = false;
    if (g->part == GeneratorPart_Wrapper && g->fd->has_simple_parameter_list)
        return;
    g->settleLabel = BytecodeGenerator_newLabel(g);
    g->baseHandler = BytecodeGenerator_addSettleHandler(g, 0, g->settleLabel, g->settleValue, g->settleType);
}

static void BytecodeGenerator_endAsync(BytecodeGenerator *g)
{
    RegisterID *undefined = BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0);
    if (!g->settleLabel)
        return;
    g->baseHandler = 0;
    if (g->part == GeneratorPart_Wrapper) {
        BytecodeGenerator_bind(g, g->settleLabel);
        BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_rejectPromiseWithFirstResolvingFunctionCallCheck, 3, (RegisterID *[]){ undefined, g->promiseRegister, g->settleValue });
        emit(g, op_ret, R(g->promiseRegister));
        return;
    }
    GeneratorLabel *isNotThrowLabel = BytecodeGenerator_newLabel(g);
    RegisterID *promise = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_bind(g, g->settleLabel);
    BytecodeGenerator_emitEqualityJump(g, op_jnstricteq, g->settleType, CompletionType_Throw, isNotThrowLabel);
    BytecodeGenerator_emitLinkTimeCall(g, promise, LinkTimeConstant_newRejectedPromise, 2, (RegisterID *[]){ undefined, g->settleValue });
    emit(g, op_ret, R(promise));
    BytecodeGenerator_bind(g, isNotThrowLabel);
    BytecodeGenerator_emitLinkTimeCall(g, promise, LinkTimeConstant_newResolvedPromise, 2, (RegisterID *[]){ undefined, g->settleValue });
    emit(g, op_ret, R(promise));
    RegisterID_deref(promise);
}

/// The end of the wrapper: emitNewGeneratorBodyFunction(), emitCreateGeneratorObject(), the fields, and for `async` the first call of the body.
static void BytecodeGenerator_emitWrapperEnd(BytecodeGenerator *g)
{
    RegisterID *next = BytecodeGenerator_newTemporary(g), *undefined = BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0);
    uint32_t slots = numberOfGeneratorFrameSlots(g->body->unlinkedCodeBlock);
    bool isAsync = g->fd->func_kind == JS_FUNC_ASYNC;

    g->generatorRegister = BytecodeGenerator_newTemporary(g);
    emit(g, op_new_func_exp, R(next), R(&g->scopeRegister), (int32_t)GeneratorFunction_Body);
    if (isAsync) {
        emit(g, op_new_async_function_generator, R(g->generatorRegister), slots);
        emit(g, op_put_internal_field, R(g->generatorRegister), JSAsyncFunctionGenerator_Context, R(g->promiseRegister));
    } else
        emit(g, g->fd->func_kind == JS_FUNC_GENERATOR ? op_create_generator : op_create_async_generator, R(g->generatorRegister), R(&g->calleeRegister), slots);
    if (g->fd->home_object_var_idx >= 0) {
        RegisterID *home = BytecodeGenerator_newTemporary(g);
        emit(g, op_get_by_id, R(home), R(&g->calleeRegister), JS_ATOM_home_object);
        emit(g, op_put_by_id, R(next), JS_ATOM_home_object, R(home), g->fd->is_strict_mode << 1);
        RegisterID_deref(home);
    }
    emit(g, op_put_internal_field, R(g->generatorRegister), JSGenerator_Next, R(next));
    emit(g, op_put_internal_field, R(g->generatorRegister), JSGenerator_This, R(&g->thisRegister));
    if (!isAsync) {
        emit(g, op_ret, R(g->generatorRegister));
        return;
    }
    GeneratorLabel *rejects = BytecodeGenerator_newLabel(g), *waits = BytecodeGenerator_newLabel(g), *end = BytecodeGenerator_newLabel(g);
    RegisterID *result = BytecodeGenerator_newTemporary(g), *state = BytecodeGenerator_newTemporary(g), *error = BytecodeGenerator_newTemporary(g);
    RegisterID *arguments[] = { &g->thisRegister, g->generatorRegister, BytecodeGenerator_addInt(g, JSGenerator_Init), undefined, BytecodeGenerator_addInt(g, JSGenerator_NormalMode) };
    FormCall c;

    emit(g, op_put_internal_field, R(g->generatorRegister), JSGenerator_State, R(BytecodeGenerator_addInt(g, JSGenerator_Executing)));
    uint32_t start = g->codeBlock.writer.position, handler = BytecodeGenerator_addSettleHandler(g, 0, rejects, error, NULL);
    FormCall_begin(g, &c, 5);
    for (int i = 0; i < 5; i++)
        BytecodeGenerator_emitMove(g, c.slots[i], arguments[i]);
    FormCall_reserveFrame(g, &c);
    emit(g, op_call, R(result), R(next), 5, FormCall_stackOffset(&c));
    FormCall_end(&c);
    emit(g, op_get_internal_field, R(state), R(g->generatorRegister), JSGenerator_State);
    BytecodeGenerator_emitEqualityJump(g, op_jnstricteq, state, JSGenerator_Executing, waits);
    BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_resolvePromiseWithFirstResolvingFunctionCallCheck, 3, (RegisterID *[]){ undefined, g->promiseRegister, result });
    BytecodeGenerator_emitJump(g, end);
    BytecodeGenerator_bind(g, waits);
    BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_asyncFunctionDrive, 3, (RegisterID *[]){ undefined, result, g->generatorRegister });
    BytecodeGenerator_emitJump(g, end);
    BytecodeGenerator_cover(g, start, handler);
    BytecodeGenerator_bind(g, rejects);
    BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_rejectPromiseWithFirstResolvingFunctionCallCheck, 3, (RegisterID *[]){ undefined, g->promiseRegister, error });
    BytecodeGenerator_bind(g, end);
    emit(g, op_ret, R(g->promiseRegister));
}

/// The instructions of the parser that only such functions have. The end of a `for await` keeps the parser's form: an iterator that is done becomes undefined, and is not closed.
static FormResult BytecodeGenerator_emitSuspendForm(BytecodeGenerator *g, int op, uint32_t position, uint32_t *follows)
{
    uint32_t name = (position + 1) << 3;
    StackEntry a;
    RegisterID *dst;

    if (HashMap_find(&g->pictures.delegates, position)) {
        *follows = BytecodeGenerator_emitDelegateYield(g, position, name);
        return Form_GoesTo;
    }
    switch (op) {
    case OP_initial_yield:
        return Form_GoesOn;
    case OP_yield:
        *follows = BytecodeGenerator_emitYield(g, position, name);
        return Form_FollowsLabel;
    case OP_await:
        a = BytecodeGenerator_pop(g);
        if (StackCode_isAwaitOfDriver(g->fd, position))
            BytecodeGenerator_pushRegister(g, name, a.reg, false);
        else {
            BytecodeGenerator_emitAwait(g, a.reg);
            BytecodeGenerator_pushSentValue(g, name, position + 1);
        }
        RegisterID_deref(a.reg);
        return Form_GoesOn;
    case OP_return_async:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitReturn(g, a.reg);
        RegisterID_deref(a.reg);
        *follows = ValueUse_None;
        return Form_FollowsLabel;
    case OP_for_await_of_start:
        a = BytecodeGenerator_pop(g);
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_push(g, name, dst);
        RegisterID *method = BytecodeGenerator_destination(g, name + 1, NULL);
        BytecodeGenerator_push(g, name + 1, method);
        BytecodeGenerator_emitGetGenericAsyncIterator(g, dst, method, a.reg);
        RegisterID_deref(a.reg);
        BytecodeGenerator_pushNothing(g, name + 2);
        return Form_GoesOn;
    case OP_is_undefined: {
        uint32_t test = StackCode_behind(g->fd, position);
        if (g->fd->byte_code.buf[test] != OP_if_true)
            return Form_IsNotKnown;
        uint32_t closed = get_u32(g->fd->byte_code.buf + test + 1);
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_reach(g, closed, false);
        BytecodeGenerator_emitFormJump(g, op_jundefined_or_null, a.reg, &g->labels[closed]);
        RegisterID_deref(a.reg);
        *follows = test + 5;
        return Form_GoesTo;
    }
    case OP_check_object:
        BytecodeGenerator_emitCheckIteratorResult(g, Vector_last(&g->stack).reg);
        return Form_GoesOn;
    case OP_iterator_get_value_done: {
        GeneratorLabel *past = BytecodeGenerator_newLabel(g), *isNotDone = BytecodeGenerator_newLabel(g);
        a = BytecodeGenerator_pop(g);
        RegisterID *iterator = g->stack.data[g->stack.size - 3].reg;
        BytecodeGenerator_emitCheckIteratorResult(g, a.reg);
        RegisterID *value = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_push(g, name, value);
        RegisterID *done = BytecodeGenerator_destination(g, name + 1, NULL);
        emit(g, op_get_by_id, R(done), R(a.reg), JS_ATOM_done);
        BytecodeGenerator_emitFormJump(g, op_jfalse, done, isNotDone);
        BytecodeGenerator_emitMove(g, iterator, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        BytecodeGenerator_emitMove(g, value, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        BytecodeGenerator_emitJump(g, past);
        BytecodeGenerator_bind(g, isNotDone);
        emit(g, op_get_by_id, R(value), R(a.reg), JS_ATOM_value);
        g->last.isValid = false;
        BytecodeGenerator_bind(g, past);
        BytecodeGenerator_push(g, name + 1, done);
        RegisterID_deref(a.reg);
        return Form_GoesOn;
    }
    }
    return Form_IsNotKnown;
}

/// performGeneratorification(), when all jumps have their places. The instructions move: what is kept by offset goes along, in the order of the text.
static void BytecodeGenerator_generatorify(BytecodeGenerator *g)
{
    UnlinkedCodeBlock *u = g->unlinkedCodeBlock;
    Vector(uint64_t) kept = { 0 };
    uint32_t next = 0;
    if (!g->yieldPoints)
        return;
    UnlinkedCodeBlockGenerator_sync(&g->codeBlock);
    for (uint32_t offset = 0; offset < u->instructionsSize; offset += JSInstructionStream_at(u->instructions, offset).size) {
        uint64_t *place = HashMap_find(&g->resolvedAt, offset);
        if (place)
            Vector_append(g->arena, &kept, *place);
    }
    performGeneratorification(&g->codeBlock, g->fd->module ? g->scopes[g->varScope].symbolTable : NULL);
    memset(&g->resolvedAt, 0, sizeof g->resolvedAt);
    g->loopHints.size = 0;
    for (uint32_t offset = 0; offset < u->instructionsSize;) {
        JSInstruction i = JSInstructionStream_at(u->instructions, offset);
        if (i.opcodeID == op_resolve_scope || i.opcodeID == op_get_from_scope || i.opcodeID == op_put_to_scope || i.opcodeID == op_call_direct_eval || i.opcodeID == op_push_with_scope)
            *HashMap_add(g->arena, &g->resolvedAt, offset, 0, NULL) = kept.data[next++];
        if (i.opcodeID == op_loop_hint)
            Vector_append(g->arena, &g->loopHints, offset);
        offset += i.size;
    }
    if (next != kept.size)
        abort();
    u->loopHints = g->loopHints.data;
}
