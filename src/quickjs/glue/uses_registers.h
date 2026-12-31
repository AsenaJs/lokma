#ifndef LOKMA_USES_REGISTERS_H
#define LOKMA_USES_REGISTERS_H

typedef struct RegisterAllocation {
    struct RegisterAllocation *next;
    bool exposed;
    uint32_t count;
    JSAtom items[];
} RegisterAllocation;

typedef enum RegisterKind { RegisterUnknown, RegisterPath, RegisterText, RegisterObject, RegisterArray, RegisterPrimitive, RegisterImport, RegisterSourcePhase, RegisterComputed, RegisterLocal, RegisterFile, RegisterDotted, RegisterLocale, RegisterLocaleCompare } RegisterKind;
typedef struct RegisterValue {
    RegisterKind kind;
    JSAtom name;
    unsigned depth;
    RegisterAllocation *allocation;
    unsigned localeArgument;
    bool moduleObject, ignoresHandle;
} RegisterValue;

typedef struct RegisterUse {
    JSAtom name;
    LkUseKind kind;
    uint32_t line, column;
    bool mayLoad, assigned;
    RegisterValue binding;
    int owner;
} RegisterUse;

typedef struct RegisterTask {
    UnlinkedFunctionExecutable *function;
    int parent;
} RegisterTask;

typedef struct RegisterReader {
    JSContext *ctx;
    bool failed, sealed, knownDefault, unreadDefault;
    JSAtom defaultName;
    JSAtom requireName, moduleName;
    RegisterUse *uses;
    uint32_t *index;
    uint32_t count, capacity;
    UnlinkedCodeBlock *block;
    uint32_t position;
    RegisterAllocation *allocations;
    RegisterTask *tasks;
    int current;
    JSModuleDef *module;
} RegisterReader;

static uint32_t register_uses_slot(RegisterReader *r, LkUseKind kind, JSAtom name)
{
    uint32_t mask = 2 * r->capacity - 1;
    uint32_t slot = ((uint32_t)name * 2654435761u + (uint32_t)kind) & mask;
    while (r->index[slot]) {
        RegisterUse *item = &r->uses[r->index[slot] - 1];
        if (item->kind == kind && item->name == name)
            break;
        slot = (slot + 1) & mask;
    }
    return slot;
}

static JSAtom register_uses_note(RegisterReader *r, LkUseKind kind, JSAtom name)
{
    if (!name || r->failed) {
        r->failed = true;
        return JS_ATOM_NULL;
    }
    if (r->count == r->capacity) {
        if (r->capacity >= (1u << 29)) {
            JS_ThrowOutOfMemory(r->ctx);
            r->failed = true;
            return JS_ATOM_NULL;
        }
        uint32_t size = r->capacity ? 2 * r->capacity : 32;
        RegisterUse *uses = js_realloc(r->ctx, r->uses, sizeof(*uses) * size);
        if (!uses) {
            r->failed = true;
            return JS_ATOM_NULL;
        }
        r->uses = uses;
        js_free(r->ctx, r->index);
        r->index = js_mallocz(r->ctx, 2 * size * sizeof(*r->index));
        if (!r->index) {
            r->failed = true;
            return JS_ATOM_NULL;
        }
        r->capacity = size;
        for (uint32_t i = 0; i < r->count; i++)
            r->index[register_uses_slot(r, uses[i].kind, uses[i].name)] = i + 1;
    }
    uint32_t slot = register_uses_slot(r, kind, name);
    if (!r->index[slot]) {
        r->uses[r->count++] = (RegisterUse){ .kind = kind, .name = JS_DupAtom(r->ctx, name) };
        r->index[slot] = r->count;
    }
    RegisterUse *item = &r->uses[r->index[slot] - 1];
    ExpressionInfoEntry place;
    if (kind != LK_USE_TEXT && kind != LK_USE_KEY && js_listing_expression(r->block, r->position, &place)
        && (!item->line || place.line < item->line || (place.line == item->line && place.column < item->column))) {
        item->line = place.line;
        item->column = place.column;
    }
    return name;
}

static JSAtom register_uses_named(RegisterReader *r, LkUseKind kind, const char *name)
{
    JSAtom atom = JS_NewAtom(r->ctx, name);
    JSAtom kept = register_uses_note(r, kind, atom);
    JS_FreeAtom(r->ctx, atom);
    return kept;
}

static bool register_uses_is(RegisterReader *r, JSAtom atom, const char *name)
{
    StringImpl *text = JSAtom_impl(r->ctx->rt, atom);
    return text && StringView_equal(StringImpl_view(text), (StringView){ name, (uint32_t)strlen(name), true });
}

static void register_uses_unknown(RegisterReader *r)
{
    register_uses_named(r, LK_USE_EVERYTHING, "unresolved register flow");
}

static RegisterValue register_uses_path(RegisterReader *r, JSAtom name)
{
    if (register_uses_is(r, name, "globalThis") || register_uses_is(r, name, "global") || register_uses_is(r, name, "window") || register_uses_is(r, name, "self"))
        return (RegisterValue){ RegisterPath, JS_ATOM_empty_string, 0 };
    return (RegisterValue){ RegisterPath, register_uses_note(r, LK_USE_PATH, name), 1 };
}

