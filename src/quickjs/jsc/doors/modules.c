/// Modules on the new core: records, environments, linking, evaluation. After runtime/AbstractModuleRecord.cpp, JSModuleRecord.cpp, SyntheticModuleRecord.cpp and the two steps of modules in
/// JSMicrotask.cpp (two-clause BSD). Resolving, order of evaluation and cycles stay in engine/parser/modules.c; what stands here takes the place of the functions there that know a JSVarRef.
/// JSModuleDef is the cell: it begins with JSModuleRecord. Read behind the shared half, in one unit with it.
#include "JSModuleNamespaceObject.h"
#include "ScopeInternals.h"
#include "SymbolTable.h"
#include "Interpreter.h"
#include "JSCoroutine.h"
#include "executable.h"
#include "Births.h"
#undef malloc
#undef calloc
#undef realloc
#undef free

_Static_assert(!offsetof(JSModuleDef, record) && offsetof(AbstractModuleRecord, internalFields) == offsetof(JSInternalFieldObject, internalFields), "a module that waits is its own generator");

static JSCell *cellOfModule(JSModuleDef *m) { return &m->record.record.object.cell; }
static JSModuleEnvironment *environmentOfModule(const JSModuleDef *m)
{
    JSValue e = WriteBarrier_get(&m->record.record.moduleEnvironment);
    return JSValue_isCell(e) && e != ValueEmpty ? (JSModuleEnvironment *)(void *)JSValue_asCell(e) : NULL;
}
static uint32_t offsetInModule(JSModuleEnvironment *e, JSAtom name)
{
    uint32_t offset;
    RELEASE_ASSERT(JSModuleEnvironment_lookup(e, name, &offset));
    return offset;
}

static JSModuleDef *js_new_module_def(JSContext *ctx, JSAtom name)
{
    JSModuleDef *m = (JSModuleDef *)(void *)ModuleSpaces_allocateRecord(ctx, sizeof *m);
    WriteBarrier *undefined[] = { &m->module_ns, &m->deferred_ns, &m->func_obj, &m->eval_exception, &m->completion, &m->meta_obj, &m->promise, &m->resolving_funcs[0], &m->resolving_funcs[1],
        &m->private_value, &m->attributes };
    for (size_t i = 0; i < countof(undefined); i++)
        WriteBarrier_initialize(undefined[i], ValueUndefined);
    m->record.record.internalFields[AbstractModuleRecord_State] = JSValue_fromInt32(JSGenerator_Init);
    m->record.record.internalFields[AbstractModuleRecord_Frame] = ValueUndefined;
    m->module_name = name;
    JSCell_lock(&ctx->object.cell);
    list_add_tail(&m->link, &ctx->loaded_modules);
    JSCell_unlock(&ctx->object.cell);
    Heap_writeBarrierOwner(ctx->rt, &ctx->object.cell);
    return m;
}
/// The list of the realm lets go. Whoever still has the module or something of it keeps it; the collector takes it afterwards.
static void js_free_module_def(JSContext *ctx, JSModuleDef *m)
{
    JSCell_lock(&ctx->object.cell);
    if (m->link.next)
        list_del(&m->link);
    m->link.next = m->link.prev = NULL;
    JSCell_unlock(&ctx->object.cell);
}
static void js_free_module_body(JSContext *ctx, JSModuleDef *m) { (void)ctx, (void)m; }
void JSGlobalObject_visitModules(JSGlobalObject *ctx, SlotVisitor *v)
{
    struct list_head *el;
    JSCell_lock(&ctx->object.cell);
    list_for_each(el, &ctx->loaded_modules)
        SlotVisitor_appendCell(v, cellOfModule(list_entry(el, JSModuleDef, link)));
    JSCell_unlock(&ctx->object.cell);
}

