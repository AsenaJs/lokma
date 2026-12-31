/// Forms: iteration with its closing, patterns, copies of properties, rest parameters, computed names. After the sequences of bytecompiler/BytecodeGenerator.cpp (three-clause BSD) and the text that
/// the stock bun prints; NodesCodegen.cpp (LGPL licence) was not opened. Compiled in one unit with BytecodeGenerator.c, which calls BytecodeGenerator_emitForm() for an instruction that it does not know.
///
/// An iteration lies on the picture as iterator, `next` and handler. JavaScriptCore keeps two registers more, and they hang on these entries: `rhs` of the iterator is the list, `rhs` of `next` is
/// `done`. Only a pattern has a `done` that lives on; a loop leaves by a jump past its closing.
/// A handler with `rethrow` catches what the closing throws; `kept` is the register of the first exception.
#include "error_type.h"
typedef enum FormResult { Form_IsNotKnown, Form_GoesOn, Form_FollowsLabel, Form_GoesTo } FormResult;
/// ErrorTypeWithExtension of runtime/ErrorType.h, the operand of throw_static_error.
static const char *const generatorMessages[] = { "Iterator result interface is not an object.", "'super()' can't be called more than once in a constructor.",
    "The superclass is not a constructor.", "The iterator, to which yield* delegated iteration, does not have a 'throw' method.",
    "Cannot access static private method or accessor", "Cannot access static private method or accessor of a non-Object",
    "Cannot access property of undefined or null", "Cannot destructure null or undefined value" };
enum { GeneratorMessage_IteratorResultIsNoObject, GeneratorMessage_SuperTwice, GeneratorMessage_SuperclassIsNoConstructor, GeneratorMessage_DelegateHasNoThrow, GeneratorMessage_StaticPrivate, GeneratorMessage_StaticPrivateOfNoObject, GeneratorMessage_AccessOfNothing, GeneratorMessage_PatternOfNothing };

static uint32_t StackCode_behind(const JSFunctionDef *fd, uint32_t position) { return StackCode_skipPositions(fd, position + opcode_info[fd->byte_code.buf[position]].size); }

/// The registers of a call that the generator makes by itself. slots[0] is `this`.
typedef struct FormCall { RegisterID **slots, *frame[CallFrame_headerSizeInRegisters]; uint32_t count, argumentCount; } FormCall;

static void FormCall_begin(BytecodeGenerator *g, FormCall *c, uint32_t argumentCount)
{
    uint32_t count = argumentCount + (CallFrame_headerSizeInRegisters + argumentCount) % 2;
    RegisterID **reversed = Arena_allocate(g->arena, (count + 2) * sizeof *reversed);
    c->slots = Arena_allocate(g->arena, (count + 2) * sizeof *c->slots);
    c->argumentCount = argumentCount;
    for (c->count = 0; c->count < count || (VirtualRegister_toLocal(R(reversed[c->count - 1])) & 1); c->count++)
        reversed[c->count] = BytecodeGenerator_newTemporary(g);
    for (uint32_t i = 0; i < c->count; i++)
        c->slots[i] = reversed[c->count - 1 - i];
}

static int32_t FormCall_stackOffset(const FormCall *c) { return -R(c->slots[0]) + CallFrame_headerSizeInRegisters; }

static void FormCall_reserveFrame(BytecodeGenerator *g, FormCall *c)
{
    for (uint32_t i = 0; i < CallFrame_headerSizeInRegisters; i++)
        c->frame[i] = BytecodeGenerator_newTemporary(g);
}

static void FormCall_end(FormCall *c)
{
    for (uint32_t i = CallFrame_headerSizeInRegisters; i--;)
        RegisterID_deref(c->frame[i]);
    for (uint32_t i = c->count; i--;)
        RegisterID_deref(c->slots[i]);
}

/// A call of a function of the engine: the callee is a constant that each CodeBlock fills with the object of its own realm. The first argument is its `this`. `dst` NULL: nobody wants what it gives.
static void BytecodeGenerator_emitLinkTimeCall(BytecodeGenerator *g, RegisterID *dst, LinkTimeConstant function, uint32_t argumentCount, RegisterID *const *arguments)
{
    FormCall c;
    int32_t callee = R(BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, function));
    FormCall_begin(g, &c, argumentCount);
    for (uint32_t i = 0; i < argumentCount; i++)
        BytecodeGenerator_emitMove(g, c.slots[i], arguments[i]);
    FormCall_reserveFrame(g, &c);
    if (dst)
        emit(g, op_call, R(dst), callee, (int32_t)argumentCount, FormCall_stackOffset(&c));
    else
        emit(g, op_call_ignore_result, callee, (int32_t)argumentCount, FormCall_stackOffset(&c));
    FormCall_end(&c);
}

static void BytecodeGenerator_emitFormJump(BytecodeGenerator *g, OpcodeID op, RegisterID *condition, GeneratorLabel *label)
{
    BytecodeGenerator_recordJump(g, emit(g, op, R(condition), 0), op, label);
}

static void BytecodeGenerator_emitThrowMessage(BytecodeGenerator *g, int message, uint32_t type)
{
    emit(g, op_throw_static_error, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Message, message)), type);
}

/// Behind `super()`: `this` must still be empty.
static void BytecodeGenerator_emitThisIsEmpty(BytecodeGenerator *g, ResolvedVariableKind kind, uint32_t index, uint32_t name)
{
    GeneratorLabel *past = Arena_allocate(g->arena, sizeof *past);
    RegisterID *isEmpty, *self = kind == ResolvedVariable_Local ? RegisterID_ref(g->variables[index]) : NULL;
    if (!self) {
        BytecodeGenerator_getFromScope(g, name, kind, index, JS_ATOM_this, false);
        self = Vector_takeLast(&g->stack).reg;
    }
    isEmpty = BytecodeGenerator_newTemporary(g);
    emit(g, op_is_empty, R(isEmpty), R(self));
    BytecodeGenerator_emitFormJump(g, op_jtrue, isEmpty, past);
    BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_SuperTwice, ErrorType_ReferenceError);
    BytecodeGenerator_bind(g, past);
    RegisterID_deref(isEmpty);
    RegisterID_deref(self);
}

/// emitIteratorOpen(). `iterable` is a register of its own that nobody writes.
static void BytecodeGenerator_emitIteratorOpen(BytecodeGenerator *g, RegisterID *iterator, RegisterID *next, RegisterID *iterable, bool isImmediatelyStepped)
{
    FormCall c;
    RegisterID *symbolIterator = BytecodeGenerator_newTemporary(g);
    emit(g, op_get_by_id, R(symbolIterator), R(iterable), JS_ATOM_Symbol_iterator);
    FormCall_begin(g, &c, 1);
    BytecodeGenerator_emitMove(g, c.slots[0], iterable);
    FormCall_reserveFrame(g, &c);
    emit(g, op_iterator_open, R(iterator), R(next), R(symbolIterator), R(c.slots[0]), FormCall_stackOffset(&c), isImmediatelyStepped);
    FormCall_end(&c);
    RegisterID_deref(symbolIterator);
}

static void BytecodeGenerator_emitIteratorNext(BytecodeGenerator *g, RegisterID *done, RegisterID *value, RegisterID *iterable, RegisterID *next, RegisterID *iterator)
{
    FormCall c;
    FormCall_begin(g, &c, 1);
    BytecodeGenerator_emitMove(g, c.slots[0], iterator);
    FormCall_reserveFrame(g, &c);
    emit(g, op_iterator_next, R(done), R(value), R(iterable), R(next), R(c.slots[0]), FormCall_stackOffset(&c));
    FormCall_end(&c);
}

/// emitIteratorClose() and emitIteratorGenericClose(): asks for `return` and calls it. With an exception on its way (`isThrowing`) nobody looks at what it gives. All ways end at `past`.
static void BytecodeGenerator_emitIteratorClose(BytecodeGenerator *g, RegisterID *iterator, RegisterID *next, RegisterID *iterable, RegisterID *done, bool isThrowing, GeneratorLabel *past)
{
    FormCall c;
    RegisterID *method, *value, *isObject;
    if (done)
        BytecodeGenerator_emitFormJump(g, op_jtrue, done, past);
    BytecodeGenerator_recordJump(g, emit(g, op_iterator_close_check, R(iterator), R(next), R(iterable), 0), op_iterator_close_check, past);
    method = BytecodeGenerator_newTemporary(g);
    value = BytecodeGenerator_newTemporary(g);
    emit(g, op_get_by_id, R(method), R(iterator), JS_ATOM_return);
    BytecodeGenerator_emitFormJump(g, op_jundefined_or_null, method, past);
    FormCall_begin(g, &c, 1);
    BytecodeGenerator_emitMove(g, c.slots[0], iterator);
    FormCall_reserveFrame(g, &c);
    emit(g, op_call, R(value), R(method), 1, FormCall_stackOffset(&c));
    FormCall_end(&c);
    if (!isThrowing) {
        isObject = BytecodeGenerator_newTemporary(g);
        emit(g, op_is_object, R(isObject), R(value));
        BytecodeGenerator_emitFormJump(g, op_jtrue, isObject, past);
        BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_IteratorResultIsNoObject, ErrorType_TypeError);
        RegisterID_deref(isObject);
    }
    RegisterID_deref(value);
    RegisterID_deref(method);
}

/// In front of the handlers at the end: a handler runs while every register of its `try` lives, and none of them has a user in the generator any more. New ones lie above all of them.
static void BytecodeGenerator_keepAllRegisters(BytecodeGenerator *g)
{
    if (g->handlers.size < 2)
        return;
    while (g->calleeLocals.size < g->numCalleeLocals)
        BytecodeGenerator_newRegister(g);
    RegisterID_ref(SegmentedVector_last(&g->calleeLocals));
}

/// emitTryWithFinallyThatDoesNotShadowException(): what the closing itself throws is caught and forgotten, the first exception goes on. Called at the end of the text, behind
/// BytecodeGenerator_keepAllRegisters().
static void BytecodeGenerator_emitIterationHandler(BytecodeGenerator *g, uint32_t index)
{
    GeneratorHandler h = g->handlers.data[index];
    RegisterID *value;
    uint32_t start;

    if (h.rethrow) {
        RegisterID *forgotten;
        do
            value = BytecodeGenerator_newTemporary(g);
        while (VirtualRegister_toLocal(R(value)) < VirtualRegister_toLocal(h.kept));
        forgotten = BytecodeGenerator_newTemporary(g);
        emit(g, op_catch, R(g->handlerException), R(forgotten));
        BytecodeGenerator_emitJump(g, h.rethrow);
        RegisterID_deref(forgotten);
        RegisterID_deref(value);
        return;
    }
    GeneratorLabel *rethrow = Arena_allocate(g->arena, sizeof *rethrow);
    value = BytecodeGenerator_newTemporary(g);
    emit(g, op_catch, R(g->handlerException), R(value));
    start = g->codeBlock.writer.position;
    BytecodeGenerator_emitIteratorClose(g, h.iterator, h.next, h.iterable, h.done, true, rethrow);
    BytecodeGenerator_cover(g, start, g->handlers.size);
    Vector_append(g->arena, &g->handlers, (GeneratorHandler){ .label = ValueUse_None, .outer = h.outer, .kept = R(value), .rethrow = rethrow });
    BytecodeGenerator_bind(g, rethrow);
    start = g->codeBlock.writer.position;
    emit(g, op_throw, R(value));
    BytecodeGenerator_cover(g, start, h.outer);
    RegisterID_deref(value);
}