static RegisterUse *register_uses_known_path(RegisterReader *r, JSAtom path)
{
    if (!r->capacity || r->failed)
        return NULL;
    uint32_t index = r->index[register_uses_slot(r, LK_USE_PATH, path)];
    return index ? &r->uses[index - 1] : NULL;
}

static bool register_uses_loader(RegisterReader *r, JSAtom path)
{
    RegisterUse *known = register_uses_known_path(r, path);
    if (known && known->mayLoad)
        return true;
    StringImpl *text = JSAtom_impl(r->ctx->rt, path);
    if (!text)
        return false;
    StringView view = StringImpl_view(text);
    uint32_t start = view.length;
    while (start && StringView_at(view, start - 1) != '.')
        start--;
    view.data = (const uint8_t *)view.data + (size_t)start * (view.is8Bit ? 1 : 2);
    view.length -= start;
    return StringView_equal(view, (StringView){ "require", 7, true }) || StringView_equal(view, (StringView){ "getBuiltinModule", 16, true })
        || StringView_equal(view, (StringView){ "_load", 5, true });
}

static int register_uses_options(RegisterReader *r, JSAtom name)
{
    if (register_uses_is(r, name, "fetch") || register_uses_is(r, name, "Bun.fetch"))
        return 2;
    if (register_uses_is(r, name, "Bun.serve") || register_uses_is(r, name, "Bun.listen") || register_uses_is(r, name, "Bun.connect"))
        return 1;
    return 0;
}

static bool register_uses_listener(RegisterReader *r, JSAtom name)
{
    return register_uses_is(r, name, "process.on") || register_uses_is(r, name, "process.once") || register_uses_is(r, name, "process.addListener")
        || register_uses_is(r, name, "process.prependListener") || register_uses_is(r, name, "process.prependOnceListener");
}

static void register_uses_handle(RegisterReader *r)
{
    register_uses_named(r, LK_USE_PATH, "process.channel");
    register_uses_named(r, LK_USE_PATH, "process.channel.handle");
}

static bool register_uses_ignores_handle(UnlinkedFunctionExecutable *fn)
{
    UnlinkedCodeBlock *block = fn->unlinkedCodeBlockForCall;
    if (!block || block->numParameters > 2 || fn->usesNonSimpleParameterList)
        return false;
    for (uint32_t pc = 0; pc < block->instructionsSize;) {
        JSInstruction ins = JSInstructionStream_at(block->instructions, pc);
        pc += ins.size;
        switch (ins.opcodeID) {
        case op_create_direct_arguments: case op_create_scoped_arguments: case op_create_cloned_arguments:
        case op_create_rest: case op_argument_count: case op_get_argument: case op_call_direct_eval:
            return false;
        default:
            break;
        }
    }
    return true;
}

static void register_uses_escape(RegisterReader *r, RegisterValue value)
{
    if (value.allocation)
        value.allocation->exposed = true;
    if (value.kind == RegisterComputed)
        register_uses_unknown(r);
    if (value.localeArgument || value.kind == RegisterComputed || value.kind == RegisterLocale || value.kind == RegisterLocaleCompare)
        register_uses_note(r, LK_USE_LOCALE, JS_ATOM_empty_string);
    if (value.kind != RegisterPath)
        return;
    register_uses_note(r, LK_USE_ALL_OF, value.name);
    if (register_uses_loader(r, value.name) || !value.depth || value.name == r->moduleName || register_uses_is(r, value.name, "import.meta") || register_uses_is(r, value.name, "process"))
        register_uses_note(r, LK_USE_ANY_MODULE, JS_ATOM_empty_string);
    if (value.moduleObject || register_uses_is(r, value.name, "process.mainModule") || register_uses_is(r, value.name, "module.parent") || register_uses_is(r, value.name, "module.children")
        || register_uses_is(r, value.name, "module.constructor") || register_uses_is(r, value.name, "require.main") || register_uses_is(r, value.name, "require.cache")
        || register_uses_is(r, value.name, "module.createRequire"))
        register_uses_note(r, LK_USE_ANY_MODULE, JS_ATOM_empty_string);
    if (register_uses_is(r, value.name, "process") || register_uses_listener(r, value.name)) {
        register_uses_named(r, LK_USE_PATH, "process.anyEvent");
        register_uses_handle(r);
    }
    if (register_uses_is(r, value.name, "Intl"))
        register_uses_note(r, LK_USE_LOCALE, JS_ATOM_empty_string);
    if (register_uses_options(r, value.name))
        register_uses_note(r, LK_USE_UNREAD_OPTIONS, value.name);
    if (register_uses_is(r, value.name, "Function") || register_uses_is(r, value.name, "eval"))
        register_uses_unknown(r);
}

static bool register_uses_locale_method(RegisterReader *r, JSAtom key)
{
    return register_uses_is(r, key, "toLocaleString") || register_uses_is(r, key, "toLocaleDateString") || register_uses_is(r, key, "toLocaleTimeString");
}

static RegisterValue register_uses_create_require(RegisterReader *r)
{
    register_uses_note(r, LK_USE_PATH, r->moduleName);
    return (RegisterValue){ RegisterPath, register_uses_named(r, LK_USE_PATH, "module.createRequire"), 2 };
}