/// js_resize_array() for a table that the collector reads at the same time: what is new is zero, and the old one goes when nobody can stand in it.
static int js_resize_module_array(JSContext *ctx, JSModuleDef *m, void **table, int elementSize, int *size, int wanted)
{
    if (wanted <= *size)
        return 0;
    int room = wanted > *size * 3 / 2 ? wanted : *size * 3 / 2;
    void *grown = calloc((size_t)room, (size_t)elementSize);
    if (!grown)
        return JS_ThrowOutOfMemory(ctx), -1;
    void *old = *table;
    if (old)
        memcpy(grown, old, (size_t)*size * (size_t)elementSize);
    JSCell_lock(cellOfModule(m));
    *table = grown;
    *size = room;
    JSCell_unlock(cellOfModule(m));
    free(old);
    return 0;
}
static size_t bytesOfModule(const JSModuleDef *m)
{
    return (size_t)m->req_module_entries_size * sizeof *m->req_module_entries + (size_t)m->export_entries_size * sizeof *m->export_entries + (size_t)m->import_entries_size * sizeof *m->import_entries +
        (size_t)m->star_export_entries_size * sizeof *m->star_export_entries + (size_t)m->async_parent_modules_size * sizeof *m->async_parent_modules;
}
static void visitEnvironment(SlotVisitor *v, const void *environment)
{
    if (environment)
        SlotVisitor_appendCell(v, environment);
}
void AbstractModuleRecord_visitChildren(JSCell *cell, SlotVisitor *v)
{
    AbstractModuleRecord *r = (AbstractModuleRecord *)(void *)cell;
    JSObject_visitChildren(cell, v);
    for (int i = 0; i < AbstractModuleRecord_numberOfInternalFields; i++)
        SlotVisitor_append(v, __atomic_load_n(&r->internalFields[i], __ATOMIC_RELAXED));
    SlotVisitor_append(v, WriteBarrier_get(&r->moduleEnvironment));
}
void JSModuleRecord_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSModuleDef *m = (JSModuleDef *)(void *)cell;
    AbstractModuleRecord_visitChildren(cell, v);
    const WriteBarrier *fields[] = { &m->module_ns, &m->deferred_ns, &m->func_obj, &m->eval_exception, &m->completion, &m->meta_obj, &m->promise, &m->resolving_funcs[0], &m->resolving_funcs[1],
        &m->private_value, &m->attributes };
    for (size_t i = 0; i < countof(fields); i++)
        SlotVisitor_append(v, WriteBarrier_get(fields[i]));
    JSCell_lock(cell);
    for (int i = 0; i < m->req_module_entries_count; i++) {
        SlotVisitor_append(v, WriteBarrier_get(&m->req_module_entries[i].attributes));
        visitEnvironment(v, m->req_module_entries[i].module);
    }
    for (int i = 0; i < m->export_entries_count; i++)
        visitEnvironment(v, m->export_entries[i].environment);
    for (int i = 0; i < m->import_entries_count; i++)
        visitEnvironment(v, m->import_entries[i].environment);
    for (int i = 0; i < m->async_parent_modules_count; i++)
        visitEnvironment(v, m->async_parent_modules[i]);
    visitEnvironment(v, m->cycle_root);
    JSCell_unlock(cell);
    SlotVisitor_reportExtraMemoryVisited(v, bytesOfModule(m));
}
void AbstractModuleRecord_destroy(VM *vm, JSCell *cell) { (void)vm, (void)cell; }
void JSModuleRecord_destroy(VM *vm, JSCell *cell)
{
    JSModuleDef *m = (JSModuleDef *)(void *)cell;
    JS_FreeAtomRT(vm, m->module_name);
    for (int i = 0; i < m->req_module_entries_count; i++)
        JS_FreeAtomRT(vm, m->req_module_entries[i].module_name);
    for (int i = 0; i < m->export_entries_count; i++) {
        JS_FreeAtomRT(vm, m->export_entries[i].export_name);
        JS_FreeAtomRT(vm, m->export_entries[i].local_name);
    }
    for (int i = 0; i < m->import_entries_count; i++) {
        JS_FreeAtomRT(vm, m->import_entries[i].import_name);
        JS_FreeAtomRT(vm, m->import_entries[i].local_name);
    }
    free(m->req_module_entries);
    free(m->export_entries);
    free(m->star_export_entries);
    free(m->import_entries);
    free(m->async_parent_modules);
}