/// `[...rest]` in a pattern: the parser jumps back to the label in front of `for_of_next`, and that is a loop as well.
static bool StackCode_isRest(const JSFunctionDef *fd, uint32_t position)
{
    const uint8_t *code = fd->byte_code.buf;
    for (uint32_t at = StackCode_behind(fd, position), i = 0; i < 8 && at < fd->byte_code.size; at = StackCode_behind(fd, at), i++)
        if (code[at] == OP_goto) {
            uint32_t target = StackCode_skipPositions(fd, fd->label_slots[get_u32(code + at + 1)].pos2);
            while (target < position && code[target] == OP_label)
                target = StackCode_behind(fd, target);
            return target == position;
        }
    return false;
}

/// `for_of_next 0; if_false body; drop; break label; iterator_close`: a loop. Where it is done it goes on behind the closing, so that place becomes a label. The same for `for_in_next` and
/// the `drop` of its enumerator; the `for_in_start` in front jumps there too, and finds the label by the position behind it.
static void StackPictures_findIterations(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    for (uint32_t position = 0, at; position < fd->byte_code.size; position += opcode_info[code[position]].size) {
        bool isForIn = code[position] == OP_for_in_next;
        if (code[position] == OP_for_of_next && StackCode_isRest(fd, position))
            HashMap_add(p->arena, &p->hints, position, 0, NULL);
        if (!isForIn && (code[position] != OP_for_of_next || code[position + 1]))
            continue;
        at = StackCode_behind(fd, position);
        if (at >= fd->byte_code.size || code[at] != OP_if_false)
            continue;
        at = StackCode_skipPositions(fd, at + 5);
        if (at >= fd->byte_code.size || code[at] != OP_drop)
            continue;
        for (at = StackCode_skipPositions(fd, at + 1); at < fd->byte_code.size && code[at] == OP_label; at = StackCode_skipPositions(fd, at + 5)) { }
        if (at + 1 >= fd->byte_code.size || code[at] != (isForIn ? OP_drop : OP_iterator_close))
            continue;
        bool isNew;
        uint64_t *label = HashMap_add(p->arena, &p->splits, at + 1, p->labelCount, &isNew);
        p->labelCount += isNew;
        HashMap_add(p->arena, &p->iterationEnds, position, *label, NULL);
    }
}

/// The `for_in_next` that belongs to the `for_in_start` at `position`: behind it stands a jump to it.
static uint32_t StackCode_forInNext(const JSFunctionDef *fd, uint32_t position)
{
    const uint8_t *code = fd->byte_code.buf;
    position = StackCode_behind(fd, position);
    while (code[position] == OP_goto || code[position] == OP_label || code[position] == OP_close_loc || code[position] == OP_nop)
        position = code[position] == OP_goto ? StackCode_skipPositions(fd, fd->label_slots[get_u32(code + position + 1)].pos2) : StackCode_behind(fd, position);
    if (code[position] != OP_for_in_next)
        abort();
    return position;
}

/// pushForInScope(): from here on an access by the variable of the loop goes through the enumerator.
static void BytecodeGenerator_pushForInScope(BytecodeGenerator *g, ForInContext *context)
{
    context->bodyBytecodeStartOffset = g->codeBlock.writer.position;
    Vector_append(g->arena, &g->forInContextStack, context);
    g->last.isValid = false;
}

static ForInContext *BytecodeGenerator_findForInContext(BytecodeGenerator *g, const RegisterID *property)
{
    for (uint32_t i = g->forInContextStack.size; i--;)
        if (g->forInContextStack.data[i]->local == property)
            return g->forInContextStack.data[i];
    return NULL;
}

static void ForInContext_addInstruction(BytecodeGenerator *g, ForInContext *context, uint32_t offset) { Vector_append(g->arena, &context->instructions, offset); }

static void BytecodeGenerator_emitGetByVal(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, RegisterID *property)
{
    ForInContext *context = BytecodeGenerator_findForInContext(g, property);
    if (!context) {
        emit(g, op_get_by_val, R(dst), R(base), R(property));
        return;
    }
    g->smallestWidth = 4;
    ForInContext_addInstruction(g, context, emit(g, op_enumerator_get_by_val, R(dst), R(base), R(context->mode), R(property), R(context->propertyOffset), R(context->enumerator)));
    g->smallestWidth = 1;
}

static void BytecodeGenerator_emitInByVal(BytecodeGenerator *g, RegisterID *dst, RegisterID *property, RegisterID *base)
{
    ForInContext *context = BytecodeGenerator_findForInContext(g, property);
    if (!context) {
        emit(g, op_in_by_val, R(dst), R(base), R(property));
        return;
    }
    g->smallestWidth = 4;
    ForInContext_addInstruction(g, context, emit(g, op_enumerator_in_by_val, R(dst), R(base), R(context->mode), R(property), R(context->propertyOffset), R(context->enumerator)));
    g->smallestWidth = 1;
}

static void BytecodeGenerator_emitPutByVal(BytecodeGenerator *g, RegisterID *base, RegisterID *property, RegisterID *value)
{
    ForInContext *context = BytecodeGenerator_findForInContext(g, property);
    if (!context) {
        emit(g, op_put_by_val, R(base), R(property), R(value), g->fd->is_strict_mode);
        return;
    }
    g->smallestWidth = 4;
    ForInContext_addInstruction(g, context, emit(g, op_enumerator_put_by_val, R(base), R(context->mode), R(property), R(context->propertyOffset), R(context->enumerator), R(value), g->fd->is_strict_mode));
    g->smallestWidth = 1;
}

typedef struct DefSearch { VirtualRegister wanted; bool isFound; } DefSearch;
static void DefSearch_def(void *opaque, VirtualRegister r) { ((DefSearch *)opaque)->isFound |= ((DefSearch *)opaque)->wanted == r; }

/// ForInContext::finalize(): if the body writes the variable of the loop, the instructions that lean on the enumerator are written over with the ordinary ones, and `nop` fills the rest.
static void ForInContext_finalize(BytecodeGenerator *g, ForInContext *context, uint32_t bodyBytecodeEndOffset)
{
    JSInstructionStreamWriter *w = &g->codeBlock.writer;
    DefSearch search = { R(context->local), false };
    UseDefVisitor visitor = { .opaque = &search, .def = DefSearch_def };
    uint32_t line = g->line, end = w->position;

    for (uint32_t offset = context->bodyBytecodeStartOffset; !search.isFound && offset < bodyBytecodeEndOffset;) {
        JSInstruction i = JSInstructionStream_at(w->buffer, offset);
        for (uint32_t checkpoint = opcodeTraits[i.opcodeID].checkpointCount ? opcodeTraits[i.opcodeID].checkpointCount : 1; checkpoint--;)
            computeDefsForBytecodeIndex(g->unlinkedCodeBlock, &i, checkpoint, &visitor);
        offset += i.size;
    }
    g->last.isValid = false;
    if (!search.isFound)
        return;
    g->line = 0;
    Vector_for(&context->instructions, k) {
        uint32_t offset = context->instructions.data[k];
        JSInstruction i = JSInstructionStream_at(w->buffer, offset);
        w->position = offset;
        if (i.opcodeID == op_enumerator_get_by_val)
            emit(g, op_get_by_val, i.operands[0], i.operands[1], i.operands[3]);
        else if (i.opcodeID == op_enumerator_in_by_val)
            emit(g, op_in_by_val, i.operands[0], i.operands[1], i.operands[3]);
        else
            emit(g, op_put_by_val, i.operands[0], i.operands[2], i.operands[5], i.operands[6]);
        while (w->position < offset + i.size)
            emit(g, op_nop, 0);
    }
    w->position = end;
    g->line = line;
    g->last.isValid = false;
}

/// popForInScope(), and the end of the registers of the loop. Called where a label gets its place.
static void BytecodeGenerator_leaveForIn(BytecodeGenerator *g, uint32_t label)
{
    while (g->openForIns.size && Vector_last(&g->openForIns)->endLabel == label) {
        ForInContext *context = Vector_takeLast(&g->openForIns);
        if (context->local) {
            if (Vector_takeLast(&g->forInContextStack) != context)
                abort();
            ForInContext_finalize(g, context, g->codeBlock.writer.position);
        }
        RegisterID_deref(context->propertyName);
        RegisterID_deref(context->propertyOffset);
        RegisterID_deref(context->mode);
        RegisterID_deref(context->base);
    }
}

static void BytecodeGenerator_emitJumpIfPtr(BytecodeGenerator *g, RegisterID *value, LinkTimeConstant cell, GeneratorLabel *label)
{
    BytecodeGenerator_recordJump(g, emit(g, op_jeq_ptr, R(value), R(BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, cell)), 0), op_jeq_ptr, label);
}

static void BytecodeGenerator_emitLoopHint(BytecodeGenerator *g)
{
    emit(g, op_loop_hint, 0);
    emit(g, op_check_traps, 0);
    g->last.isValid = false;
}

static RegisterID *StackEntry_ownRegister(BytecodeGenerator *g, StackEntry *e);

/// The enumerator of a `for in`. The stock bun leaves the register behind the base free. Nothing to go through, `null` too: behind the loop at once.
static void BytecodeGenerator_emitForInStart(BytecodeGenerator *g, uint32_t position, uint32_t name)
{
    ForInContext *context = Arena_allocate(g->arena, sizeof *context);
    RegisterID *zero = BytecodeGenerator_addConstant(g, GeneratorConstant_Int, 0), *unused;
    StackEntry a = BytecodeGenerator_pop(g), enumerator;

    context->endLabel = *HashMap_find(&g->pictures.iterationEnds, StackCode_forInNext(g->fd, position));
    context->base = StackEntry_ownRegister(g, &a);
    unused = BytecodeGenerator_newTemporary(g);
    context->mode = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, context->mode, zero);
    context->propertyOffset = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, context->propertyOffset, zero);
    context->propertyName = BytecodeGenerator_newTemporary(g);
    context->enumerator = BytecodeGenerator_newTemporary(g);
    RegisterID_deref(unused);
    emit(g, op_get_property_enumerator, R(context->enumerator), R(context->base));
    BytecodeGenerator_reach(g, context->endLabel, false);
    BytecodeGenerator_emitJumpIfPtr(g, context->enumerator, LinkTimeConstant_emptyPropertyNameEnumerator, &g->labels[context->endLabel]);
    BytecodeGenerator_push(g, name, context->enumerator);
    enumerator = Vector_last(&g->stack);
    *HashMap_add(g->arena, &g->forInOfName, enumerator.name, 0, NULL) = (uintptr_t)context;
    Vector_append(g->arena, &g->openForIns, context);
}

/// One turn. The body begins with the assignment to the variable, if it has one of its own.
static uint32_t BytecodeGenerator_emitForInNext(BytecodeGenerator *g, uint32_t position, uint32_t name)
{
    const uint8_t *code = g->fd->byte_code.buf;
    StackEntry enumerator = Vector_last(&g->stack);
    ForInContext *context = (ForInContext *)(uintptr_t)*HashMap_find(&g->forInOfName, enumerator.name);
    uint32_t body = get_u32(code + StackCode_behind(g->fd, position) + 1);

    BytecodeGenerator_emitLoopHint(g);
    emit(g, op_enumerator_next, R(context->propertyName), R(context->mode), R(context->propertyOffset), R(context->base), R(context->enumerator));
    g->stack.size--;
    BytecodeGenerator_reach(g, context->endLabel, false);
    g->stack.size++;
    BytecodeGenerator_emitJumpIfPtr(g, context->propertyName, LinkTimeConstant_sentinelString, &g->labels[context->endLabel]);
    BytecodeGenerator_pushRegister(g, name + 1, context->propertyName, false);
    BytecodeGenerator_reach(g, body, false);
    context->assignment = StackCode_skipPositions(g->fd, g->pictures.labels[body].position);
    return body;
}

