/// Memory, the stack and lazy properties as `glue/vm.c` and `glue/node_vm.c` ask for them on the new core (part 4.G25). In the unit of the engine. The contract is in `host_g25.h`.
#include "host.h"
#include "HeapInternals.h"
#include "LateProperties.h"

void Heap_setLimit(VM *vm, size_t limit);

uintptr_t js_stack_top(const VM *vm) { return vm->stackTop; }
bool js_is_collecting(const VM *vm) { return VM_heap((VM *)(uintptr_t)vm)->isCollecting || js_is_sweeping(vm); }
/// Heap::size() and what was born since, with the memory of C that the runtime has asked for.
size_t js_memory_used(const VM *vm)
{
    const Heap *h = VM_heap((VM *)(uintptr_t)vm);
    return Heap_size(h) + h->bytesAllocatedThisCycle + vm->malloc_state.malloc_size;
}
size_t js_memory_capacity(const VM *vm)
{
    const Heap *h = VM_heap((VM *)(uintptr_t)vm);
    return h->objectSpace.capacity + h->extraMemorySize + vm->malloc_state.malloc_size;
}
void js_let_go_of_weak_targets(VM *vm) { VM_finalizeSynchronousJSExecution(vm); }
void js_keep_garbage(VM *vm) { VM_heap(vm)->maxEdenSize = VM_heap(vm)->maxHeapSize = SIZE_MAX; }
uint64_t js_collection_number(const VM *vm, bool onlyFull)
{
    const Heap *h = VM_heap((VM *)(uintptr_t)vm);
    return h->fullCollections + (onlyFull ? 0 : h->edenCollections);
}
static uint32_t lateAttributes(int flags) { return (flags & JS_PROP_WRITABLE ? 0 : ReadOnly) | (flags & JS_PROP_ENUMERABLE ? 0 : DontEnum) | (flags & JS_PROP_CONFIGURABLE ? 0 : DontDelete); }
void js_define_late_with(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSLateFunc *make, const void *data, int flags) { JSObject_putLateWith(ctx->rt, p, name, make, data, lateAttributes(flags)); }
void js_define_live(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSLiveGet *get, JSLiveSet *set, const void *data, int flags)
{
    JSObject_putLive(ctx->rt, p, name, get, set, data, lateAttributes(flags));
}
const void *js_late_data(JSObject *p, JSAtom name) { return LateValue_data(JSObject_getDirect(HeapCell_vm(p), p, name, NULL)); }
void js_put_direct_accessor(JSGlobalObject *ctx, JSObject *p, JSAtom name, JSValue getter, JSValue setter, int flags)
{
    const int all = JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_HAS_ENUMERABLE;
    JS_DefineProperty(ctx, JSValue_fromCell(p), name, ValueUndefined, getter, setter, flags | all);
}

void js_module_take_out(JSGlobalObject *ctx, struct JSModuleDef *m) { js_free_module_def(ctx, m); }
JSValue js_program_code(JSGlobalObject *ctx, JSValue program)
{
    if (!JSValue_isCell(program) || js_value_code(program))
        return program;
    UnlinkedCodeBlock *code = (UnlinkedCodeBlock *)(void *)JSValue_asCell(program);
    const JSValue made = JSValue_fromCell(ScriptExecutable_create(ctx, code->codeType, code));
    Heap_protect(ctx->rt, made);
    Heap_unprotect(ctx->rt, program);
    return made;
}
JSValue js_program_for(JSGlobalObject *ctx, JSValue program)
{
    const JSCode *code = js_value_code(program);
    const JSValue made = JSValue_fromCell(ScriptExecutable_create(ctx, code->codeType, code->unlinkedCodeBlock));
    Heap_protect(ctx->rt, made);
    return made;
}
void js_code_hang(JSGlobalObject *ctx, JSCode *code, JSValue value) { js_code_set_host_value(ctx, code->topLevelExecutable ? code->topLevelExecutable : code, js_dup(value)); }

/// Interpreter_directEval() gives the parser the scope of the caller itself and does not come through the host.
int js_def_sees_caller(JSGlobalObject *ctx, struct JSFunctionDef *function, JSCode *caller, int scope)
{
    (void)ctx, (void)function, (void)caller, (void)scope;
    core_door("js_def_sees_caller: a direct eval that comes through the host");
}

/// How much may be alive and new together before the next collection begins by itself.
size_t JS_GetGCThreshold(JSRuntime *rt)
{
    const Heap *h = VM_heap(rt);
    const size_t left = h->maxEdenSize > h->bytesAllocatedThisCycle ? h->maxEdenSize - h->bytesAllocatedThisCycle : 0;
    return js_memory_used(rt) + left;
}