/// The variable of a local export, in the environment of its module.
static void bindLocalExports(JSContext *ctx, JSModuleDef *m, JSModuleEnvironment *e)
{
    for (int i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i];
        if (me->export_type != JS_EXPORT_TYPE_LOCAL || me->environment)
            continue;
        me->scopeOffset = offsetInModule(e, m->init_func ? me->export_name : me->local_name);
        me->environment = e;
    }
    WriteBarrier_set(ctx->rt, &m->record.record.moduleEnvironment, cellOfModule(m), JSValue_fromCell(e));
    Heap_writeBarrierOwner(ctx->rt, cellOfModule(m));
    Heap_reportExtraMemoryAllocated(ctx->rt, cellOfModule(m), bytesOfModule(m));
}
/// The first half of JSModuleRecord::instantiateDeclarations: every name has its place, before any import is looked for.
static int js_create_module_bytecode_function(JSContext *ctx, JSModuleDef *m)
{
    VM *vm = ctx->rt;
    UnlinkedCodeBlock *u = (UnlinkedCodeBlock *)(void *)JSValue_asCell(WriteBarrier_get(&m->func_obj));
    FunctionExecutable *executable = ScriptExecutable_create(ctx, ModuleCode, u);
    SymbolTable *table = SymbolTable_cloneScopePart(vm, (SymbolTable *)(void *)JSValue_asCell(u->constantRegisters[VirtualRegister_toConstantIndex((VirtualRegister)u->moduleEnvironmentSymbolTableConstant)]), false);
    executable->moduleEnvironmentSymbolTable = table;
    Heap_writeBarrierOwner(vm, &executable->cell);
    JSModuleEnvironment *e = JSModuleEnvironment_create(vm, ctx, JSGlobalObject_globalScope(ctx), table, ValueEmpty, cellOfModule(m));
    for (uint32_t i = 0, offset; i < u->declarationCount; i++) {
        if (!u->declarations[i].isLexical && JSModuleEnvironment_lookup(e, u->declarations[i].name, &offset))
            *JSLexicalEnvironment_variableAt(&e->environment, offset) = ValueUndefined;
    }
    bindLocalExports(ctx, m, e);
    WriteBarrier_set(vm, &m->func_obj, cellOfModule(m), JSValue_fromCell(executable));
    ensureStillAlive(executable);
    return 0;
}
/// SyntheticModuleRecord: a variable for each export, undefined.
static void createSyntheticEnvironment(JSContext *ctx, JSModuleDef *m)
{
    SymbolTable *t = SymbolTable_create(ctx->rt, SymbolTable_LexicalScope, false);
    bool isGood = t && SymbolTable_set(t, JS_ATOM__star_, VarKind_Scope, SymbolTable_takeNextScopeOffset(t), 0);
    for (int i = 0; isGood && i < m->export_entries_count; i++) {
        if (m->export_entries[i].export_type == JS_EXPORT_TYPE_LOCAL && !m->export_entries[i].environment)
            isGood = SymbolTable_set(t, m->export_entries[i].export_name, VarKind_Scope, SymbolTable_takeNextScopeOffset(t), 0);
    }
    if (!isGood)
        crashBecauseMemoryIsExhausted("the exports of a module");
    JSModuleEnvironment *e = JSModuleEnvironment_create(ctx->rt, ctx, JSGlobalObject_globalScope(ctx), t, ValueUndefined, cellOfModule(m));
    SymbolTable_release(ctx->rt, t);
    *JSLexicalEnvironment_variableAt(&e->environment, offsetInModule(e, JS_ATOM__star_)) = ValueEmpty;
    bindLocalExports(ctx, m, e);
}
static int js_create_module_function(JSContext *ctx, JSModuleDef *m)
{
    ExecModuleList waiting = { 0 };
    if (js_exec_module_list_add(ctx, &waiting, m))
        return -1;
    int result = 0;
    for (int at = 0; at < waiting.count && !result; at++) {
        m = waiting.tab[at];
        if (m->func_created)
            continue;
        if (m->init_func)
            createSyntheticEnvironment(ctx, m);
        else if (JS_VALUE_GET_TAG(WriteBarrier_get(&m->func_obj)) == JS_TAG_FUNCTION_BYTECODE)
            js_create_module_bytecode_function(ctx, m);
        m->func_created = true;
        for (int i = 0; i < m->req_module_entries_count && !result; i++) {
            if (m->req_module_entries[i].phase != JS_IMPORT_PHASE_SOURCE)
                result = js_exec_module_list_add(ctx, &waiting, m->req_module_entries[i].module);
        }
    }
    for (int i = 0; result && i < waiting.count; i++)
        waiting.tab[i]->func_created = false;
    js_free(ctx, waiting.tab);
    return result;
}