/// Behind each instruction of the walk: whether it was the assignment to the variable of the innermost loop.
static void BytecodeGenerator_noteForInAssignment(BytecodeGenerator *g, uint32_t position, int op, uint32_t index)
{
    ForInContext *context = g->openForIns.size ? Vector_last(&g->openForIns) : NULL;
    if (!context || !context->assignment || context->assignment != position)
        return;
    context->assignment = 0;
    if (op == OP_put_loc || op == OP_put_loc_check)
        context->local = g->variables[index];
    else if (op == OP_put_arg && !BytecodeGenerator_isParameterInScope(g, index))
        context->local = &g->parameters[index];
    if (context->local)
        BytecodeGenerator_pushForInScope(g, context);
}

static RegisterID *StackEntry_ownRegister(BytecodeGenerator *g, StackEntry *e)
{
    if (e->reg->isTemporary && e->reg->refCount == 1)
        return e->reg;
    RegisterID *r = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitMove(g, r, e->reg);
    RegisterID_deref(e->reg);
    return e->reg = r;
}

/// Rows: values that an instruction reads out of registers beside each other: a list with spread elements (emitSpreadElements(), emitNewArrayWithSpread()) and a template (emitStrcat()). The
/// registers have to be known at the first value, so a pass before the walk finds what each instruction does to the row that it belongs to. What the parser keeps on the stack meanwhile, the
/// half list with its index or the half text, has no register.
static void StackPictures_addRowStep(StackPictures *p, uint32_t position, RowStep step)
{
    HashMap_add(p->arena, &p->rowSteps, position, p->steps.size, NULL);
    Vector_append(p->arena, &p->steps, step);
}

static RowStep *StackPictures_rowStep(const StackPictures *p, uint32_t position)
{
    uint64_t *index = HashMap_find(&p->rowSteps, position);
    return index ? &p->steps.data[*index] : NULL;
}

/// Called at each instruction of one more pass over the finished pictures: whoever puts a value into a half list, and into which one.
static void StackPictures_readListItem(StackPictures *p, uint32_t position)
{
    int op = p->fd->byte_code.buf[position];
    if (op != OP_append && op != OP_define_array_el)
        return;
    uint32_t list = p->stack.data[p->stack.size - 3], index = p->stack.data[p->stack.size - 2];
    if (list < StackName_ReturnAddress && p->fd->byte_code.buf[(list >> 3) - 1] == OP_array_from)
        Vector_append(p->arena, &p->listItems, (ListItem){ list, position, index, op == OP_append });
}

static int ListItem_compare(const void *a, const void *b)
{
    const ListItem *x = a, *y = b;
    return x->list != y->list ? (x->list < y->list ? -1 : 1) : x->position < y->position ? -1 : x->position > y->position;
}

/// The items of one list, in the order of the text. A list with holes, or one whose index comes from a loop, gets no row: its elements are put in one by one.
static void StackPictures_addList(StackPictures *p, const ListItem *items, uint32_t count)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    uint32_t begin = (items->list >> 3) - 1, number = p->rows.size, index = StackCode_behind(fd, begin), expected = (index + 1) << 3, position = index, end = fd->byte_code.size, a, b, c;
    ValueRow row = { .key = begin, .start = ValueUse_None, .count = get_u16(code + begin + 1) };

    if (code[index] != OP_push_i32 || get_u32(code + index + 1) != row.count)
        return;
    for (uint32_t i = 0; i < count; i++) {
        if (items[i].index != expected)
            return;
        position = StackCode_behind(fd, items[i].position);
        expected = items[i].isSpread ? ((items[i].position + 1) << 3) + 1 : (position + 1) << 3;
        if (!items[i].isSpread && (position >= end || code[position] != OP_inc))
            return;
        if (!items[i].isSpread)
            position = StackCode_behind(fd, position);
    }
    if (position >= end || code[position] != OP_drop)
        return;
    StackPictures_addRowStep(p, begin, (RowStep){ RowStep_Begin, number, 0 });
    StackPictures_addRowStep(p, index, (RowStep){ RowStep_Index, number, 0 });
    for (uint32_t i = 0; i < count; i++) {
        StackPictures_addRowStep(p, items[i].position, (RowStep){ items[i].isSpread ? RowStep_Spread : RowStep_Element, number, row.count });
        if (items[i].isSpread)
            BitVector_set(p->arena, &row.spreads, row.count);
        else
            StackPictures_addRowStep(p, StackCode_behind(fd, items[i].position), (RowStep){ RowStep_Next, number, 0 });
        row.count++;
    }
    StackPictures_addRowStep(p, position, (RowStep){ RowStep_EndOfList, number, 0 });
    a = StackCode_behind(fd, position);
    b = a < end ? StackCode_behind(fd, a) : end;
    c = b < end ? StackCode_behind(fd, b) : end;
    row.isArgumentList = a < end && (code[a] == OP_apply || (code[a] == OP_perm3 && b < end && code[b] == OP_apply) || (code[a] == OP_undefined && c < end && code[b] == OP_swap && code[c] == OP_apply));
    if (row.isArgumentList)
        row.apply = code[a] == OP_apply ? a : code[b] == OP_apply ? b : c;
    Vector_append(p->arena, &p->rows, row);
}

/// A template from its marks. The first text stands right in front of the first mark.
static void StackPictures_findTemplates(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    Vector(uint32_t) open = { 0 };
    uint32_t text = 0, scanned = 0;

    for (int i = 0; i < fd->mark_count; i++) {
        uint32_t position = fd->marks[i].pos;
        switch ((int)js_source_mark(fd->marks[i].operand)) {
        case JS_MARK_TEMPLATE: {
            ValueRow row = { .start = ValueUse_None, .isTemplate = true };
            for (; scanned < position; scanned += opcode_info[code[scanned]].size)
                if (code[scanned] != OP_source_loc && code[scanned] != OP_source_range)
                    text = scanned;
            row.key = text;
            row.beginsEmpty = code[text] == OP_push_empty_string || (code[text] == OP_push_atom_value && get_u32(code + text + 1) == JS_ATOM_empty_string);
            row.count = !row.beginsEmpty;
            StackPictures_addRowStep(p, text, (RowStep){ RowStep_Text, p->rows.size, 0 });
            Vector_append(p->arena, &open, p->rows.size);
            Vector_append(p->arena, &p->rows, row);
            break;
        }
        case JS_MARK_TEMPLATE_JOIN: {
            uint32_t number = Vector_last(&open);
            position = StackCode_skipPositions(fd, position);
            if (code[position] == OP_to_propkey) {
                StackPictures_addRowStep(p, position, (RowStep){ RowStep_ToString, number, p->rows.data[number].count });
                position = StackCode_behind(fd, position);
            }
            StackPictures_addRowStep(p, position, (RowStep){ RowStep_Join, number, p->rows.data[number].count++ });
            break;
        }
        case JS_MARK_TEMPLATE_END:
            Vector_removeLast(&open);
            break;
        }
    }
}

static void StackPictures_findRows(StackPictures *p)
{
    const JSFunctionDef *fd = p->fd;
    const uint8_t *code = fd->byte_code.buf;
    uint32_t before[2] = { 0 };

    p->readsLists = true;
    memset(p->initialized, 0, p->variableWords * sizeof *p->initialized);
    p->stack.size = 0;
    StackPictures_follow(p, 0, ValueUse_None);
    for (uint32_t i = 0; i < p->labelCount; i++)
        if (p->labels[i].isReached)
            StackPictures_enter(p, i);
    p->readsLists = false;
    if (p->listItems.size)
        qsort(p->listItems.data, p->listItems.size, sizeof *p->listItems.data, ListItem_compare);
    for (uint32_t first = 0, next; first < p->listItems.size; first = next) {
        for (next = first + 1; next < p->listItems.size && p->listItems.data[next].list == p->listItems.data[first].list; next++) { }
        StackPictures_addList(p, &p->listItems.data[first], next - first);
    }
    for (uint32_t position = 0; position < fd->byte_code.size; position = StackCode_behind(fd, position)) {
        if (code[position] == OP_regexp) {
            StackPictures_addRowStep(p, before[1], (RowStep){ RowStep_RegExpPart });
            StackPictures_addRowStep(p, before[0], (RowStep){ RowStep_RegExpPart });
            StackPictures_addRowStep(p, position, (RowStep){ .kind = RowStep_RegExp, .row = get_u32(code + before[1] + 1), .slot = get_u32(code + before[0] + 1) });
        }
        before[1] = before[0];
        before[0] = position;
    }
    StackPictures_findTemplates(p);
}

/// The second pass asks for entry `i` of what an instruction takes: its row and its place there, as those of an argument of a call. Also finds the objects that only say which names a rest leaves out.
static void StackPictures_useInRow(StackPictures *p, uint32_t position, uint32_t i, uint32_t used, uint32_t *row, uint32_t *slot)
{
    const uint8_t *code = p->fd->byte_code.buf;
    RowStep *step = StackPictures_rowStep(p, position);
    if (code[position] == OP_copy_data_properties && !i) {
        uint32_t excluded = p->stack.data[p->stack.size - 1 - (code[position + 1] >> 5)];
        if (excluded < StackName_ReturnAddress && code[(excluded >> 3) - 1] == OP_object)
            HashMap_add(p->arena, &p->excludedNames, excluded, 0, NULL);
    }
    if (!step)
        return;
    ValueRow *r = step->kind < RowStep_RegExpPart ? &p->rows.data[step->row] : NULL;
    switch (step->kind) {
    case RowStep_Begin:
        if (!i)
            r->start = StackPictures_begin(p, used);
        *row = r->key;
        *slot = i;
        break;
    case RowStep_Element: case RowStep_Join:
        if (i != (step->kind == RowStep_Element ? 2 : 1))
            break;
        *row = r->key;
        *slot = step->slot;
        break;
    case RowStep_ToString:
        *row = r->key;
        *slot = step->slot;
        break;
    case RowStep_Index: case RowStep_Spread: case RowStep_Next: case RowStep_EndOfList: case RowStep_Text: case RowStep_RegExpPart: case RowStep_RegExp:
        break;
    }
}

static bool BytecodeGenerator_makeRow(BytecodeGenerator *g, uint32_t key, CallArguments *c)
{
    RowStep *step = StackPictures_rowStep(&g->pictures, key);
    if (!step || (step->kind != RowStep_Begin && step->kind != RowStep_Text))
        return false;
    c->count = g->pictures.rows.data[step->row].count;
    c->slots = Arena_allocate(g->arena, (c->count + 1) * sizeof *c->slots);
    for (uint32_t i = 0; i < c->count; i++)
        c->slots[i] = BytecodeGenerator_newTemporary(g);
    Vector_append(g->arena, &g->callArguments, c);
    return true;
}

/// The value that a row becomes begins with its registers; one that begins with itself has no `start`.
static void BytecodeGenerator_addRowStarts(BytecodeGenerator *g)
{
    Vector_for(&g->pictures.rows, i) {
        uint32_t key = g->pictures.rows.data[i].key, name = (key + 1) << 3;
        if (StackPictures_info(&g->pictures, name)->start == ValueUse_None)
            Vector_append(g->arena, &g->valueStarts, (struct ValueStart){ key, key + 1, name });
    }
}

static bool StackPictures_beginsRow(const StackPictures *p, uint32_t position)
{
    const RowStep *step = StackPictures_rowStep(p, position);
    return step && (step->kind == RowStep_Begin || step->kind == RowStep_Text);
}

static void BytecodeGenerator_pushNothing(BytecodeGenerator *g, uint32_t name) { Vector_append(g->arena, &g->stack, (StackEntry){ .name = name, .compare = StackEntry_noCompare }); }