static RegisterValue register_uses_member(RegisterReader *r, RegisterValue base, JSAtom key)
{
    if (base.kind == RegisterArray)
        register_uses_escape(r, base);
    if ((base.kind == RegisterLocale || base.kind == RegisterLocaleCompare)
        && (register_uses_is(r, key, "call") || register_uses_is(r, key, "apply") || register_uses_is(r, key, "bind")))
        register_uses_escape(r, base);
    if (base.kind == RegisterPath && base.depth)
        register_uses_note(r, LK_USE_PATH, base.name);
    if (key == JS_ATOM_constructor) {
        register_uses_named(r, LK_USE_RUNS_TEXT, "the constructor of a function");
        register_uses_unknown(r);
    }
    if (base.kind != RegisterPath && register_uses_is(r, key, "createRequire"))
        return register_uses_create_require(r);
    if (base.kind == RegisterPath && (register_uses_is(r, base.name, "require.cache") || register_uses_is(r, base.name, "module.children")))
        register_uses_note(r, LK_USE_ANY_MODULE, JS_ATOM_empty_string);
    if (base.kind == RegisterComputed) {
        if (register_uses_is(r, key, "call") || register_uses_is(r, key, "apply") || register_uses_is(r, key, "bind"))
            return base;
        register_uses_unknown(r);
    }
    if (base.kind != RegisterPath) {
        if (register_uses_locale_method(r, key))
            return (RegisterValue){ RegisterLocale };
        if (register_uses_is(r, key, "localeCompare"))
            return (RegisterValue){ RegisterLocaleCompare };
        if (register_uses_is(r, key, "require") || register_uses_is(r, key, "_load") || register_uses_is(r, key, "getBuiltinModule"))
            return (RegisterValue){ RegisterPath, r->requireName, 1 };
        return (RegisterValue){0};
    }
    if (register_uses_loader(r, base.name) && register_uses_is(r, key, "resolve"))
        register_uses_named(r, LK_USE_COMPUTED_FILE, "require");
    if (base.depth && (register_uses_is(r, key, "call") || register_uses_is(r, key, "apply") || register_uses_is(r, key, "bind"))) {
        register_uses_escape(r, base);
        register_uses_unknown(r);
    }
    if (register_uses_is(r, base.name, "process") && key == JS_ATOM_default)
        return base;
    if (!base.depth)
        return register_uses_path(r, key);
    if (base.depth >= 4) {
        register_uses_escape(r, base);
        return (RegisterValue){0};
    }
    size_t a, b;
    const char *prefix = JS_AtomToCStringLen(r->ctx, &a, base.name);
    const char *field = JS_AtomToCStringLen(r->ctx, &b, key);
    JSAtom name = JS_ATOM_NULL;
    if (prefix && field) {
        char *joined = js_malloc(r->ctx, a + b + 1);
        if (joined) {
            memcpy(joined, prefix, a);
            joined[a] = '.';
            memcpy(joined + a + 1, field, b);
            name = JS_NewAtomLen(r->ctx, joined, a + b + 1);
            js_free(r->ctx, joined);
        }
    }
    JS_FreeCString(r->ctx, prefix);
    JS_FreeCString(r->ctx, field);
    JSAtom kept = register_uses_note(r, LK_USE_PATH, name);
    JS_FreeAtom(r->ctx, name);
    RegisterValue member = { RegisterPath, kept, base.depth + 1 };
    if (register_uses_is(r, key, "createRequire"))
        return register_uses_create_require(r);
    member.moduleObject = register_uses_is(r, kept, "process.mainModule") || ((base.moduleObject || base.name == r->moduleName || register_uses_loader(r, base.name))
        && (key == JS_ATOM_constructor || register_uses_is(r, key, "parent") || register_uses_is(r, key, "children") || register_uses_is(r, key, "cache") || register_uses_is(r, key, "main")));
    if ((register_uses_is(r, base.name, "Intl") && !register_uses_is(r, key, "supportedValuesOf") && !register_uses_is(r, key, "getCanonicalLocales")) || register_uses_locale_method(r, key) || register_uses_is(r, key, "supportedLocalesOf"))
        member.localeArgument = 1;
    if (register_uses_is(r, key, "localeCompare"))
        member.localeArgument = 2;
    return member;
}

static RegisterValue register_uses_get(RegisterReader *r, RegisterValue *regs, VirtualRegister reg)
{
    if (VirtualRegister_isConstant(reg)) {
        uint32_t index = VirtualRegister_toConstantIndex(reg);
        JSValue value = r->block->constantRegisters[index];
        if (r->block->constantsSourceCodeRepresentation && r->block->constantsSourceCodeRepresentation[index] == SourceCodeRepresentation_LinkTimeConstant
            && JSValue_isInt32(value) && JSValue_asInt32(value) == LinkTimeConstant_importModule)
            return (RegisterValue){ RegisterImport };
        if (JSValue_isInt32(value) && JSValue_asInt32(value) == JS_IMPORT_PHASE_SOURCE)
            return (RegisterValue){ RegisterSourcePhase };
        if (!js_is_string(value))
            return (RegisterValue){ JSValue_isCell(value) ? RegisterUnknown : RegisterPrimitive };
        JSAtom text = JS_ValueToAtom(r->ctx, value);
        JSAtom kept = register_uses_note(r, LK_USE_TEXT, text);
        JS_FreeAtom(r->ctx, text);
        return (RegisterValue){ RegisterText, kept };
    }
    if (reg < 0 && VirtualRegister_toLocal(reg) < r->block->numCalleeLocals)
        return regs[reg];
    if (reg >= CallFrame_thisArgumentOffset && VirtualRegister_toArgument(reg) < r->block->numParameters)
        return regs[reg];
    return (RegisterValue){0};
}