/// The place of the namespace object of `m`, filled: `import { ns }` of an `export * as ns` reads it there.
static bool bindNamespace(JSContext *ctx, JSModuleDef *m, JSModuleEnvironment **environment, uint32_t *offset)
{
    JSModuleNamespaceObject *o = JSModuleRecord_namespace(ctx, cellOfModule(m));
    if (!o)
        return false;
    *environment = environmentOfModule(m);
    *offset = offsetInModule(*environment, JS_ATOM__star_);
    JSModuleEnvironment_write(ctx->rt, *environment, *offset, JSValue_fromCell(o));
    return true;
}
static bool linkImport(JSContext *ctx, JSModuleDef *m, JSImportEntry *mi, bool *stops)
{
    JSReqModuleEntry *request = &m->req_module_entries[mi->req_module_idx];
    if (mi->import_name == JS_ATOM__star_) {
        JSValue o = JS_GetModuleNamespaceOfPhase(ctx, request->module, request->phase);
        if (JS_IsException(o))
            return false;
        JSModuleEnvironment *own = environmentOfModule(m);
        JSModuleEnvironment_write(ctx->rt, own, offsetInModule(own, mi->local_name), o);
        JS_FreeValue(ctx, o);
        return true;
    }
    JSExportEntry *found;
    JSModuleDef *holder;
    JSResolveResultEnum result = js_resolve_export(ctx, &holder, &found, request->module, mi->import_name);
    if (result != JS_RESOLVE_RES_FOUND) {
        js_resolve_export_throw_error(ctx, result, request->module, mi->import_name);
        return false;
    }
    JSModuleEnvironment *environment = found->environment;
    uint32_t offset = found->scopeOffset;
    if (found->local_name == JS_ATOM__star_ && found->export_type == JS_EXPORT_TYPE_INDIRECT) {
        if (!bindNamespace(ctx, holder->req_module_entries[found->u.req_module_idx].module, &environment, &offset))
            return false;
    } else if (holder->read_import && *JSLexicalEnvironment_variableAt(&environment->environment, offset) == ValueEmpty) {
        int told = holder->read_import(ctx, holder, (int)(found - holder->export_entries), m);
        if (told < 0)
            return false;
        *stops |= told > 0;
        environment = found->environment;
        offset = found->scopeOffset;
    }
    mi->environment = environment;
    mi->scopeOffset = offset;
    Heap_writeBarrierOwner(ctx->rt, cellOfModule(m));
    return true;
}
/// The other half of instantiateDeclarations: the functions that others may call before this module runs. They stand first in `functionDecls`.
/// False: an exception. The host's object (js_make_import_meta) comes when the body begins; without a host it is the module's own.
static bool instantiateImportMeta(JSContext *ctx, JSModuleDef *m)
{
    uint32_t offset;
    JSModuleEnvironment *e = environmentOfModule(m);
    if (!m->has_import_meta || !JSModuleEnvironment_lookup(e, JS_ATOM_Private_import_meta, &offset))
        return true;
    JSValue meta = ctx->rt->import_meta ? ctx->rt->import_meta(ctx, WriteBarrier_get(&m->func_obj), false, ctx->rt->import_meta_opaque) : JS_UNDEFINED;
    if (JS_IsUndefined(meta))
        meta = JS_GetImportMeta(ctx, m);
    if (meta == JS_EXCEPTION)
        return false;
    JSModuleEnvironment_write(ctx->rt, e, offset, meta);
    JS_FreeValue(ctx, meta);
    return true;
}
static void instantiateFunctions(JSContext *ctx, JSModuleDef *m)
{
    FunctionExecutable *executable = (FunctionExecutable *)(void *)JSValue_asCell(WriteBarrier_get(&m->func_obj));
    const UnlinkedCodeBlock *u = executable->unlinkedCodeBlock;
    JSModuleEnvironment *e = environmentOfModule(m);
    for (uint32_t i = 0, decl = 0, offset; i < u->declarationCount; i++) {
        if (!u->declarations[i].isFunction || !JSModuleEnvironment_lookup(e, u->declarations[i].name, &offset))
            continue;
        UnlinkedFunctionExecutable *function = u->functionDecls[decl++];
        FunctionExecutable *made = FunctionExecutable_create(ctx, function, executable);
        JSFunction *f = JSFunction_create(ctx->rt, ctx, made, &e->environment.scope);
        JSModuleEnvironment_write(ctx->rt, e, offset, JSValue_fromCell(f));
    }
}
static int js_inner_module_linking(JSContext *ctx, JSModuleDef *m, JSModuleDef **pstack_top, int index)
{
    if (js_check_stack_overflow(ctx->rt, 0))
        return JS_ThrowStackOverflow(ctx), -1;
    if (m->status != JS_MODULE_STATUS_UNLINKED)
        return index;
    m->status = JS_MODULE_STATUS_LINKING;
    m->dfs_index = m->dfs_ancestor_index = index++;
    m->stack_prev = *pstack_top;
    *pstack_top = m;
    for (int i = 0; i < m->req_module_entries_count; i++) {
        JSReqModuleEntry *request = &m->req_module_entries[i];
        if (request->phase == JS_IMPORT_PHASE_SOURCE)
            return js_throw_no_module_source(ctx, request->module ? request->module->module_name : request->module_name), -1;
        index = js_inner_module_linking(ctx, request->module, pstack_top, index);
        if (index < 0)
            return -1;
        if (request->module->status == JS_MODULE_STATUS_LINKING)
            m->dfs_ancestor_index = min_int(m->dfs_ancestor_index, request->module->dfs_ancestor_index);
    }
    for (int i = 0; i < m->export_entries_count; i++) {
        JSExportEntry *me = &m->export_entries[i], *found;
        if (me->export_type != JS_EXPORT_TYPE_INDIRECT || me->local_name == JS_ATOM__star_)
            continue;
        JSModuleDef *from = m->req_module_entries[me->u.req_module_idx].module, *holder;
        JSResolveResultEnum result = js_resolve_export(ctx, &holder, &found, from, me->local_name);
        if (result != JS_RESOLVE_RES_FOUND)
            return js_resolve_export_throw_error(ctx, result, from, me->local_name), -1;
    }
    if (!m->init_func) {
        bool stops = false;
        for (int i = 0; i < m->import_entries_count; i++) {
            if (!linkImport(ctx, m, &m->import_entries[i], &stops))
                return -1;
        }
        if (stops)
            return JS_ThrowInternalError(ctx, "exports have to be read before the linking"), -1;
        if (!instantiateImportMeta(ctx, m))
            return -1;
        instantiateFunctions(ctx, m);
    }
    if (m->dfs_index == m->dfs_ancestor_index) {
        JSModuleDef *done;
        do {
            done = *pstack_top;
            *pstack_top = done->stack_prev;
            done->status = JS_MODULE_STATUS_LINKED;
        } while (done != m);
    }
    return index;
}
int JSModuleEnvironment_resolveImport(JSGlobalObject *ctx, JSModuleEnvironment *e, JSAtom name, JSModuleEnvironment **environment, uint32_t *scopeOffset)
{
    (void)ctx;
    const JSModuleDef *m = (const JSModuleDef *)(const void *)*JSModuleEnvironment_moduleRecordSlot(e);
    for (int i = 0; m && i < m->import_entries_count; i++) {
        const JSImportEntry *mi = &m->import_entries[i];
        if (mi->local_name != name || !mi->environment)
            continue;
        *environment = mi->environment;
        *scopeOffset = mi->scopeOffset;
        return 1;
    }
    return 0;
}