/// What stands at `position` belongs to a row and is written here. False: it is an ordinary instruction.
static bool BytecodeGenerator_emitRowStep(BytecodeGenerator *g, int op, const uint8_t *operands, uint32_t position)
{
    RowStep *step = StackPictures_rowStep(&g->pictures, position);
    if (!step)
        return false;
    uint32_t name = (position + 1) << 3;
    ValueRow *r = step->kind < RowStep_RegExpPart ? &g->pictures.rows.data[step->row] : NULL;
    CallArguments *c = r ? BytecodeGenerator_callArguments(g, r->key) : NULL;
    StackEntry a;
    RegisterID *dst;

    switch (step->kind) {
    case RowStep_Begin:
        for (uint32_t i = get_u16(operands); i--;) {
            a = BytecodeGenerator_pop(g);
            BytecodeGenerator_emitMove(g, c->slots[i], a.reg);
            RegisterID_deref(a.reg);
        }
        BytecodeGenerator_pushNothing(g, name);
        return true;
    case RowStep_Index:
        BytecodeGenerator_pushNothing(g, name);
        return true;
    case RowStep_Element:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitMove(g, c->slots[step->slot], a.reg);
        RegisterID_deref(a.reg);
        return true;
    case RowStep_Spread:
        a = BytecodeGenerator_pop(g);
        dst = StackEntry_ownRegister(g, &a);
        emit(g, op_spread, R(c->slots[step->slot]), R(dst));
        RegisterID_deref(dst);
        Vector_last(&g->stack).name = name + 1;
        return true;
    case RowStep_Next:
        Vector_last(&g->stack).name = name;
        return true;
    case RowStep_EndOfList:
        BytecodeGenerator_drop(g);
        a = Vector_takeLast(&g->stack);
        if (r->isArgumentList && r->count == 1 && BitVector_get(&r->spreads, 0))
            dst = RegisterID_ref(c->slots[0]);
        else if (r->isArgumentList && r->count && !get_u16(g->fd->byte_code.buf + r->apply + 1) && !BytecodeGenerator_isTailCall(g, r->apply)) {
            g->spreadCall = r;
            BytecodeGenerator_pushRegister(g, a.name, c->slots[0], false);
            return true;
        } else {
            dst = BytecodeGenerator_destination(g, a.name, c->slots[0]);
            emit(g, op_new_array_with_spread, R(dst), R(c->slots[0]), (int32_t)r->count, (int32_t)g->codeBlock.bitVectors.size);
            Vector_append(g->arena, &g->codeBlock.bitVectors, r->spreads);
        }
        break;
    case RowStep_Text:
        if (!r->beginsEmpty)
            BytecodeGenerator_emitMove(g, c->slots[0], BytecodeGenerator_constantFor(g, op, operands));
        BytecodeGenerator_pushNothing(g, name);
        return true;
    case RowStep_ToString:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitMove(g, c->slots[step->slot], a.reg);
        emit(g, op_to_string, R(c->slots[step->slot]), R(c->slots[step->slot]));
        RegisterID_deref(a.reg);
        BytecodeGenerator_push(g, name, RegisterID_ref(c->slots[step->slot]));
        return true;
    case RowStep_Join:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitMove(g, c->slots[step->slot], a.reg);
        RegisterID_deref(a.reg);
        Vector_last(&g->stack).name = name;
        if (step->slot + 1 != r->count)
            return true;
        BytecodeGenerator_drop(g);
        a.name = name;
        if (r->count == 1)
            dst = RegisterID_ref(c->slots[0]);
        else {
            dst = BytecodeGenerator_destination(g, name, c->slots[0]);
            emit(g, op_strcat, R(dst), R(c->slots[0]), (int32_t)r->count);
        }
        break;
    case RowStep_RegExpPart:
        BytecodeGenerator_pushNothing(g, name);
        return true;
    case RowStep_RegExp:
        BytecodeGenerator_drop(g);
        BytecodeGenerator_drop(g);
        Vector_append(g->arena, &g->regExps, (GeneratorRegExp){ step->row, step->slot });
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_new_reg_exp, R(dst), R(BytecodeGenerator_addConstant(g, GeneratorConstant_RegExp, g->regExps.size - 1)));
        BytecodeGenerator_push(g, name, dst);
        return true;
    }
    for (uint32_t i = c->count; i--;)
        RegisterID_deref(c->slots[i]);
    BytecodeGenerator_pushRegister(g, a.name, dst, false);
    RegisterID_deref(dst);
    return true;
}

/// The names that the rest of an object pattern leaves out: those of the text as one set (emitLoad() of an IdentifierSet), the computed ones each in a register. False: not such an object.
static bool BytecodeGenerator_emitExcludedName(BytecodeGenerator *g, int op, const uint8_t *operands, uint32_t position)
{
    ExcludedNames *e;
    uint32_t name = (position + 1) << 3, depth = op == OP_define_field ? 2 : 3;
    if (op == OP_object && HashMap_find(&g->pictures.excludedNames, name)) {
        BytecodeGenerator_pushNothing(g, name);
        *HashMap_add(g->arena, &g->excludedOf, name, 0, NULL) = g->excludedLists.size;
        Vector_append(g->arena, &g->excludedLists, (ExcludedNames){ 0 });
        return true;
    }
    if ((op != OP_define_field && op != OP_define_array_el) || g->stack.data[g->stack.size - depth].reg)
        return false;
    uint64_t *index = HashMap_find(&g->excludedOf, g->stack.data[g->stack.size - depth].name);
    if (!index)
        return false;
    e = &g->excludedLists.data[*index];
    if (op == OP_define_field)
        Vector_append(g->arena, &e->names, get_u32(operands));
    else
        Vector_append(g->arena, &e->computed, RegisterID_ref(g->stack.data[g->stack.size - 2].reg));
    BytecodeGenerator_drop(g);
    return true;
}

/// op_apply: the arguments lie in one list. With one spread element alone what `spread` gave is that list.
static void BytecodeGenerator_emitCallVarargs(BytecodeGenerator *g, bool isConstruct, uint32_t name, uint32_t position)
{
    bool isTailCall = !isConstruct && BytecodeGenerator_isTailCall(g, position);
    StackEntry list = BytecodeGenerator_pop(g), self = BytecodeGenerator_pop(g), function = BytecodeGenerator_pop(g);
    bool isSuper = isConstruct && BytecodeGenerator_isSuper(g, &function);
    RegisterID *firstFree = BytecodeGenerator_newTemporary(g), *dst = BytecodeGenerator_destination(g, name, NULL);
    if (g->spreadCall) {
        const ValueRow *row = g->spreadCall;
        CallArguments *c = BytecodeGenerator_callArguments(g, row->key);
        g->spreadCall = NULL;
        emit(g, op_call_varargs_with_spread, R(dst), R(function.reg), R(self.reg), R(firstFree), R(c->slots[0]), (int32_t)row->count, (int32_t)g->codeBlock.bitVectors.size);
        Vector_append(g->arena, &g->codeBlock.bitVectors, row->spreads);
        for (uint32_t i = c->count; i--;)
            RegisterID_deref(c->slots[i]);
    } else
        emit(g, isSuper ? op_super_construct_varargs : isConstruct ? op_construct_varargs : isTailCall ? op_tail_call_varargs : op_call_varargs, R(dst), R(function.reg), R(self.reg), R(list.reg), R(firstFree), 0);
    RegisterID_deref(firstFree);
    BytecodeGenerator_push(g, name, dst);
    RegisterID_deref(list.reg);
    RegisterID_deref(self.reg);
    RegisterID_deref(function.reg);
}

/// `import(name, options)`. Which script asks is found out by importModule from its caller.
static void BytecodeGenerator_emitImport(BytecodeGenerator *g, uint32_t name, uint32_t position)
{
    CallArguments *c = BytecodeGenerator_callArguments(g, position);
    FormCall frame;
    BytecodeGenerator_beginImport(g, position);
    BytecodeGenerator_emitMove(g, c->slots[1], g->stack.data[g->stack.size - 2].reg);
    BytecodeGenerator_emitMove(g, c->slots[2], Vector_last(&g->stack).reg);
    BytecodeGenerator_emitMove(g, c->slots[ImportModule_phaseSlot], BytecodeGenerator_addConstant(g, GeneratorConstant_Int, g->fd->byte_code.buf[position + 1]));
    BytecodeGenerator_drop(g);
    BytecodeGenerator_drop(g);
    FormCall_reserveFrame(g, &frame);
    RegisterID *dst = BytecodeGenerator_destination(g, name, NULL);
    emit(g, op_call, R(dst), R(BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, LinkTimeConstant_importModule)), ImportModule_argumentCount, -R(c->slots[0]) + CallFrame_headerSizeInRegisters);
    BytecodeGenerator_push(g, name, dst);
    frame.count = 0;
    FormCall_end(&frame);
    for (uint32_t i = 0; i < c->count; i++)
        RegisterID_deref(c->slots[i]);
}

/// `eval(...list)`: the first of the list is the text if `eval` is the realm's own.
static void BytecodeGenerator_emitEvalWithList(BytecodeGenerator *g, uint32_t name, uint32_t position)
{
    enum { ArgumentCount = 2 };
    GeneratorLabel *isOther = Arena_allocate(g->arena, sizeof *isOther), *end = Arena_allocate(g->arena, sizeof *end);
    StackEntry list = BytecodeGenerator_pop(g), function = BytecodeGenerator_pop(g);
    RegisterID *evalScope = BytecodeGenerator_takeEvalScope(g, function.name), *undefined = BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), *dst = BytecodeGenerator_destination(g, name, function.reg);
    FormCall c;
    BytecodeGenerator_recordJump(g, emit(g, op_jneq_ptr, R(function.reg), R(BytecodeGenerator_addConstant(g, GeneratorConstant_LinkTime, LinkTimeConstant_evalFunction)), 0), op_jneq_ptr, isOther);
    FormCall_begin(g, &c, ArgumentCount);
    FormCall_reserveFrame(g, &c);
    BytecodeGenerator_emitMove(g, c.slots[0], undefined);
    emit(g, op_get_by_val, R(c.slots[1]), R(list.reg), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, 0)));
    BytecodeGenerator_emitCallDirectEval(g, dst, function.reg, ArgumentCount, FormCall_stackOffset(&c), get_u16(g->fd->byte_code.buf + position + 1));
    FormCall_end(&c);
    BytecodeGenerator_emitJump(g, end);
    BytecodeGenerator_bind(g, isOther);
    RegisterID *firstFree = BytecodeGenerator_newTemporary(g);
    emit(g, op_call_varargs, R(dst), R(function.reg), R(evalScope ? evalScope : undefined), R(list.reg), R(firstFree), 0);
    RegisterID_deref(firstFree);
    BytecodeGenerator_bind(g, end);
    BytecodeGenerator_push(g, name, dst);
    RegisterID_deref(list.reg);
    RegisterID_deref(function.reg);
    RegisterID_deref(evalScope);
}

/// Methods, accessors, classes, `super.x`, private fields. The bits of DefinePropertyAttributes: value and writable, configurable or not; what is not named is false.
enum { DefineAttributes_Method = 89, DefineAttributes_Prototype = 74, PropertyAttribute_DontEnum = 1 << 2, PropertyAttribute_Accessor = 1 << 4, PrivateFieldPutKind_Set = 1, PrivateFieldPutKind_Define = 2 };
enum { FunctionName_Plain, FunctionName_Getter, FunctionName_Setter };

/// The place in the constant pool of the function that this value is, or ValueUse_None.
static uint32_t BytecodeGenerator_functionOf(const BytecodeGenerator *g, const StackEntry *e)
{
    const uint8_t *code = g->fd->byte_code.buf;
    if (e->name >= StackName_ReturnAddress || (e->name & 7) || code[(e->name >> 3) - 1] != OP_fclosure)
        return ValueUse_None;
    return get_u32(code + (e->name >> 3));
}

/// A function gets its name with its executable: ecmaName(). Nothing is written for it.
static void BytecodeGenerator_nameFunction(BytecodeGenerator *g, uint32_t function, JSAtom name, uint32_t kind)
{
    *HashMap_add(g->arena, &g->functionNames, function, 0, NULL) = (uint64_t)kind << 32 | name;
}