static RegisterKind register_uses_piece(RegisterReader *r, RegisterValue value, bool first)
{
    if (value.kind == RegisterDotted || (first && value.kind == RegisterFile))
        return value.kind;
    if (value.kind != RegisterText)
        return RegisterUnknown;
    size_t length;
    const char *text = JS_AtomToCStringLen(r->ctx, &length, value.name);
    if (!text) {
        r->failed = true;
        return RegisterUnknown;
    }
    RegisterKind kind = RegisterUnknown;
    if (memchr(text, '.', length))
        kind = RegisterDotted;
    else if (first && (*text == '/' || !strncmp(text, "file:", 5)))
        kind = RegisterFile;
    JS_FreeCString(r->ctx, text);
    return kind;
}

static RegisterValue register_uses_call(RegisterReader *r, RegisterValue *regs, const int32_t *args)
{
    RegisterValue fn = register_uses_get(r, regs, args[0]);
    VirtualRegister start = CallFrame_thisArgumentOffset - args[2];
    RegisterValue first = {0};
    int options = fn.kind == RegisterPath ? register_uses_options(r, fn.name) : 0;
    if (options && options < args[1]) {
        RegisterValue object = register_uses_get(r, regs, start + options);
        if (!(object.kind == RegisterObject && !object.allocation->exposed) && object.kind != RegisterPrimitive && object.kind != RegisterSourcePhase)
            register_uses_note(r, LK_USE_UNREAD_OPTIONS, fn.name);
    }
    for (int32_t i = 1; i < args[1]; i++) {
        RegisterValue argument = register_uses_get(r, regs, start + i);
        if (i == 1)
            first = argument;
        if (argument.kind != RegisterArray || !(i == fn.localeArgument || (i == 1 && fn.kind == RegisterLocale) || (i == 2 && fn.kind == RegisterLocaleCompare)))
            register_uses_escape(r, argument);
    }
    RegisterValue result = {0};
    if (fn.kind == RegisterImport) {
        if (args[1] > 3) {
            RegisterValue phase = register_uses_get(r, regs, start + 3);
            if (phase.kind == RegisterSourcePhase)
                register_uses_named(r, LK_USE_ALL_OF, "WebAssembly");
        }
        if (first.kind == RegisterText) {
            register_uses_note(r, LK_USE_MODULE, first.name);
            if (register_uses_is(r, first.name, "process") || register_uses_is(r, first.name, "node:process"))
                register_uses_named(r, LK_USE_ALL_OF, "process");
            if (register_uses_is(r, first.name, "bun"))
                register_uses_named(r, LK_USE_ALL_OF, "Bun");
        } else if (first.kind == RegisterDotted || first.kind == RegisterFile)
            register_uses_named(r, LK_USE_COMPUTED_FILE, "import");
        else
            register_uses_note(r, LK_USE_ANY_IMPORT, JS_ATOM_empty_string);
        return result;
    }
    if (fn.kind == RegisterComputed) {
        register_uses_note(r, LK_USE_COMPUTED_CALL, JS_ATOM_empty_string);
        register_uses_note(r, LK_USE_LOCALE, JS_ATOM_empty_string);
        register_uses_unknown(r);
    }
    if (fn.localeArgument || fn.kind == RegisterLocale || fn.kind == RegisterLocaleCompare) {
        bool second = fn.localeArgument == 2 || fn.kind == RegisterLocaleCompare;
        if (args[1] > (second ? 2 : 1)) {
            RegisterValue locale = second ? register_uses_get(r, regs, start + 2) : first;
            if (locale.kind == RegisterArray && !locale.allocation->exposed) {
                for (uint32_t i = 0; i < locale.allocation->count; i++)
                    register_uses_note(r, LK_USE_LOCALE, locale.allocation->items[i]);
            } else if (locale.kind != RegisterPrimitive && locale.kind != RegisterSourcePhase && !(locale.kind == RegisterText && locale.name == JS_ATOM_empty_string))
                register_uses_note(r, LK_USE_LOCALE, locale.kind == RegisterText ? locale.name : JS_ATOM_empty_string);
        }
    }
    if (fn.kind == RegisterUnknown)
        register_uses_unknown(r);
    if (fn.kind != RegisterPath)
        return result;
    register_uses_note(r, LK_USE_CALL, fn.name);
    register_uses_note(r, LK_USE_PATH, fn.name);
    if (register_uses_loader(r, fn.name)) {
        if (first.kind == RegisterText) {
            register_uses_note(r, LK_USE_MODULE, first.name);
            if (register_uses_is(r, first.name, "process") || register_uses_is(r, first.name, "node:process"))
                result = (RegisterValue){ RegisterPath, register_uses_named(r, LK_USE_PATH, "process"), 1 };
            if (register_uses_is(r, first.name, "bun"))
                result = (RegisterValue){ RegisterPath, register_uses_named(r, LK_USE_PATH, "Bun"), 1 };
        } else if (first.kind == RegisterDotted || first.kind == RegisterFile)
            register_uses_named(r, LK_USE_COMPUTED_FILE, "require");
        else
            register_uses_note(r, LK_USE_ANY_MODULE, JS_ATOM_empty_string);
    }
    if (register_uses_is(r, fn.name, "createRequire") || register_uses_is(r, fn.name, "module.createRequire"))
        result = (RegisterValue){ RegisterPath, r->requireName, 1 };
    if (register_uses_is(r, fn.name, "Function") || register_uses_is(r, fn.name, "eval")) {
        register_uses_note(r, LK_USE_RUNS_TEXT, fn.name);
        register_uses_unknown(r);
    }
    if (register_uses_listener(r, fn.name)) {
        if (first.kind != RegisterText)
            register_uses_named(r, LK_USE_PATH, "process.anyEvent");
        RegisterValue listener = args[1] > 2 ? register_uses_get(r, regs, start + 2) : (RegisterValue){0};
        if (!listener.ignoresHandle && (first.kind != RegisterText || register_uses_is(r, first.name, "message")))
            register_uses_handle(r);
    }
    return result;
}