/// Namespaces. One name for each export that leads somewhere, sorted.
static JSValue js_build_module_ns(JSContext *ctx, JSModuleDef *m)
{
    GetExportNamesState s = { 0 };
    ModuleExport *exports = NULL;
    uint32_t count = 0;
    int failed = get_exported_names(ctx, &s, m, false);
    js_free(ctx, s.modules);
    if (failed)
        goto fail;
    rqsort(s.exported_names, s.exported_names_count, sizeof *s.exported_names, exported_names_cmp, ctx);
    if (!(exports = calloc((size_t)s.exported_names_count + 1, sizeof *exports)))
        crashBecauseMemoryIsExhausted("a namespace");
    for (int i = 0; i < s.exported_names_count; i++) {
        JSAtom name = s.exported_names[i].export_name;
        JSExportEntry *found;
        JSModuleDef *holder;
        JSResolveResultEnum result = js_resolve_export(ctx, &holder, &found, m, name);
        if (result == JS_RESOLVE_RES_AMBIGUOUS)
            continue;
        if (result != JS_RESOLVE_RES_FOUND) {
            const JSExportEntry *me = find_export_entry(ctx, m, name);
            bool isIndirect = me && me->export_type == JS_EXPORT_TYPE_INDIRECT && me->local_name != JS_ATOM__star_;
            js_resolve_export_throw_error(ctx, result, isIndirect ? m->req_module_entries[me->u.req_module_idx].module : m, isIndirect ? me->local_name : name);
            goto fail;
        }
        bool isNamespace = found->export_type == JS_EXPORT_TYPE_INDIRECT;
        exports[count++] = (ModuleExport){ .name = JS_DupAtom(ctx, name), .environment = isNamespace ? NULL : found->environment, .scopeOffset = found->scopeOffset,
            .module = isNamespace ? cellOfModule(holder->req_module_entries[found->u.req_module_idx].module) : NULL };
    }
    js_free(ctx, s.exported_names);
    JSModuleNamespaceObject *o = JSModuleNamespaceObject_create(ctx, cellOfModule(m), exports, count, false);
    JSValue text = JS_AtomToString(ctx, JS_ATOM_Module);
    JSObject_putDirect(ctx->rt, &o->object, JS_ATOM_Symbol_toStringTag, text, ReadOnly | DontEnum | DontDelete, NULL);
    JS_FreeValue(ctx, text);
    JSObject_preventExtensionsOrdinary(ctx, &o->object);
    Heap_protectCell(ctx->rt, &o->object.cell);
    return JSValue_fromCell(o);
fail:
    for (uint32_t i = 0; i < count; i++)
        JS_FreeAtom(ctx, exports[i].name);
    free(exports);
    js_free(ctx, s.exported_names);
    return JS_EXCEPTION;
}
static JSModuleNamespaceObject *unprotected(JSContext *ctx, JSValue o)
{
    if (JS_IsException(o))
        return NULL;
    Heap_unprotect(ctx->rt, o);
    return (JSModuleNamespaceObject *)(void *)JSValue_asCell(o);
}
JSModuleNamespaceObject *JSModuleRecord_namespace(JSGlobalObject *ctx, JSCell *record) { return unprotected(ctx, JS_GetModuleNamespace(ctx, (JSModuleDef *)(void *)record)); }
JSModuleNamespaceObject *JSModuleRecord_evaluatedNamespace(JSGlobalObject *ctx, JSCell *record)
{
    return js_evaluate_deferred_module(ctx, (JSModuleDef *)(void *)record) < 0 ? NULL : JSModuleRecord_namespace(ctx, record);
}
JSValue JS_GetModuleNamespaceOfPhase(JSContext *ctx, JSModuleDef *m, JSImportPhase phase)
{
    if (phase == JS_IMPORT_PHASE_SOURCE)
        return js_throw_no_module_source(ctx, m->module_name);
    if (phase != JS_IMPORT_PHASE_DEFER)
        return JS_GetModuleNamespace(ctx, m);
    if (WriteBarrier_get(&m->deferred_ns) == ValueUndefined) {
        JSModuleNamespaceObject *o = JSModuleNamespaceObject_create(ctx, cellOfModule(m), NULL, 0, true);
        JSValue text = JS_NewString(ctx, "Deferred Module");
        JSObject_putDirect(ctx->rt, &o->object, JS_ATOM_Symbol_toStringTag, text, ReadOnly | DontEnum | DontDelete, NULL);
        JS_FreeValue(ctx, text);
        JSObject_preventExtensionsOrdinary(ctx, &o->object);
        WriteBarrier_set(ctx->rt, &m->deferred_ns, cellOfModule(m), JSValue_fromCell(o));
    }
    return js_dup(WriteBarrier_get(&m->deferred_ns));
}
int JS_SetModuleExport(JSContext *ctx, JSModuleDef *m, const char *export_name, JSValue val)
{
    JSAtom name = JS_NewAtom(ctx, export_name);
    const JSExportEntry *me = name == JS_ATOM_NULL ? NULL : find_export_entry(ctx, m, name);
    JS_FreeAtom(ctx, name);
    if (me && me->environment)
        JSModuleEnvironment_write(ctx->rt, me->environment, me->scopeOffset, val);
    JS_FreeValue(ctx, val);
    return me && me->environment ? 0 : -1;
}