/// Looks at who takes the function: the name, and the key of a computed method, which becomes a property key before the function is made.
static void BytecodeGenerator_beforeFunction(BytecodeGenerator *g, uint32_t position)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t user = StackCode_behind(g->fd, position), function = get_u32(code + position + 1);
    if (code[user] == OP_set_home_object)
        user = StackCode_behind(g->fd, user);
    if (code[user] == OP_define_method || code[user] == OP_set_name)
        BytecodeGenerator_nameFunction(g, function, get_u32(code + user + 1), code[user] == OP_set_name ? FunctionName_Plain : code[user + 5] & 3);
    if (code[user] == OP_define_method_computed) {
        StackEntry *key = &Vector_last(&g->stack);
        RegisterID *dst = StackEntry_ownRegister(g, key);
        emit(g, op_to_property_key, R(dst), R(dst));
    }
}

static OpcodeID BytecodeGenerator_functionInstruction(const BytecodeGenerator *g, uint32_t function)
{
    switch (UnlinkedCode_kind(g->fd, function)) {
    case JS_FUNC_NORMAL: return op_new_func_exp;
    case JS_FUNC_GENERATOR: return op_new_generator_func_exp;
    case JS_FUNC_ASYNC: return op_new_async_func_exp;
    case JS_FUNC_ASYNC_GENERATOR: return op_new_async_generator_func_exp;
    }
    abort();
}

/// emitPutHomeObject(), for a function that asks for it. A private method always gets one: today's brands are looked up there.
static void BytecodeGenerator_putHomeObject(BytecodeGenerator *g, const StackEntry *function, RegisterID *home, bool isPrivateMethod)
{
    uint32_t index = BytecodeGenerator_functionOf(g, function);
    if (index == ValueUse_None || isPrivateMethod || UnlinkedCode_needsHomeObject(g->fd, index))
        emit(g, op_put_by_id, R(function->reg), JS_ATOM_home_object, R(home), g->fd->is_strict_mode << 1);
}

static void BytecodeGenerator_defineDataProperty(BytecodeGenerator *g, RegisterID *base, RegisterID *name, RegisterID *value, int32_t attributes)
{
    emit(g, op_define_data_property, R(base), R(name), R(value), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, attributes)));
}

static void BytecodeGenerator_emitDefineMethod(BytecodeGenerator *g, JSAtom name, uint32_t flags)
{
    StackEntry function = BytecodeGenerator_pop(g);
    RegisterID *base = Vector_last(&g->stack).reg;
    bool isEnumerable = flags & JS_PROP_ENUMERABLE;

    BytecodeGenerator_putHomeObject(g, &function, base, false);
    switch (flags & 3) {
    case OP_DEFINE_METHOD_METHOD:
        if (isEnumerable)
            BytecodeGenerator_emitPutNamed(g, base, name, function.reg, true);
        else
            BytecodeGenerator_defineDataProperty(g, base, BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, name), function.reg, DefineAttributes_Method);
        break;
    case OP_DEFINE_METHOD_GETTER: case OP_DEFINE_METHOD_SETTER:
        emit(g, (flags & 3) == OP_DEFINE_METHOD_GETTER ? op_put_getter_by_id : op_put_setter_by_id, R(base), (int32_t)name, PropertyAttribute_Accessor | (isEnumerable ? 0 : PropertyAttribute_DontEnum), R(function.reg));
        break;
    }
    RegisterID_deref(function.reg);
}

/// Brands. A private method or accessor is no property: an object has it if it has the brand of the class, and a static one belongs to the class itself. The parser asks behind the function
/// that it has read; here the scope of the name is looked up first, and both come out of it.
static void BytecodeGenerator_putBrand(BytecodeGenerator *g, uint32_t scope, bool isStatic, RegisterID *value)
{
    BytecodeGenerator_resolve(g, ResolvedVariable_Brand, isStatic);
    emit(g, op_put_to_scope, R(g->scopes[scope].scope), isStatic ? JS_ATOM_Private_class_brand : JS_ATOM_Private_brand, R(value), GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Const, ResolveMode_DoNotThrow),
        VirtualRegister_toConstantIndex(R(BytecodeGenerator_addConstant(g, GeneratorConstant_SymbolTable, scope))), isStatic ? PrivateClassBrandOffset : PrivateBrandOffset);
}

/// Which brands the class whose scope is open needs: a method of the one kind or the other.
static bool BytecodeGenerator_needsBrand(const BytecodeGenerator *g, uint32_t scope, bool isStatic)
{
    for (int i = 0; i < g->fd->var_count; i++) {
        const JSVarDef *v = &g->fd->vars[i];
        if (v->scope_level == (int)scope && v->var_kind >= JS_VAR_PRIVATE_METHOD && v->var_kind <= JS_VAR_PRIVATE_GETTER_SETTER && v->is_static_private == isStatic)
            return true;
    }
    return false;
}

/// emitCreatePrivateBrand()
static void BytecodeGenerator_emitCreatePrivateBrand(BytecodeGenerator *g, uint32_t scope)
{
    RegisterID *symbol = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitLinkTimeCall(g, symbol, LinkTimeConstant_createPrivateSymbol, 2,
        (RegisterID *[]){ BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, JS_ATOM_empty_string) });
    BytecodeGenerator_putBrand(g, scope, false, symbol);
    RegisterID_deref(symbol);
}

static void BytecodeGenerator_emitGetPrivateBrand(BytecodeGenerator *g, RegisterID *dst, RegisterID *scope, bool isStatic)
{
    BytecodeGenerator_resolve(g, ResolvedVariable_Brand, isStatic);
    emit(g, op_get_from_scope, R(dst), R(scope), isStatic ? JS_ATOM_Private_class_brand : JS_ATOM_Private_brand, GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Not, 0), 0,
        isStatic ? PrivateClassBrandOffset : PrivateBrandOffset);
}

/// emitInstallPrivateBrand(): `this` of the initializer of the fields gets the brand of its class.
static void BytecodeGenerator_emitInstallPrivateBrand(BytecodeGenerator *g, RegisterID *target)
{
    RegisterID *scope = BytecodeGenerator_newTemporary(g), *brand = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_resolve(g, ResolvedVariable_Brand, false);
    emit(g, op_resolve_scope, R(scope), R(&g->scopeRegister), JS_ATOM_Private_brand, BytecodeGenerator_resolveType(g), BytecodeGenerator_localScopeDepth(g));
    BytecodeGenerator_emitGetPrivateBrand(g, brand, scope, false);
    emit(g, op_set_private_brand, R(target), R(brand));
    RegisterID_deref(brand);
    RegisterID_deref(scope);
}

static void BytecodeGenerator_emitCheckPrivateBrand(BytecodeGenerator *g, RegisterID *base, RegisterID *brand, bool isStatic)
{
    if (!isStatic) {
        emit(g, op_check_private_brand, R(base), R(brand));
        return;
    }
    GeneratorLabel *isGood = Arena_allocate(g->arena, sizeof *isGood);
    BytecodeGenerator_recordJump(g, emit(g, op_jstricteq, R(base), R(brand), 0), op_jstricteq, isGood);
    BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_StaticPrivate, ErrorType_TypeError);
    BytecodeGenerator_bind(g, isGood);
}

static void BytecodeGenerator_emitHasPrivateBrand(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, RegisterID *brand, bool isStatic)
{
    if (!isStatic) {
        emit(g, op_has_private_brand, R(dst), R(base), R(brand));
        return;
    }
    RegisterID *isObject = BytecodeGenerator_newTemporary(g);
    GeneratorLabel *isGood = Arena_allocate(g->arena, sizeof *isGood);
    emit(g, op_is_object, R(isObject), R(base));
    BytecodeGenerator_emitFormJump(g, op_jtrue, isObject, isGood);
    BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_StaticPrivateOfNoObject, ErrorType_TypeError);
    BytecodeGenerator_bind(g, isGood);
    RegisterID_deref(isObject);
    emit(g, op_stricteq, R(dst), R(base), R(brand), 126 | 126 << 8);
}

/// Whether the variable that the instruction at `position` reads is guarded by a brand.
static bool BytecodeGenerator_isPrivateMethod(const BytecodeGenerator *g, uint32_t position, bool *isStatic)
{
    const uint8_t *code = g->fd->byte_code.buf + position;
    if (*code == OP_get_var_ref) {
        const JSClosureVar *v = &g->fd->closure_var[get_u16(code + 1)];
        *isStatic = v->is_static_private;
        return v->is_private_method;
    }
    if (*code != OP_get_loc)
        return false;
    const JSVarDef *v = &g->fd->vars[get_u16(code + 1)];
    *isStatic = v->is_static_private;
    return v->var_kind >= JS_VAR_PRIVATE_METHOD && v->var_kind <= JS_VAR_PRIVATE_GETTER_SETTER;
}

/// The function is read, with the brand of the object looked at first; for `#name in object` the brand alone, and the answer lies where the function would.
static bool BytecodeGenerator_emitPrivateMethod(BytecodeGenerator *g, int op, uint32_t position, uint32_t index)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t user, name = (position + 1) << 3, depth = 1;
    ResolvedVariableKind kind = op == OP_get_var_ref ? ResolvedVariable_Closure : ResolvedVariable_Local;
    bool isStatic;

    if ((op != OP_get_var_ref && op != OP_get_loc) || !BytecodeGenerator_isPrivateMethod(g, position, &isStatic))
        return false;
    user = StackCode_behind(g->fd, position);
    if (code[user] == OP_swap)
        user = StackCode_behind(g->fd, StackCode_behind(g->fd, user)), depth = 2;
    if (code[user] != OP_check_brand && code[user] != OP_private_in)
        abort();
    for (uint32_t at = position; at < user; at += opcode_info[code[at]].size)
        if (code[at] == OP_source_range)
            BytecodeGenerator_enterRange(g, OP_source_range, code + at + 1);
    GeneratorVariable *v = BytecodeGenerator_ownPlace(g, kind, index);
    JSAtom atom = v ? g->fd->vars[index].var_name : g->fd->closure_var[index].var_name;
    RegisterID *base = g->stack.data[g->stack.size - depth].reg, *scope, *brand = NULL, *dst;
    uint32_t type = BytecodeGenerator_resolveType(g), localDepth = BytecodeGenerator_localScopeDepth(g);
    if (v)
        scope = RegisterID_ref(g->scopes[g->fd->vars[index].scope_level].scope);
    else {
        scope = BytecodeGenerator_newTemporary(g);
        BytecodeGenerator_resolve(g, kind, index);
        emit(g, op_resolve_scope, R(scope), R(&g->scopeRegister), (int32_t)atom, type, localDepth);
    }
    brand = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitGetPrivateBrand(g, brand, scope, isStatic);
    if (code[user] == OP_private_in) {
        uint32_t result = (user + 1) << 3;
        dst = BytecodeGenerator_destination(g, result, NULL);
        BytecodeGenerator_emitHasPrivateBrand(g, dst, base, brand, isStatic);
        BytecodeGenerator_push(g, name, dst);
        Vector_last(&g->stack).name = result;
    } else {
        BytecodeGenerator_emitCheckPrivateBrand(g, base, brand, isStatic);
        RegisterID_deref(brand);
        brand = NULL;
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_resolve(g, kind, index);
        if (v && v->kind != PlaceKind_Scope)
            BytecodeGenerator_emitMove(g, dst, g->variables[index]);
        else if (v)
            emit(g, op_get_from_scope, R(dst), R(scope), (int32_t)atom, GeneratorScopes_pack(g, ResolveKind_ResolvedClosureVar, Initialization_Not, 0), localDepth, v->offset);
        else
            emit(g, op_get_from_scope, R(dst), R(scope), (int32_t)atom, GeneratorScopes_pack(g, type, Initialization_Not, 0), localDepth, 0);
        BytecodeGenerator_push(g, name, dst);
    }
    RegisterID_deref(brand);
    RegisterID_deref(scope);
    return true;
}