static RegisterValue register_uses_scope(RegisterReader *r, JSAtom name)
{
    if (name == JS_ATOM_Private_import_meta) {
        register_uses_named(r, LK_USE_PATH, "import");
        return (RegisterValue){ RegisterPath, register_uses_named(r, LK_USE_PATH, "import.meta"), 1 };
    }
    for (int i = 0; r->module && i < r->module->import_entries_count; i++) {
        const JSImportEntry *entry = &r->module->import_entries[i];
        if (entry->local_name != name)
            continue;
        JSAtom module = r->module->req_module_entries[entry->req_module_idx].module_name;
        bool bun = register_uses_is(r, module, "bun");
        if (bun || register_uses_is(r, module, "process") || register_uses_is(r, module, "node:process")) {
            RegisterValue process = { RegisterPath, register_uses_named(r, LK_USE_PATH, bun ? "Bun" : "process"), 1 };
            if (entry->import_name == JS_ATOM_default || entry->import_name == JS_ATOM__star_)
                return process;
            return register_uses_member(r, process, entry->import_name);
        }
        if (register_uses_is(r, module, "module") || register_uses_is(r, module, "node:module")) {
            if (register_uses_is(r, entry->import_name, "createRequire"))
                return register_uses_create_require(r);
            register_uses_note(r, LK_USE_ANY_MODULE, JS_ATOM_empty_string);
        }
    }
    RegisterUse *known = register_uses_known_path(r, name);
    if (known && known->binding.kind != RegisterUnknown) {
        int task = r->current;
        while (task >= 0 && task > known->owner)
            task = r->tasks[task].parent;
        if (task == known->owner)
            return known->binding;
    }
    return register_uses_path(r, name);
}

static RegisterValue register_uses_allocate(RegisterReader *r, RegisterValue *regs, const JSInstruction *ins)
{
    const int32_t *o = ins->operands;
    uint32_t count = 0;
    JSCellButterfly *buffer = NULL;
    if (ins->opcodeID == op_new_array)
        count = o[2];
    if (ins->opcodeID == op_new_array_buffer) {
        if (!VirtualRegister_isConstant(o[1])) {
            register_uses_unknown(r);
            return (RegisterValue){0};
        }
        JSValue constant = r->block->constantRegisters[VirtualRegister_toConstantIndex(o[1])];
        if (!JSValue_isCell(constant) || JSValue_asCell(constant)->type != JSCellButterflyType) {
            register_uses_unknown(r);
            return (RegisterValue){0};
        }
        buffer = (JSCellButterfly *)JSValue_asCell(constant);
        if ((buffer->cell.indexingTypeAndMisc & IndexingShapeMask) == ContiguousShape)
            count = buffer->header.publicLength;
    }
    RegisterAllocation *allocation = js_mallocz(r->ctx, sizeof(*allocation) + count * sizeof(JSAtom));
    if (!allocation) {
        r->failed = true;
        return (RegisterValue){0};
    }
    allocation->next = r->allocations;
    r->allocations = allocation;
    for (uint32_t i = 0; i < count && !r->failed; i++) {
        if (buffer) {
            JSValue item = buffer->values[i];
            if (js_is_string(item)) {
                JSAtom name = JS_ValueToAtom(r->ctx, item);
                allocation->items[allocation->count++] = register_uses_note(r, LK_USE_TEXT, name);
                JS_FreeAtom(r->ctx, name);
            }
        } else {
            RegisterValue item = register_uses_get(r, regs, o[1] - i);
            if (item.kind == RegisterText)
                allocation->items[allocation->count++] = item.name;
            else {
                register_uses_escape(r, item);
                allocation->exposed = true;
            }
        }
    }
    return (RegisterValue){ .kind = ins->opcodeID == op_new_object ? RegisterObject : RegisterArray, .allocation = allocation };
}