/// The code of a module from where it stands on. A value that is protected, or ValueException. `isDone`: no `await` holds it.
static JSValue runModule(JSContext *ctx, JSModuleDef *m, JSValue value, int32_t mode, bool *isDone)
{
    VM *vm = ctx->rt;
    VM_ENTRY_SCOPE(vm);
    JSValue *state = &m->record.record.internalFields[AbstractModuleRecord_State];
    JSModuleEnvironment *e = environmentOfModule(m);
    const JSValue arguments[] = { JSValue_fromCell(m), *state, value, JSValue_fromInt32(mode), JSValue_fromCell(e) };
    *state = JSValue_fromInt32(JSGenerator_Executing);
    JSCallee *callee = JSCallee_create(vm, ctx, &e->environment.scope);
    JSValue result = Interpreter_executeCode((FunctionExecutable *)(void *)JSValue_asCell(WriteBarrier_get(&m->func_obj)), callee, ValueUndefined, NULL, 5, arguments);
    ensureStillAlive(m);
    *isDone = result == ValueException || *state == JSValue_fromInt32(JSGenerator_Executing);
    if (*isDone)
        *state = JSValue_fromInt32(JSGenerator_Completed);
    return result;
}
static void waitForModule(JSContext *ctx, JSModuleDef *m, JSValue value)
{
    if (value != JSValue_fromCell(VM_fastSentinel(ctx->rt, fastAsyncGeneratorSentinel)))
        JSPromise_resolveWithInternalMicrotaskForAsyncAwait(ctx, value, InternalMicrotask_AsyncModuleExecutionResume, JSValue_fromCell(m));
}
/// asyncModuleExecutionResume. False: it was stopped, and the exception stays.
static bool resumeModule(JSContext *ctx, JSModuleDef *m, JSValue value, int32_t mode)
{
    bool isDone, isRejected = false;
    JSValue result = runModule(ctx, m, value, mode, &isDone);
    if (result == ValueException) {
        if (!VM_catchException(ctx->rt, &result))
            return false;
        isRejected = true;
    }
    if (isDone)
        JSGlobalObject_queueMicrotask(ctx, InternalMicrotask_AsyncModuleExecutionDone, isRejected ? JSPromise_Rejected : JSPromise_Fulfilled, ValueUndefined, result, JSValue_fromCell(m), *VM_asyncContext(ctx->rt));
    else
        waitForModule(ctx, m, result);
    if (!isRejected)
        Heap_unprotect(ctx->rt, result);
    return true;
}
void JSModuleRecord_runMicrotask(JSGlobalObject *ctx, bool isDone, bool isRejected, JSValue argument, JSValue record)
{
    if (!isDone)
        resumeModule(ctx, (JSModuleDef *)(void *)JSValue_asCell(record), argument, isRejected ? JSGenerator_ThrowMode : JSGenerator_NormalMode);
    else if (isRejected)
        js_async_module_execution_rejected(ctx, ValueUndefined, 1, &argument, 0, &record);
    else
        js_async_module_execution_fulfilled(ctx, ValueUndefined, 1, &argument, 0, &record);
}
static int js_execute_async_module(JSContext *ctx, JSModuleDef *m) { return resumeModule(ctx, m, ValueUndefined, JSGenerator_NormalMode) ? 0 : -1; }
static int js_execute_required_module(JSContext *ctx, JSModuleDef *m, JSValue *pvalue)
{
    bool isDone;
    JSValue result = runModule(ctx, m, ValueUndefined, JSGenerator_NormalMode, &isDone);
    if (result == ValueException) {
        *pvalue = JS_GetException(ctx);
        return -1;
    }
    if (isDone)
        js_set_module_completion(ctx, m, result);
    else {
        m->async_evaluation = true;
        m->async_evaluation_timestamp = ctx->rt->module_async_evaluation_next_timestamp++;
        waitForModule(ctx, m, result);
    }
    Heap_unprotect(ctx->rt, result);
    return 0;
}
static int js_execute_sync_module(JSContext *ctx, JSModuleDef *m, JSValue *pvalue)
{
    bool isDone;
    JSValue result = m->init_func ? (m->init_func(ctx, m) < 0 ? ValueException : ValueUndefined) : runModule(ctx, m, ValueUndefined, JSGenerator_NormalMode, &isDone);
    if (result == ValueException) {
        *pvalue = JS_GetException(ctx);
        return -1;
    }
    js_set_module_completion(ctx, m, result);
    Heap_unprotect(ctx->rt, result);
    *pvalue = ValueUndefined;
    return 0;
}