/// emitCreatePrivateSymbol() for every private field of the class, in the order of the text: a computed name or a method may ask for a field that stands behind it.
static void BytecodeGenerator_emitPrivateFieldNames(BytecodeGenerator *g, uint32_t scope)
{
    for (int i = 0; i < g->fd->var_count; i++) {
        const JSVarDef *v = &g->fd->vars[i];
        if (v->scope_level != (int)scope || v->var_kind != JS_VAR_PRIVATE_FIELD)
            continue;
        RegisterID *symbol = BytecodeGenerator_newTemporary(g);
        BytecodeGenerator_emitLinkTimeCall(g, symbol, LinkTimeConstant_createPrivateSymbol, 2,
            (RegisterID *[]){ BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, v->var_name) });
        BytecodeGenerator_emitPutToScope(g, symbol, ResolvedVariable_Local, i, v->var_name, false, Initialization_Const, ResolveMode_DoNotThrow);
        RegisterID_deref(symbol);
    }
}

/// Constructor and prototype, with the parents of both if the class has a heritage.
static void BytecodeGenerator_emitDefineClass(BytecodeGenerator *g, uint32_t name, JSAtom className, bool hasHeritage)
{
    StackEntry code = BytecodeGenerator_pop(g), superclass = BytecodeGenerator_pop(g);
    uint32_t function = SegmentedVector_at(&g->constants, VirtualRegister_toConstantIndex(R(code.reg)))->value;
    RegisterID *constructor = BytecodeGenerator_destination(g, name, NULL), *prototype;

    if (className != JS_ATOM_NULL)
        BytecodeGenerator_nameFunction(g, function, className, FunctionName_Plain);
    HashMap_add(g->arena, &g->classConstructors, function, 0, NULL);
    uint32_t scope = Vector_last(&g->lexicalScopeStack);
    if (BytecodeGenerator_needsBrand(g, scope, false))
        BytecodeGenerator_emitCreatePrivateBrand(g, scope);
    emit(g, op_new_func_exp, R(constructor), R(&g->scopeRegister), (int32_t)function);
    if (BytecodeGenerator_needsBrand(g, scope, true))
        BytecodeGenerator_putBrand(g, scope, true, constructor);
    BytecodeGenerator_push(g, name, constructor);
    prototype = BytecodeGenerator_destination(g, name + 1, NULL);
    emit(g, op_new_object, R(prototype), 0);
    BytecodeGenerator_push(g, name + 1, prototype);
    if (hasHeritage) {
        RegisterID *null = BytecodeGenerator_addConstant(g, GeneratorConstant_Null, 0), *protoParent = BytecodeGenerator_newTemporary(g), *isConstructor;
        GeneratorLabel *isNull = Arena_allocate(g->arena, sizeof *isNull), *isGood = Arena_allocate(g->arena, sizeof *isGood);
        BytecodeGenerator_emitMove(g, protoParent, null);
        BytecodeGenerator_recordJump(g, emit(g, op_jstricteq, R(superclass.reg), R(null), 0), op_jstricteq, isNull);
        isConstructor = BytecodeGenerator_newTemporary(g);
        emit(g, op_is_constructor, R(isConstructor), R(superclass.reg));
        BytecodeGenerator_emitFormJump(g, op_jtrue, isConstructor, isGood);
        BytecodeGenerator_emitThrowMessage(g, GeneratorMessage_SuperclassIsNoConstructor, ErrorType_TypeError);
        BytecodeGenerator_bind(g, isGood);
        RegisterID_deref(isConstructor);
        emit(g, op_get_by_id, R(protoParent), R(superclass.reg), JS_ATOM_prototype);
        BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_setPrototypeDirectOrThrow, 2, (RegisterID *[]){ constructor, superclass.reg });
        BytecodeGenerator_bind(g, isNull);
        BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_setPrototypeDirectOrThrow, 2, (RegisterID *[]){ prototype, protoParent });
        RegisterID_deref(protoParent);
    }
    if (UnlinkedCode_needsHomeObject(g->fd, function))
        emit(g, op_put_by_id, R(constructor), JS_ATOM_home_object, R(prototype), g->fd->is_strict_mode << 1);
    BytecodeGenerator_defineDataProperty(g, prototype, BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, JS_ATOM_constructor), constructor, DefineAttributes_Method);
    BytecodeGenerator_defineDataProperty(g, constructor, BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, JS_ATOM_prototype), prototype, DefineAttributes_Prototype);
    BytecodeGenerator_emitPrivateFieldNames(g, scope);
    RegisterID_deref(superclass.reg);
    RegisterID_deref(code.reg);
}

/// The name of a property if the key is a text that stands there, JS_ATOM_NULL if the key has to be looked at when the program runs.
static JSAtom BytecodeGenerator_nameOfKey(const BytecodeGenerator *g, const RegisterID *key)
{
    if (!VirtualRegister_isConstant(R(key)))
        return JS_ATOM_NULL;
    const GeneratorConstant *c = SegmentedVector_at(&g->constants, VirtualRegister_toConstantIndex(R(key)));
    return c->kind == GeneratorConstant_Atom && !__JS_AtomIsTaggedInt(c->value) ? (JSAtom)c->value : JS_ATOM_NULL;
}

/// `super.x` and `super[x]`: found in the prototype of the home object, read for `this`.
static void BytecodeGenerator_emitGetSuper(BytecodeGenerator *g, RegisterID *dst, RegisterID *base, RegisterID *thisValue, RegisterID *key)
{
    JSAtom name = BytecodeGenerator_nameOfKey(g, key);
    if (name != JS_ATOM_NULL)
        emit(g, op_get_by_id_with_this, R(dst), R(base), R(thisValue), (int32_t)name);
    else
        emit(g, op_get_by_val_with_this, R(dst), R(base), R(thisValue), R(key));
}

/// emitReturn() in the constructor of a class without a heritage: what is no object gives way to `this`.
static void BytecodeGenerator_emitConstructorReturn(BytecodeGenerator *g, RegisterID *value)
{
    RegisterID *isObject = BytecodeGenerator_newTemporary(g);
    GeneratorLabel *past = Arena_allocate(g->arena, sizeof *past);
    emit(g, op_is_object, R(isObject), R(value));
    BytecodeGenerator_emitFormJump(g, op_jtrue, isObject, past);
    emit(g, op_ret, R(&g->thisRegister));
    BytecodeGenerator_bind(g, past);
    RegisterID_deref(isObject);
}

/// An error whose text names the function, or has no name if the function has none.
static void BytecodeGenerator_emitThrowNamed(BytecodeGenerator *g, const char *text, const char *textWithoutName)
{
    char spelling[ATOM_GET_STR_BUF_SIZE], message[ATOM_GET_STR_BUF_SIZE + 96];
    const char *name = g->fd->func_name == JS_ATOM_NULL ? "" : JS_AtomGetStr(g->ctx, spelling, sizeof spelling, g->fd->func_name);
    snprintf(message, sizeof message, *name ? text : textWithoutName, " ", name);
    JSAtom owned = JS_NewAtom(g->ctx, message);
    if (owned == JS_ATOM_NULL)
        crashBecauseMemoryIsExhausted("the message of an error");
    Vector_append(g->arena, &g->ownedNames, owned);
    emit(g, op_throw_static_error, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, (int32_t)owned)), ErrorType_TypeError);
}

/// The middle of emitReturn() for a derived constructor. The parser asks `check_ctor_return` and jumps behind it: an object goes to `label` with the value, `undefined` goes on to `this`.
static void BytecodeGenerator_emitDerivedReturn(BytecodeGenerator *g, uint32_t label)
{
    RegisterID *value, *isObject = BytecodeGenerator_newTemporary(g);
    GeneratorLabel *isUndefined = Arena_allocate(g->arena, sizeof *isUndefined);
    BytecodeGenerator_drop(g);
    value = Vector_last(&g->stack).reg;
    emit(g, op_is_object, R(isObject), R(value));
    BytecodeGenerator_reach(g, label, false);
    BytecodeGenerator_emitFormJump(g, op_jtrue, isObject, &g->labels[label]);
    BytecodeGenerator_recordJump(g, emit(g, op_jstricteq, R(value), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0)), 0), op_jstricteq, isUndefined);
    BytecodeGenerator_emitThrowNamed(g, "Cannot return a non-object type in the constructor of a derived class%s%s.", "Cannot return a non-object type in the constructor of a derived class.");
    BytecodeGenerator_bind(g, isUndefined);
    RegisterID_deref(isObject);
}

/// A derived class without a constructor of its own: `constructor(...args) { super(...args); }`.
static void BytecodeGenerator_emitDefaultSuper(BytecodeGenerator *g, uint32_t name)
{
    RegisterID *arguments = BytecodeGenerator_newTemporary(g), *dst, *firstFree;
    emit(g, op_create_rest, R(arguments), 0);
    dst = BytecodeGenerator_destination(g, name, NULL);
    emit(g, op_get_prototype_of, R(dst), R(&g->calleeRegister));
    firstFree = BytecodeGenerator_newTemporary(g);
    emit(g, op_super_construct_varargs, R(dst), R(dst), R(g->newTargetRegister), R(arguments), R(firstFree), 0);
    RegisterID_deref(firstFree);
    RegisterID_deref(arguments);
    BytecodeGenerator_push(g, name, dst);
}

/// `get [k]() {}` and `set [k](v) {}`.
static void BytecodeGenerator_emitComputedAccessor(BytecodeGenerator *g, uint8_t flags)
{
    StackEntry function = BytecodeGenerator_pop(g), key = BytecodeGenerator_pop(g);
    RegisterID *base = Vector_last(&g->stack).reg;
    BytecodeGenerator_putHomeObject(g, &function, base, false);
    emit(g, op_set_function_name, R(function.reg), R(key.reg));
    emit(g, (flags & 3) == OP_DEFINE_METHOD_GETTER ? op_put_getter_by_val : op_put_setter_by_val, R(base), R(key.reg), PropertyAttribute_Accessor | (flags & JS_PROP_ENUMERABLE ? 0 : PropertyAttribute_DontEnum), R(function.reg));
    RegisterID_deref(key.reg);
    RegisterID_deref(function.reg);
}

/// emitReturn(): the end of a way out, also behind the last `finally` block.
static void BytecodeGenerator_emitReturn(BytecodeGenerator *g, RegisterID *value)
{
    if (g->settleType) {
        emit(g, op_mov, R(g->settleType), R(BytecodeGenerator_addConstant(g, GeneratorConstant_Int, CompletionType_Return)));
        BytecodeGenerator_emitMove(g, g->settleValue, value);
        BytecodeGenerator_emitJump(g, g->settleLabel);
        return;
    }
    if (g->specializationKind == CodeForConstruct && g->constructorKind != ConstructorKind_Extends && value != &g->thisRegister)
        BytecodeGenerator_emitConstructorReturn(g, value);
    emit(g, op_ret, R(value));
}

static uint32_t StackCode_firstMark(const JSFunctionDef *fd, uint32_t position)
{
    uint32_t low = 0, high = fd->mark_count;
    while (low < high) {
        uint32_t middle = (low + high) / 2;
        if ((uint32_t)fd->marks[middle].pos < position)
            low = middle + 1;
        else
            high = middle;
    }
    return low;
}

/// The name of the first property of an object pattern, JS_ATOM_NULL if it is computed or a rest, or if there is none.
static JSAtom StackCode_patternName(const JSFunctionDef *fd, uint32_t position)
{
    for (uint32_t i = StackCode_firstMark(fd, position); i + 1 < (uint32_t)fd->mark_count; i++) {
        uint32_t mark = js_source_mark(fd->marks[i].operand);
        if (mark == JS_MARK_PATTERN_END)
            break;
        if (mark == JS_MARK_PATTERN_NAME)
            return js_source_mark_value(fd->marks[i].operand) | js_source_mark_value(fd->marks[i + 1].operand) << 16;
    }
    return JS_ATOM_NULL;
}

