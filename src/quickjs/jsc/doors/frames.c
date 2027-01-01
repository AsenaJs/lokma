/// Calls and frames for the shared half on the new core: the bodies of the doors of engine/calls/calls.c, core/objects.c and borders/doors.h that ask who runs. Read behind the shared half, in one unit
/// with it, for some of its functions are static.

JSValue js_call_directly(JSContext *ctx, JSValueConst func_obj, JSValueConst this_obj, int argc, JSValueConst *argv) { return JSC_call(ctx, func_obj, this_obj, (uint32_t)argc, argv); }

/// `flags` says today whether argv may be written to: the frame has copies.
JSValue JS_CallConstructorInternal(JSContext *ctx, JSValueConst func_obj, JSValueConst new_target, int argc, JSValueConst *argv, int flags)
{
    (void)flags;
    return JSC_construct(ctx, func_obj, (uint32_t)argc, argv, new_target);
}

/// Borrowed. NULL and an exception for a revoked proxy.
JSContext *JS_GetFunctionRealm(JSContext *ctx, JSValueConst func_obj)
{
    while (JSValue_isCell(func_obj) && JSValue_asCell(func_obj)->type >= ObjectType) {
        const JSCell *cell = JSValue_asCell(func_obj);
        if (cell->type == ProxyObjectType) {
            const ProxyObject *proxy = (const ProxyObject *)(const void *)cell;
            if (!JSValue_isCell(proxy->internalFields[ProxyObject_Handler])) {
                JS_ThrowTypeErrorRevokedProxy(ctx);
                return NULL;
            }
            func_obj = proxy->internalFields[ProxyObject_Target];
        } else if (JSCell_classInfo(cell) == &JSBoundFunction_info)
            func_obj = JSValue_fromCell(((const JSBoundFunction *)(const void *)cell)->targetFunction);
        else if (cell->type == JSFunctionType)
            return JSCell_structure(cell)->realm;
        else
            break;
    }
    return ctx;
}

JSValue js_create_from_ctor(JSContext *ctx, JSValueConst ctor, int class_id)
{
    if (JS_IsUndefined(ctor))
        return JS_NewObjectProtoClass(ctx, ctx->class_proto[class_id], class_id);
    JSValue proto = JS_GetProperty(ctx, ctor, JS_ATOM_prototype);
    if (JS_IsException(proto))
        return proto;
    if (!JS_IsObject(proto)) {
        JS_FreeValue(ctx, proto);
        JSContext *realm = JS_GetFunctionRealm(ctx, ctor);
        if (!realm)
            return JS_EXCEPTION;
        proto = js_dup(realm->class_proto[class_id]);
    }
    JSValue made = JS_NewObjectProtoClass(ctx, proto, class_id);
    JS_FreeValue(ctx, proto);
    return made;
}

void js_class_set_call(JSRuntime *rt, int classID, JSClassCall *call)
{
    ClassTableEntry *entry = &rt->classes.entries[classID];
    entry->call = call;
    entry->typeInfo.flags |= OverridesGetCallData | ImplementsHasInstance | ImplementsDefaultHasInstance;
}