static void register_uses_block(RegisterReader *r, UnlinkedCodeBlock *block, bool wrapper)
{
    r->block = block;
    r->position = 0;

    size_t size = (size_t)block->numCalleeLocals + CallFrame_thisArgumentOffset + block->numParameters;
    RegisterValue *storage = js_mallocz(r->ctx, size * sizeof(*storage));
    if (!storage) {
        r->failed = true;
        return;
    }
    RegisterValue *regs = storage + block->numCalleeLocals;
    if (wrapper && block->numParameters >= 4) {
        regs[CallFrame_thisArgumentOffset + 2] = (RegisterValue){ RegisterPath, r->requireName, 1 };
        regs[CallFrame_thisArgumentOffset + 3] = (RegisterValue){ RegisterPath, r->moduleName, 1 };
    }
    if (block->exceptionHandlerCount)
        register_uses_unknown(r);
    for (uint32_t i = 0; i < block->constantRegisterCount && !r->failed; i++)
        if (js_is_string(block->constantRegisters[i]))
            register_uses_get(r, regs, FirstConstantRegisterIndex + i);
    for (uint32_t pc = 0; pc < block->instructionsSize && !r->failed;) {
        r->position = pc;
        JSInstruction ins = JSInstructionStream_at(block->instructions, pc);
        pc += ins.size;
        const int32_t *o = ins.operands;
        RegisterValue value = {0};
        switch (ins.opcodeID) {
        case op_enter: case op_check_traps: case op_check_tdz: case op_nop: case op_unreachable:
        case op_identity_with_profile:
            continue;
        case op_mov:
            value = register_uses_get(r, regs, o[1]);
            break;
        case op_strcat: case op_add: {
            int32_t count = ins.opcodeID == op_add ? 2 : o[2];
            for (int32_t j = 0; j < count; j++) {
                RegisterValue piece = register_uses_get(r, regs, ins.opcodeID == op_add ? o[j + 1] : o[1] - j);
                register_uses_escape(r, piece);
                RegisterKind kind = register_uses_piece(r, piece, !j);
                if (kind != RegisterUnknown)
                    value.kind = kind;
            }
            break;
        }
        case op_get_from_scope:
            value = register_uses_scope(r, block->identifiers[o[2]]);
            break;
        case op_get_by_id: case op_get_by_id_direct:
            value = register_uses_member(r, register_uses_get(r, regs, o[1]), block->identifiers[o[2]]);
            break;
        case op_get_length:
            value = register_uses_member(r, register_uses_get(r, regs, o[1]), JS_ATOM_length);
            break;
        case op_get_by_val: case op_get_by_val_with_this: {
            RegisterValue base = register_uses_get(r, regs, o[1]);
            RegisterValue key = register_uses_get(r, regs, o[ins.opcodeID == op_get_by_val ? 2 : 3]);
            if (key.kind == RegisterText)
                value = register_uses_member(r, base, key.name);
            else {
                register_uses_escape(r, base);
                if (base.kind == RegisterLocal)
                    register_uses_named(r, LK_USE_RUNS_TEXT, "the constructor of a function");
                if (key.kind != RegisterPrimitive && key.kind != RegisterSourcePhase)
                    value.kind = RegisterComputed;
            }
            break;
        }
        case op_put_getter_by_id: case op_put_setter_by_id: case op_put_getter_setter_by_id:
            if (r->sealed)
                register_uses_note(r, LK_USE_KEY, block->identifiers[o[1]]);
            register_uses_escape(r, register_uses_get(r, regs, o[0]));
            register_uses_escape(r, register_uses_get(r, regs, o[3]));
            if (ins.opcodeID == op_put_getter_setter_by_id)
                register_uses_escape(r, register_uses_get(r, regs, o[4]));
            continue;
        case op_put_getter_by_val: case op_put_setter_by_val: case op_define_data_property: case op_define_accessor_property:
        case op_put_by_val: case op_put_by_val_direct: {
            RegisterValue key = register_uses_get(r, regs, o[1]);
            if (r->sealed && key.kind == RegisterText)
                register_uses_note(r, LK_USE_KEY, key.name);
            register_uses_escape(r, register_uses_get(r, regs, o[0]));
            register_uses_escape(r, register_uses_get(r, regs, o[ins.opcodeID == op_put_getter_by_val || ins.opcodeID == op_put_setter_by_val ? 3 : 2]));
            if (ins.opcodeID == op_define_accessor_property)
                register_uses_escape(r, register_uses_get(r, regs, o[3]));
            if (key.kind != RegisterText)
                register_uses_unknown(r);
            continue;
        }
        case op_put_by_id: case op_put_to_scope: {
            JSAtom name = block->identifiers[o[1]];
            if (ins.opcodeID == op_put_by_id) {
                if (r->sealed)
                    register_uses_note(r, LK_USE_KEY, name);
                RegisterValue base = register_uses_get(r, regs, o[0]);
                if (base.kind == RegisterArray)
                    register_uses_escape(r, base);
                register_uses_member(r, base, name);
            } else {
                register_uses_path(r, name);
                RegisterValue stored = register_uses_get(r, regs, o[2]);
                if (name == r->defaultName) {
                    bool written = stored.kind == RegisterObject && !stored.allocation->exposed;
                    if (block->codeType == ModuleCode && (written || stored.kind == RegisterLocal || stored.kind == RegisterText
                        || stored.kind == RegisterPrimitive || stored.kind == RegisterSourcePhase))
                        r->knownDefault = true;
                    else
                        r->unreadDefault = true;
                }
                RegisterUse *known = register_uses_known_path(r, name);
                if (known) {
                    if (stored.kind == RegisterPath && register_uses_loader(r, stored.name))
                        known->mayLoad = true;
                    unsigned initialization = (o[3] & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift;
                    bool same = known->owner == r->current && known->binding.kind == stored.kind && known->binding.name == stored.name;
                    if ((!known->assigned || same) && initialization == InitializationMode_ConstInitialization && (stored.kind == RegisterPath || stored.kind == RegisterText)) {
                        known->binding = stored;
                        known->owner = r->current;
                    } else if (known->binding.kind != RegisterUnknown) {
                        known->binding = (RegisterValue){0};
                        register_uses_unknown(r);
                    }
                    known->assigned = true;
                }
            }
            register_uses_escape(r, register_uses_get(r, regs, o[2]));
            continue;
        }
        case op_call_varargs: case op_tail_call_varargs: case op_call_varargs_with_spread: case op_construct_varargs: {
            RegisterValue fn = register_uses_get(r, regs, o[1]);
            if (fn.kind == RegisterComputed)
                register_uses_note(r, LK_USE_COMPUTED_CALL, JS_ATOM_empty_string);
            if (fn.kind == RegisterPath)
                register_uses_note(r, LK_USE_CALL, fn.name);
            if (fn.kind == RegisterImport)
                register_uses_note(r, LK_USE_ANY_IMPORT, JS_ATOM_empty_string);
            register_uses_escape(r, fn);
            register_uses_unknown(r);
            break;
        }
        case op_call_ignore_result:
            register_uses_call(r, regs, o);
            continue;
        case op_call_direct_eval:
            register_uses_named(r, LK_USE_RUNS_TEXT, "eval");
            register_uses_unknown(r);
            value = register_uses_call(r, regs, o + 1);
            break;
        case op_call: case op_tail_call: case op_construct:
            value = register_uses_call(r, regs, o + 1);
            break;
        case op_jtrue: case op_jfalse: {
            int32_t jump = UnlinkedCodeBlock_jumpOffset(block, r->position, &ins);
            if (pc < block->instructionsSize) {
                JSInstruction next = JSInstructionStream_at(block->instructions, pc);
                if (next.opcodeID == op_ret && jump == ins.size + next.size)
                    continue;
            }
            register_uses_unknown(r);
            continue;
        }
        case op_ret: case op_throw:
            register_uses_escape(r, register_uses_get(r, regs, o[0]));
            continue;
        case op_new_func: case op_new_func_exp: case op_new_async_func: case op_new_async_func_exp:
        case op_new_generator_func: case op_new_generator_func_exp: case op_new_async_generator_func: case op_new_async_generator_func_exp:
            value.kind = RegisterLocal;
            if (ins.opcodeID == op_new_func || ins.opcodeID == op_new_func_exp)
                value.ignoresHandle = register_uses_ignores_handle((ins.opcodeID == op_new_func ? block->functionDecls : block->functionExprs)[o[2]]);
            break;
        case op_new_object: case op_new_array: case op_new_array_buffer:
            value = register_uses_allocate(r, regs, &ins);
            break;
        case op_new_reg_exp:
            register_uses_named(r, LK_USE_PATH, "RegExp");
            break;
        case op_get_scope: case op_resolve_scope: case op_create_lexical_environment: case op_get_parent_scope:
        case op_create_this: case op_is_object: case op_typeof: case op_not: case op_eq: case op_neq: case op_stricteq: case op_nstricteq:
            break;
        default:
            register_uses_unknown(r);
            continue;
        }
        if ((o[0] < 0 && VirtualRegister_toLocal(o[0]) < block->numCalleeLocals)
            || (o[0] >= CallFrame_thisArgumentOffset && VirtualRegister_toArgument(o[0]) < block->numParameters))
            regs[o[0]] = value;
        else
            register_uses_unknown(r);
    }
    while (r->allocations) {
        RegisterAllocation *allocation = r->allocations;
        r->allocations = allocation->next;
        js_free(r->ctx, allocation);
    }
    js_free(r->ctx, storage);
}

static void register_uses_walk(RegisterReader *r, UnlinkedCodeBlock *root)
{
    int capacity = 0, count = 0;
    for (int i = -1; i < count && !r->failed; i++) {
        r->current = i;
        UnlinkedFunctionExecutable *f = i < 0 ? NULL : r->tasks[i].function;
        UnlinkedCodeBlock *call = f ? f->unlinkedCodeBlockForCall : root;
        UnlinkedCodeBlock *construct = f ? f->unlinkedCodeBlockForConstruct : NULL;
        bool wrapper = f && !r->module && root->functionExprCount == 1 && root->functionExprs[0] == f;
        if (!call)
            register_uses_unknown(r);
        for (int mode = 0; mode < 2 && !r->failed; mode++) {
            UnlinkedCodeBlock *block = mode ? construct : call;
            if (!block)
                continue;
            register_uses_block(r, block, wrapper);
            for (unsigned table = 0; table < 2 && !r->failed; table++) {
                uint32_t n = table ? block->functionExprCount : block->functionDeclCount;
                UnlinkedFunctionExecutable **children = table ? block->functionExprs : block->functionDecls;
                if (!n)
                    continue;
                if (mode && call && n == (table ? call->functionExprCount : call->functionDeclCount)
                    && !memcmp(children, table ? call->functionExprs : call->functionDecls, n * sizeof(*children)))
                    continue;
                if (n > (uint32_t)(INT_MAX - count)) {
                    JS_ThrowOutOfMemory(r->ctx);
                    r->failed = true;
                    break;
                }
                if (js_resize_array(r->ctx, (void **)&r->tasks, sizeof(*r->tasks), &capacity, count + n)) {
                    r->failed = true;
                    break;
                }
                for (uint32_t j = 0; j < n; j++)
                    r->tasks[count++] = (RegisterTask){ children[j], i };
            }
        }
    }
    js_free(r->ctx, r->tasks);
}

static void register_uses_module(RegisterReader *r)
{
    JSModuleDef *module = r->module;
    for (int i = 0; i < module->req_module_entries_count && !r->failed; i++) {
        JSReqModuleEntry *request = &module->req_module_entries[i];
        JSAtom name = request->module_name;
        register_uses_note(r, LK_USE_MODULE, name);
        if (request->phase == JS_IMPORT_PHASE_SOURCE)
            register_uses_named(r, LK_USE_ALL_OF, "WebAssembly");
        if (module->export_entries_count || module->star_export_entries_count) {
            if (register_uses_is(r, name, "process") || register_uses_is(r, name, "node:process"))
                register_uses_named(r, LK_USE_ALL_OF, "process");
            if (register_uses_is(r, name, "bun"))
                register_uses_named(r, LK_USE_ALL_OF, "Bun");
        }
        JSValue attributes = WriteBarrier_get(&request->attributes);
        if (!r->sealed || !JS_IsObject(attributes))
            continue;
        JSValue type = JS_GetPropertyStr(r->ctx, attributes, "type");
        if (JS_IsException(type))
            r->failed = true;
        if (js_is_string(type)) {
            register_uses_named(r, LK_USE_KEY, "with");
            register_uses_named(r, LK_USE_KEY, "type");
            JSAtom text = JS_ValueToAtom(r->ctx, type);
            register_uses_note(r, LK_USE_TEXT, text);
            JS_FreeAtom(r->ctx, text);
        }
        JS_FreeValue(r->ctx, type);
    }
    if (!r->sealed)
        return;
    for (int i = 0; i < module->export_entries_count; i++) {
        JSAtom name = module->export_entries[i].export_name;
        register_uses_note(r, LK_USE_KEY, name);
        if (name == JS_ATOM_default && module->export_entries[i].export_type == JS_EXPORT_TYPE_LOCAL)
            r->defaultName = module->export_entries[i].local_name;
        if ((name == JS_ATOM_default && !r->defaultName) || register_uses_is(r, name, "then"))
            r->unreadDefault = true;
    }
    for (int i = 0; i < module->import_entries_count; i++)
        register_uses_note(r, LK_USE_KEY, module->import_entries[i].import_name);
}

static bool register_uses_read(JSContext *ctx, const uint8_t *bytes, size_t length, LkUseFunction *use, void *opaque, bool sealed)
{
    CompiledHeader header = {0};
    if (length >= sizeof(header))
        memcpy(&header, bytes, sizeof(header));
    if (!compiled_open(ctx, bytes, length, header.kind == COMPILED_SCRIPT ? COMPILED_SCRIPT : COMPILED_MODULE, &header))
        return false;
    size_t offset = sizeof(header) + header.attributes_length;
    JSValue read = JS_ReadObject(ctx, bytes + offset, length - offset, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(read))
        return false;
    JSModuleDef *module = JSValue_isCell(read) && JSValue_asCell(read)->type == ObjectType && JS_VALUE_GET_TAG(read) == JS_TAG_MODULE ? JS_VALUE_GET_PTR(read) : NULL;
    UnlinkedCodeBlock *root = js_compiled_listing(read);
    RegisterReader reader = { .ctx = ctx, .module = module, .sealed = sealed };
    if (!root || (module != NULL) != (header.kind == COMPILED_MODULE) || root->codeType != (module ? ModuleCode : GlobalCode)) {
        compiled_throw_damaged(ctx);
        reader.failed = true;
    } else if (module && !compiled_restore_attributes(ctx, module, bytes + sizeof(header), header.attributes_length))
        reader.failed = true;
    else {
        reader.requireName = JS_NewAtom(ctx, "require");
        reader.moduleName = JS_NewAtom(ctx, "module");
        reader.failed = !reader.requireName || !reader.moduleName;
        if (module)
            register_uses_module(&reader);
        if (!reader.failed)
            register_uses_walk(&reader, root);
        if (reader.unreadDefault || (reader.defaultName && !reader.knownDefault)) {
            reader.block = NULL;
            register_uses_named(&reader, LK_USE_UNREAD_OPTIONS, "export default");
        }
    }
    for (uint32_t i = 0; i < reader.count; i++) {
        RegisterUse item = reader.uses[i];
        if (!reader.failed) {
            size_t size;
            const char *name = JS_AtomToCStringLen(ctx, &size, item.name);
            if (!name)
                reader.failed = true;
            else {
                use(opaque, item.kind, name, size, item.line, item.column);
                JS_FreeCString(ctx, name);
            }
        }
        JS_FreeAtom(ctx, item.name);
    }
    JS_FreeAtom(ctx, reader.requireName);
    JS_FreeAtom(ctx, reader.moduleName);
    js_free(ctx, reader.index);
    js_free(ctx, reader.uses);
    if (module)
        js_free_module_def(ctx, module);
    JS_FreeValue(ctx, read);
    return !reader.failed;
}

#endif