/// emitRequireObjectCoercibleForDestructuring(), and emitRequireObjectCoercible() in front of a key if `isAccess`.
static void BytecodeGenerator_emitRequireObjectCoercible(BytecodeGenerator *g, RegisterID *value, JSAtom name, bool isAccess)
{
    GeneratorLabel *isGood = Arena_allocate(g->arena, sizeof *isGood);
    char spelling[ATOM_GET_STR_BUF_SIZE], message[ATOM_GET_STR_BUF_SIZE + 64];
    BytecodeGenerator_emitFormJump(g, op_jnundefined_or_null, value, isGood);
    if (name == JS_ATOM_NULL)
        BytecodeGenerator_emitThrowMessage(g, isAccess ? GeneratorMessage_AccessOfNothing : GeneratorMessage_PatternOfNothing, ErrorType_TypeError);
    else {
        snprintf(message, sizeof message, "Cannot destructure property '%s' from null or undefined value", JS_AtomGetStr(g->ctx, spelling, sizeof spelling, name));
        JSAtom owned = JS_NewAtom(g->ctx, message);
        if (owned == JS_ATOM_NULL)
            crashBecauseMemoryIsExhausted("the message of an error");
        Vector_append(g->arena, &g->ownedNames, owned);
        emit(g, op_throw_static_error, R(BytecodeGenerator_addConstant(g, GeneratorConstant_Atom, (int32_t)owned)), ErrorType_TypeError);
    }
    BytecodeGenerator_bind(g, isGood);
}

static bool BytecodeGenerator_isInteger(const BytecodeGenerator *g, const RegisterID *r)
{
    return VirtualRegister_isConstant(R(r)) && SegmentedVector_at(&g->constants, VirtualRegister_toConstantIndex(R(r)))->kind == GeneratorConstant_Int;
}

/// The spread element of a list whose length nobody knows here, for want of a row: emitEnumeration() around put_by_val_direct and inc.
static void BytecodeGenerator_emitAppend(BytecodeGenerator *g, uint32_t name)
{
    StackEntry iterable = BytecodeGenerator_pop(g), index = BytecodeGenerator_pop(g);
    RegisterID *list = Vector_last(&g->stack).reg, *next, *iterator, *value, *done, *place = StackEntry_ownRegister(g, &index);
    GeneratorLabel *turn = Arena_allocate(g->arena, sizeof *turn), *end = Arena_allocate(g->arena, sizeof *end);
    uint32_t outer = BytecodeGenerator_currentHandler(g, 0), body;
    StackEntry_ownRegister(g, &iterable);
    next = BytecodeGenerator_newTemporary(g);
    iterator = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_emitIteratorOpen(g, iterator, next, iterable.reg, true);
    value = BytecodeGenerator_newTemporary(g);
    done = BytecodeGenerator_newTemporary(g);
    BytecodeGenerator_bind(g, turn);
    BytecodeGenerator_emitLoopHint(g);
    BytecodeGenerator_emitIteratorNext(g, done, value, iterable.reg, next, iterator);
    BytecodeGenerator_emitFormJump(g, op_jtrue, done, end);
    BytecodeGenerator_cover(g, g->coverStart, g->coverHandler);
    body = g->codeBlock.writer.position;
    emit(g, op_put_by_val_direct, R(list), R(place), R(value), g->fd->is_strict_mode);
    emit(g, op_inc, R(place));
    Vector_append(g->arena, &g->handlers, (GeneratorHandler){ .label = ValueUse_None, .outer = outer, .iterator = iterator, .next = next, .iterable = iterable.reg });
    BytecodeGenerator_cover(g, body, g->handlers.size - 1);
    g->coveredUntil = g->codeBlock.writer.position;
    BytecodeGenerator_emitJump(g, turn);
    BytecodeGenerator_bind(g, end);
    RegisterID_deref(done);
    RegisterID_deref(value);
    RegisterID_deref(iterator);
    RegisterID_deref(next);
    RegisterID_deref(iterable.reg);
    BytecodeGenerator_pushRegister(g, name + 1, place, false);
    RegisterID_deref(place);
}

static void BytecodeGenerator_emitUsingCheck(BytecodeGenerator *g, bool isAsync, uint32_t name);
static void BytecodeGenerator_beginDisposal(BytecodeGenerator *g, bool hasAwaitUsing);
static void BytecodeGenerator_emitDispose(BytecodeGenerator *g, uint32_t slot, bool isAsync);
static void BytecodeGenerator_endDisposal(BytecodeGenerator *g);

#include "jsc/bytecompiler/BytecodeGeneratorIntrinsics.c"