static void js_walk_look(JSWalk *walk)
{
    StackVisitor *v = &walk->visitor;
    while (v->callFrame && CallFrame_isZombieFrame(v->callFrame, v->vm))
        StackVisitor_next(v);
    walk->frame = v->callFrame;
    walk->code = walk->frame && v->codeBlock ? v->codeBlock->ownerExecutable : NULL;
    walk->pc = walk->code ? v->codeBlock->instructionsRawPointer + v->bytecodeIndex : NULL;
    walk->is_constructor = walk->frame && StackVisitor_isConstructor(v);
    walk->function = walk->frame && JSValue_isCell(v->callee) && JSValue_asCell(v->callee)->type != JSCalleeType ? v->callee : JS_UNDEFINED;
}
JSWalk js_walk_begin(const JSRuntime *rt)
{
    JSWalk walk;
    StackVisitor_begin(&walk.visitor, (JSRuntime *)(uintptr_t)rt, rt->fields.topCallFrame);
    js_walk_look(&walk);
    return walk;
}
void js_walk_next(JSWalk *walk)
{
    StackVisitor_next(&walk->visitor);
    js_walk_look(walk);
}
int js_walk_position(const JSWalk *walk) { return (int)walk->visitor.bytecodeIndex; }
bool js_walk_has_position(const JSWalk *walk) { return walk->pc != NULL; }
/// The arguments that came, or the variables, which lie below the four saved registers and grow downwards, so the last one comes first. A merged function has neither at a place that anybody else
/// knows, nor has optimized code its variables: 0. The look at the stack finds them all the same.
int js_walk_values(const JSWalk *walk, bool variables, const JSValue **values)
{
    enum { savedRegisters = 4 };
    const StackVisitor *v = &walk->visitor;
    *values = NULL;
    if (v->inlineCallFrame || (variables && JITCode_isOptimizingJIT(CodeBlock_jitType(v->codeBlock))))
        return 0;
    if (!variables) {
        *values = walk->frame->arguments;
        return (int)v->argumentCountIncludingThis - 1;
    }
    if (v->codeBlock->numVars <= savedRegisters)
        return 0;
    *values = (const JSValue *)(const void *)walk->frame - v->codeBlock->numVars;
    return (int)(v->codeBlock->numVars - savedRegisters);
}

static JSInstruction js_walk_instruction(const JSWalk *walk) { return JSInstructionStream_at(walk->visitor.codeBlock->instructionsRawPointer, walk->visitor.bytecodeIndex); }
bool js_walk_is_at(const JSWalk *walk, JSStep step, JSAtom name)
{
    if (!walk->code)
        return false;
    const JSInstruction i = js_walk_instruction(walk);
    const JSAtom *names = walk->visitor.codeBlock->unlinkedCode->identifiers;
    switch (step) {
    case JSStep_getVariable: return (i.opcodeID == op_get_from_scope || i.opcodeID == op_resolve_scope) && names[i.operands[2]] == name;
    case JSStep_putVariable: return i.opcodeID == op_put_to_scope && names[i.operands[1]] == name;
    case JSStep_in: return i.opcodeID == op_in_by_val || i.opcodeID == op_in_by_id;
    }
    abort();
}
bool js_walk_is_in_try(const JSWalk *walk) { return walk->code && CodeBlock_handlerForIndex(walk->visitor.codeBlock, walk->visitor.bytecodeIndex); }
bool js_walk_returns_result(const JSWalk *walk)
{
    if (!walk->code)
        return false;
    const JSInstruction i = js_walk_instruction(walk);
    if (i.opcodeID != op_call && i.opcodeID != op_call_varargs)
        return false;
    const JSInstruction next = JSInstructionStream_at(walk->visitor.codeBlock->instructionsRawPointer, walk->visitor.bytecodeIndex + i.size);
    return next.opcodeID == op_ret && next.operands[0] == i.operands[0];
}

CallFrame *js_top_frame(VM *vm) { return vm->fields.topCallFrame; }
/// A frame says nothing of the entry that it lies below, so the entries are looked through.
CallFrame *js_caller_frame(const CallFrame *frame)
{
    struct EntryFrame *entry = VM_fields(CallFrame_vm(frame))->topEntryFrame;
    while (entry && (uintptr_t)entry < (uintptr_t)frame)
        entry = vmEntryRecord(entry)->prevTopEntryFrame;
    return CallFrame_callerFrame(frame, &entry);
}
JSValue js_frame_function(const CallFrame *frame) { return frame->callee; }
int js_frame_arguments(const CallFrame *frame, const JSValue **argv)
{
    *argv = frame->arguments;
    return (int)frame->argumentCountIncludingThis - 1;
}
uint32_t js_frame_position(const CallFrame *frame, const JSCode *code)
{
    (void)code;
    return CallFrame_bytecodeIndex(frame);
}