/// JSBinding on this core.
static JSBinding bindingOf(const JSExportEntry *me) { return (JSBinding){ me->environment, me->scopeOffset }; }
bool js_export_binding(JSContext *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding)
{
    const JSExportEntry *me = find_export_entry(ctx, m, export_name);
    *binding = me && me->export_type == JS_EXPORT_TYPE_LOCAL ? bindingOf(me) : (JSBinding){ 0 };
    return !js_binding_is_none(*binding);
}
bool js_resolve_binding(JSContext *ctx, JSModuleDef *m, JSAtom export_name, JSBinding *binding, JSModuleDef **holder, int *export_index)
{
    JSExportEntry *me;
    *binding = (JSBinding){ 0 };
    if (js_resolve_export(ctx, holder, &me, m, export_name) != JS_RESOLVE_RES_FOUND)
        return false;
    *export_index = (int)(me - (*holder)->export_entries);
    if (me->export_type == JS_EXPORT_TYPE_LOCAL)
        *binding = bindingOf(me);
    return !js_binding_is_none(*binding);
}
bool js_property_binding(JSObject *object, JSAtom name, JSBinding *binding)
{
    JSModuleEnvironment *e = NULL;
    uint32_t offset = 0;
    bool found = object->cell.type == ModuleNamespaceObjectType && JSModuleNamespaceObject_resolve((JSModuleNamespaceObject *)(void *)object, name, &e, &offset);
    *binding = (JSBinding){ e, offset };
    return found;
}
bool js_hidden_export(JSObject *namespace_, JSAtom name, JSBinding *binding) { return js_property_binding(namespace_, name, binding); }
bool js_binding_is_live(JSBinding binding) { return JSModuleEnvironment_isLive(binding.environment); }
JSValue js_binding_get(JSBinding binding)
{
    return js_binding_is_live(binding) ? ValueEmpty : *JSLexicalEnvironment_variableAt(&((JSModuleEnvironment *)binding.environment)->environment, binding.scopeOffset);
}
void js_binding_set(JSContext *ctx, JSBinding binding, JSValue owned)
{
    ASSERT(!js_binding_is_live(binding));
    JSModuleEnvironment_write(ctx->rt, binding.environment, binding.scopeOffset, owned);
    JS_FreeValue(ctx, owned);
}
bool js_binding_make_export(JSContext *ctx, JSModuleDef *m, JSAtom local_name, JSAtom export_name, JSValue reader, JSBinding *binding)
{
    *binding = (JSBinding){ 0 };
    JSExportEntry *me = add_export_entry2(ctx, NULL, m, local_name, export_name, JS_EXPORT_TYPE_LOCAL);
    if (me) {
        me->environment = JSModuleEnvironment_createLate(ctx, cellOfModule(m), export_name, reader, reader != ValueUndefined);
        me->scopeOffset = 0;
        Heap_writeBarrierOwner(ctx->rt, cellOfModule(m));
        *binding = bindingOf(me);
    }
    JS_FreeValue(ctx, reader);
    return me;
}
JSBinding js_export_binding_at(const JSModuleDef *m, int index) { return bindingOf(&m->export_entries[index]); }
void js_export_bind(JSModuleDef *m, int index, JSBinding binding)
{
    JSExportEntry *me = &m->export_entries[index];
    me->export_type = JS_EXPORT_TYPE_LOCAL;
    me->environment = binding.environment;
    me->scopeOffset = binding.scopeOffset;
    Heap_writeBarrierOwner(HeapCell_vm(m), cellOfModule(m));
}
int js_property_bind(JSContext *ctx, JSObject *namespace_, JSAtom name, JSBinding binding)
{
    JSModuleNamespaceObject_rebind(ctx, (JSModuleNamespaceObject *)(void *)namespace_, name, binding.environment, binding.scopeOffset);
    return 0;
}