static FormResult BytecodeGenerator_emitForm(BytecodeGenerator *g, int op, const uint8_t *operands, uint32_t position, uint32_t *follows)
{
    const uint8_t *code = g->fd->byte_code.buf;
    uint32_t name = (position + 1) << 3, size = g->stack.size;
    StackEntry a, b, c, *top = g->stack.data + size;
    RegisterID *dst, *r;

    switch (op) {
    case OP_intrinsic:
        return BytecodeGenerator_emitIntrinsic(g, operands, name);
    case OP_fclosure: {
        uint32_t function = get_u32(operands);
        BytecodeGenerator_beforeFunction(g, position);
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, BytecodeGenerator_functionInstruction(g, function), R(dst), R(&g->scopeRegister), (int32_t)function);
        BytecodeGenerator_push(g, name, dst);
        return Form_GoesOn;
    }
    case OP_set_name:
        if (BytecodeGenerator_functionOf(g, &top[-1]) == ValueUse_None)
            return Form_IsNotKnown;
        return Form_GoesOn;
    case OP_set_home_object:
        BytecodeGenerator_putHomeObject(g, &top[-1], top[-2].reg, code[StackCode_behind(g->fd, position)] == OP_set_name);
        return Form_GoesOn;
    case OP_define_method:
        BytecodeGenerator_emitDefineMethod(g, get_u32(operands), operands[4]);
        return Form_GoesOn;
    case OP_define_method_computed:
        if ((operands[0] & 3) != OP_DEFINE_METHOD_METHOD) {
            BytecodeGenerator_emitComputedAccessor(g, operands[0]);
            return Form_GoesOn;
        }
        c = BytecodeGenerator_pop(g);
        b = BytecodeGenerator_pop(g);
        r = Vector_last(&g->stack).reg;
        BytecodeGenerator_putHomeObject(g, &c, r, false);
        emit(g, op_set_function_name, R(c.reg), R(b.reg));
        if (operands[0] & JS_PROP_ENUMERABLE)
            emit(g, op_put_by_val_direct, R(r), R(b.reg), R(c.reg), g->fd->is_strict_mode);
        else
            BytecodeGenerator_defineDataProperty(g, r, b.reg, c.reg, DefineAttributes_Method);
        RegisterID_deref(b.reg);
        RegisterID_deref(c.reg);
        return Form_GoesOn;
    case OP_define_class:
        BytecodeGenerator_emitDefineClass(g, name, get_u32(operands), operands[4] & JS_DEFINE_CLASS_HAS_HERITAGE);
        return Form_GoesOn;
    case OP_define_class_computed:
        BytecodeGenerator_emitDefineClass(g, name + 1, JS_ATOM_NULL, operands[4] & JS_DEFINE_CLASS_HAS_HERITAGE);
        top = g->stack.data + g->stack.size;
        emit(g, op_set_function_name, R(top[-2].reg), R(top[-3].reg));
        top[-3].name = name;
        return Form_GoesOn;
    case OP_to_object:
        if (code[StackCode_behind(g->fd, position)] == OP_put_loc && g->fd->vars[get_u16(code + StackCode_behind(g->fd, position) + 1)].var_name == JS_ATOM__with_)
        {
            top[-1].name = name;
            return Form_GoesOn;
        }
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitRequireObjectCoercible(g, a.reg, StackCode_patternName(g->fd, position + 1), false);
        BytecodeGenerator_pushRegister(g, name, a.reg, false);
        RegisterID_deref(a.reg);
        return Form_GoesOn;
    case OP_to_propkey2:
        b = BytecodeGenerator_pop(g);
        a = BytecodeGenerator_pop(g);
        if (code[StackCode_behind(g->fd, position)] == OP_dup2 && !BytecodeGenerator_isInteger(g, b.reg))
            BytecodeGenerator_emitRequireObjectCoercible(g, a.reg, JS_ATOM_NULL, true);
        BytecodeGenerator_pushRegister(g, name, a.reg, !a.reg->isTemporary && BytecodeGenerator_leftHandSideNeedsCopy(g, name, position + 1));
        if (BytecodeGenerator_isInteger(g, b.reg))
            BytecodeGenerator_pushRegister(g, name + 1, b.reg, false);
        else {
            dst = BytecodeGenerator_destination(g, name + 1, b.reg);
            emit(g, op_to_property_key_or_number, R(dst), R(b.reg));
            BytecodeGenerator_push(g, name + 1, dst);
        }
        RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        return Form_GoesOn;
    case OP_delete_var: {
        uint32_t type = BytecodeGenerator_resolveType(g);
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_resolve_scope, R(dst), R(&g->scopeRegister), (int32_t)get_u32(operands), type, BytecodeGenerator_localScopeDepth(g));
        emit(g, op_del_by_id, R(dst), R(dst), (int32_t)get_u32(operands), 0);
        BytecodeGenerator_push(g, name, dst);
        return Form_GoesOn;
    }
    case OP_make_loc_ref: case OP_make_arg_ref: case OP_make_var_ref_ref: case OP_make_var_ref:
        BytecodeGenerator_makeReference(g, name, position, false);
        return Form_GoesOn;
    case OP_get_ref_value:
        BytecodeGenerator_emitGetReference(g, name + 2);
        return Form_GoesOn;
    case OP_put_ref_value:
        BytecodeGenerator_emitPutReference(g);
        return Form_GoesOn;
    case OP_import:
        BytecodeGenerator_emitImport(g, name, position);
        return Form_GoesOn;
    case OP_apply_eval:
        BytecodeGenerator_emitEvalWithList(g, name, position);
        return Form_GoesOn;
    case OP_append:
        BytecodeGenerator_emitAppend(g, name);
        return Form_GoesOn;
    case OP_check_ctor:
        return Form_GoesOn;
    case OP_init_ctor:
        BytecodeGenerator_emitDefaultSuper(g, name);
        return Form_GoesOn;
    case OP_check_ctor_return:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_pushRegister(g, name, a.reg, false);
        RegisterID_deref(a.reg);
        BytecodeGenerator_pushNothing(g, name + 1);
        return Form_GoesOn;
    case OP_if_false:
        if (top[-1].name >= StackName_ReturnAddress || code[(top[-1].name >> 3) - 1] != OP_check_ctor_return || (top[-1].name & 7) != 1)
            return Form_IsNotKnown;
        BytecodeGenerator_emitDerivedReturn(g, get_u32(operands));
        return Form_GoesOn;
    case OP_return_undef:
        BytecodeGenerator_emitReturn(g, g->specializationKind == CodeForConstruct ? &g->thisRegister : BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        *follows = ValueUse_None;
        return Form_FollowsLabel;
    case OP_return:
        a = BytecodeGenerator_pop(g);
        BytecodeGenerator_emitReturn(g, a.reg);
        RegisterID_deref(a.reg);
        *follows = ValueUse_None;
        return Form_FollowsLabel;
    case OP_special_object:
        if (operands[0] == OP_SPECIAL_OBJECT_THIS_FUNC)
            BytecodeGenerator_pushRegister(g, name, &g->calleeRegister, false);
        else if (operands[0] == OP_SPECIAL_OBJECT_HOME_OBJECT) {
            dst = BytecodeGenerator_destination(g, name, NULL);
            emit(g, op_get_by_id, R(dst), R(&g->calleeRegister), JS_ATOM_home_object);
            BytecodeGenerator_push(g, name, dst);
        } else if (operands[0] == OP_SPECIAL_OBJECT_NEW_TARGET)
            BytecodeGenerator_pushRegister(g, name, g->specializationKind == CodeForConstruct ? &g->thisRegister : BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), false);
        else if (operands[0] == OP_SPECIAL_OBJECT_IMPORT_META)
            BytecodeGenerator_emitImportMeta(g, name);
        else if (operands[0] == OP_SPECIAL_OBJECT_HOLDS_SELF)
            BytecodeGenerator_pushRegister(g, name, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0), false);
        else
            return Form_IsNotKnown;
        return Form_GoesOn;
    case OP_get_super:
        a = BytecodeGenerator_pop(g);
        dst = BytecodeGenerator_destination(g, name, a.reg);
        emit(g, op_get_prototype_of, R(dst), R(a.reg));
        BytecodeGenerator_push(g, name, dst);
        RegisterID_deref(a.reg);
        return Form_GoesOn;
    case OP_get_array_el: case OP_get_super_value: {
        if (op == OP_get_array_el && !BytecodeGenerator_isSuper(g, &top[-2]))
            return Form_IsNotKnown;
        c = BytecodeGenerator_pop(g);
        b = BytecodeGenerator_pop(g);
        a = op == OP_get_array_el ? Vector_last(&g->stack) : BytecodeGenerator_pop(g);
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_emitGetSuper(g, dst, b.reg, a.reg, c.reg);
        BytecodeGenerator_push(g, name, dst);
        if (op == OP_get_super_value)
            RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        RegisterID_deref(c.reg);
        return Form_GoesOn;
    }
    case OP_put_super_value: {
        StackEntry value = BytecodeGenerator_pop(g);
        c = BytecodeGenerator_pop(g);
        b = BytecodeGenerator_pop(g);
        a = BytecodeGenerator_pop(g);
        JSAtom property = BytecodeGenerator_nameOfKey(g, c.reg);
        if (property != JS_ATOM_NULL)
            emit(g, op_put_by_id_with_this, R(b.reg), R(a.reg), (int32_t)property, R(value.reg), g->fd->is_strict_mode);
        else
            emit(g, op_put_by_val_with_this, R(b.reg), R(a.reg), R(c.reg), R(value.reg), g->fd->is_strict_mode);
        RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        RegisterID_deref(c.reg);
        RegisterID_deref(value.reg);
        return Form_GoesOn;
    }
    case OP_add_brand:
        b = BytecodeGenerator_pop(g);
        a = BytecodeGenerator_pop(g);
        if (a.name != b.name && StackPictures_opOf(&g->pictures, a.name) != OP_null)
            BytecodeGenerator_emitInstallPrivateBrand(g, a.reg);
        RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        return Form_GoesOn;
    case OP_private_in:
        b = BytecodeGenerator_pop(g);
        a = BytecodeGenerator_pop(g);
        if (b.name == name)
            dst = RegisterID_ref(b.reg);
        else {
            dst = BytecodeGenerator_destination(g, name, NULL);
            emit(g, op_has_private_name, R(dst), R(a.reg), R(b.reg));
        }
        BytecodeGenerator_push(g, name, dst);
        RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        return Form_GoesOn;
    case OP_private_symbol:
        *follows = StackCode_behind(g->fd, StackCode_behind(g->fd, position));
        return Form_GoesTo;
    case OP_get_private_field:
        b = BytecodeGenerator_pop(g);
        a = BytecodeGenerator_pop(g);
        dst = BytecodeGenerator_destination(g, name, a.reg);
        emit(g, op_get_private_name, R(dst), R(a.reg), R(b.reg));
        BytecodeGenerator_push(g, name, dst);
        RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        return Form_GoesOn;
    case OP_put_private_field: case OP_define_private_field:
        c = BytecodeGenerator_pop(g);
        b = BytecodeGenerator_pop(g);
        a = op == OP_put_private_field ? BytecodeGenerator_pop(g) : Vector_last(&g->stack);
        if (op == OP_put_private_field)
            emit(g, op_put_private_name, R(a.reg), R(c.reg), R(b.reg), PrivateFieldPutKind_Set);
        else
            emit(g, op_put_private_name, R(a.reg), R(b.reg), R(c.reg), PrivateFieldPutKind_Define);
        if (op == OP_put_private_field)
            RegisterID_deref(a.reg);
        RegisterID_deref(b.reg);
        RegisterID_deref(c.reg);
        return Form_GoesOn;
    case OP_for_in_start:
        BytecodeGenerator_emitForInStart(g, position, name);
        return Form_GoesOn;
    case OP_for_in_next:
        *follows = BytecodeGenerator_emitForInNext(g, position, name);
        return Form_FollowsLabel;
    case OP_for_of_start: {
        uint32_t handler = BytecodeGenerator_currentHandler(g, 0), next = StackCode_skipPositions(g->fd, position + 1);
        a = BytecodeGenerator_pop(g);
        r = StackEntry_ownRegister(g, &a);
        dst = BytecodeGenerator_destination(g, name, NULL);
        BytecodeGenerator_push(g, name, dst);
        RegisterID *method = BytecodeGenerator_destination(g, name + 1, NULL);
        BytecodeGenerator_push(g, name + 1, method);
        bool isPattern = HashMap_find(&g->pictures.patterns, name + 2);
        BytecodeGenerator_emitIteratorOpen(g, dst, method, r, !isPattern && code[next] != OP_iterator_close);
        g->stack.data[g->stack.size - 2].rhs = r;
        RegisterID *done = isPattern ? BytecodeGenerator_newTemporary(g) : NULL;
        Vector_last(&g->stack).rhs = done;
        if (done && code[next] != OP_for_of_next)
            BytecodeGenerator_emitMove(g, done, BytecodeGenerator_addConstant(g, GeneratorConstant_False, 0));
        BytecodeGenerator_addHandler(g, name + 2, (GeneratorHandler){ .label = ValueUse_None, .outer = handler, .iterator = dst, .next = method, .iterable = r, .done = done });
        Vector_append(g->arena, &g->stack, (StackEntry){ .name = name + 2, .compare = StackEntry_noCompare });
        return Form_GoesOn;
    }
    case OP_for_of_next: {
        uint32_t handler = size - 1 - operands[0];
        uint64_t *end = HashMap_find(&g->pictures.iterationEnds, position);
        StackEntry *next = &g->stack.data[handler - 1], *iterator = &g->stack.data[handler - 2];
        RegisterID *iterable = iterator->rhs, *value = BytecodeGenerator_destination(g, name + 3, NULL), *done;
        if (end) {
            uint32_t jump = StackCode_skipPositions(g->fd, position + 2), body = get_u32(code + jump + 1);
            done = BytecodeGenerator_newTemporary(g);
            BytecodeGenerator_emitLoopHint(g);
            BytecodeGenerator_emitIteratorNext(g, done, value, iterable, next->reg, iterator->reg);
            StackEntry kept[3];
            memcpy(kept, iterator, sizeof kept);
            g->stack.size -= 3;
            BytecodeGenerator_reach(g, *end, false);
            BytecodeGenerator_emitFormJump(g, op_jtrue, done, &g->labels[*end]);
            g->stack.size += 3;
            memcpy(&g->stack.data[g->stack.size - 3], kept, sizeof kept);
            RegisterID_deref(done);
            BytecodeGenerator_push(g, name + 3, value);
            BytecodeGenerator_reach(g, body, false);
            *follows = body;
            return Form_FollowsLabel;
        }
        GeneratorLabel *isDone = Arena_allocate(g->arena, sizeof *isDone), *past = Arena_allocate(g->arena, sizeof *past);
        bool isFirst;
        HashMap_add(g->arena, &g->steppedPatterns, g->stack.data[handler].name, 0, &isFirst);
        done = next->rhs;
        if (!isFirst)
            BytecodeGenerator_emitFormJump(g, op_jtrue, done, isDone);
        BytecodeGenerator_emitIteratorNext(g, done, value, iterable, next->reg, iterator->reg);
        BytecodeGenerator_emitFormJump(g, op_jfalse, done, past);
        BytecodeGenerator_bind(g, isDone);
        BytecodeGenerator_emitMove(g, value, BytecodeGenerator_addConstant(g, GeneratorConstant_Undefined, 0));
        BytecodeGenerator_bind(g, past);
        BytecodeGenerator_push(g, name + 3, value);
        BytecodeGenerator_pushRegister(g, name + 4, done, false);
        return Form_GoesOn;
    }
    case OP_iterator_close: {
        GeneratorLabel *past;
        if (!top[-3].rhs)
            return Form_IsNotKnown;
        past = Arena_allocate(g->arena, sizeof *past);
        BytecodeGenerator_emitIteratorClose(g, top[-3].reg, top[-2].reg, top[-3].rhs, top[-2].rhs, false, past);
        BytecodeGenerator_bind(g, past);
        for (int i = 0; i < 3; i++)
            BytecodeGenerator_drop(g);
        return Form_GoesOn;
    }
    case OP_define_array_el:
        c = BytecodeGenerator_pop(g);
        emit(g, op_put_by_val_direct, R(top[-3].reg), R(top[-2].reg), R(c.reg), g->fd->is_strict_mode);
        RegisterID_deref(c.reg);
        return Form_GoesOn;
    case OP_set_name_computed:
        emit(g, op_set_function_name, R(top[-1].reg), R(top[-2].reg));
        return Form_GoesOn;
    case OP_rest:
        dst = BytecodeGenerator_destination(g, name, NULL);
        emit(g, op_create_rest, R(dst), get_u16(operands));
        BytecodeGenerator_push(g, name, dst);
        return Form_GoesOn;
    case OP_set_proto: {
        b = BytecodeGenerator_pop(g);
        RegisterID *arguments[2] = { Vector_last(&g->stack).reg, b.reg };
        BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_setPrototypeDirect, 2, arguments);
        RegisterID_deref(b.reg);
        return Form_GoesOn;
    }
    case OP_using_check:
        BytecodeGenerator_emitUsingCheck(g, operands[0], name);
        return Form_GoesOn;
    case OP_using_dispose_init:
        BytecodeGenerator_beginDisposal(g, operands[0]);
        return Form_GoesOn;
    case OP_using_dispose:
    case OP_using_dispose_async:
        BytecodeGenerator_emitDispose(g, get_u16(operands), op == OP_using_dispose_async);
        return Form_GoesOn;
    case OP_using_dispose_end:
        BytecodeGenerator_endDisposal(g);
        return Form_GoesOn;
    case OP_apply:
        BytecodeGenerator_emitCallVarargs(g, get_u16(operands), name, position);
        return Form_GoesOn;
    case OP_copy_data_properties: {
        uint32_t mask = operands[0], count = 2;
        uint64_t *index = HashMap_find(&g->excludedOf, top[-1 - (int)(mask >> 5)].name);
        ExcludedNames *e = index && !top[-1 - (int)(mask >> 5)].reg ? &g->excludedLists.data[*index] : NULL;
        RegisterID *arguments[3 + (e ? e->computed.size : 0)];
        arguments[0] = top[-1 - (int)(mask & 3)].reg;
        arguments[1] = top[-1 - (int)(mask >> 2 & 7)].reg;
        if (e) {
            arguments[count++] = BytecodeGenerator_addConstant(g, GeneratorConstant_Int, g->identifierSets.size);
            Vector_append(g->arena, &g->identifierSets, (GeneratorIdentifierSet){ e->names.data, e->names.size });
            Vector_for(&e->computed, i)
                arguments[count++] = e->computed.data[i];
        }
        BytecodeGenerator_emitLinkTimeCall(g, NULL, LinkTimeConstant_copyDataProperties, count, arguments);
        if (e)
            Vector_for(&e->computed, i)
                RegisterID_deref(e->computed.data[i]);
        return Form_GoesOn;
    }
    }
    return Form_IsNotKnown;
}
