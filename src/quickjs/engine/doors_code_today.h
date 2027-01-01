/// Door 3, questions to code, with the bodies for quickjs-ng's own core. `docs/lokma-jit/borders/doors.h` is the contract for the new one, with the same names.
///
/// JSCode is the text of one function in one realm, or of a program, an `eval` or a module: today JSFunctionBytecode, later FunctionExecutable with its UnlinkedFunctionExecutable.
/// Nobody outside of the core reads a field of it. All that a door gives back is borrowed and lives as long as the code.
///
/// | question | door |
/// |---|---|
/// | the code of a function, of a value | `js_function_code`, `js_object_code`, `js_value_code`, back with `js_code_value` |
/// | what it is | `js_code_is`, `js_code_kind`, `js_code_is_class_constructor`, `js_code_default_constructor`, `js_code_awaits` |
/// | where it comes from | `js_code_name`, `js_code_file`, `js_code_script`, `js_code_line`, `js_code_column`, `js_code_realm` |
/// | its text | `js_code_text`, `js_code_text_length`, `js_code_whole_text`, `js_code_text_value` |
/// | the place of a throw or a call | `js_code_position`, `js_code_has_positions`, `js_walk_has_position`; what stands there: `js_walk_is_at`, `js_walk_is_in_try`, `js_walk_returns_result` |
/// | | those that look at more than one instruction are in `doors_listing_today.h`, behind the table of instructions |
/// | functions inside of it | `js_code_next_inner` |
/// | its variables | `js_code_argument_count`, `js_code_variable_count`, `js_code_captured_count`, `js_code_captured_name` |
/// | what the host has hung on it | `js_code_host_value`, `js_code_set_host_value` |
/// | changes, before it runs | `js_code_set_file`, `js_code_set_script`, `js_code_drop_text`, `js_code_mark_builtin` |
/// | the stack code of the parser | `js_listing_…`: for `glue/uses.c` and its like, which read a whole program before it runs. On the new core a function keeps it until its first call |
#ifndef LOKMA_DOORS_CODE_TODAY_H
#define LOKMA_DOORS_CODE_TODAY_H

typedef JSFunctionBytecode JSCode;

/// NULL for a function that no script declares, and for anything that is no function.
JS_DOOR JSCode *js_function_code(JSValueConst function) { return JS_GetFunctionBytecode(function); }
/// Of an object whose class has code (js_class_has_bytecode).
JS_DOOR JSCode *js_object_code(const JSObject *function) { return function->u.func.function_bytecode; }
/// Code by itself, as compiling gives it (JS_TAG_FUNCTION_BYTECODE). NULL for any other value, a function too.
JS_DOOR JSCode *js_value_code(JSValueConst value) { return JS_VALUE_GET_TAG(value) == JS_TAG_FUNCTION_BYTECODE ? JS_VALUE_GET_PTR(value) : NULL; }
JS_DOOR JSValue js_code_value(const JSCode *code) { return JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, (JSCode *)code); }

/// `prototype`: the function gets a property of that name as an object at its birth. A generator gets another one and has the flag not.
/// `mayUse…` is what an `eval` in the code may write. mayUseSuperProperty also tells a method or class from a plain function.
typedef enum JSCodeFlag {
    JSCodeFlag_strict, JSCodeFlag_builtin, JSCodeFlag_prototype, JSCodeFlag_derivedConstructor,
    JSCodeFlag_mayUseNewTarget, JSCodeFlag_mayUseSuperCall, JSCodeFlag_mayUseSuperProperty, JSCodeFlag_mayUseArguments
} JSCodeFlag;
JS_DOOR bool js_code_is(const JSCode *code, JSCodeFlag flag)
{
    switch (flag) {
    case JSCodeFlag_strict: return code->is_strict_mode;
    case JSCodeFlag_builtin: return code->is_builtin;
    case JSCodeFlag_prototype: return code->has_prototype;
    case JSCodeFlag_derivedConstructor: return code->is_derived_class_constructor;
    case JSCodeFlag_mayUseNewTarget: return code->new_target_allowed;
    case JSCodeFlag_mayUseSuperCall: return code->super_call_allowed;
    case JSCodeFlag_mayUseSuperProperty: return code->super_allowed;
    case JSCodeFlag_mayUseArguments: return code->arguments_allowed;
    }
    abort();
}
/// JS_FUNC_NORMAL, _GENERATOR, _ASYNC or _ASYNC_GENERATOR.
JS_DOOR int js_code_kind(const JSCode *code) { return code->func_kind; }

/// The name in the text, JS_ATOM_NULL or the empty one without; JS_ATOM__eval_ for the code of a script, a module or an `eval`.
JS_DOOR JSAtom js_code_name(const JSCode *code) { return code->func_name; }
JS_DOOR JSAtom js_code_file(const JSCode *code) { return code->filename; }
/// The text that it was compiled out of, for the doors alone. With `has_place` another text lies in the same field.
JS_DOOR JSSourceText *js_code_kept_text(const JSCode *code) { return code->has_place ? NULL : code->text; }
/// The script or module that it belongs to. The code of `eval` and `new Function` belongs to the one that made it.
JS_DOOR JSAtom js_code_script(const JSCode *code)
{
    const JSSourceText *text = js_code_kept_text(code);
    return text && text->script != JS_ATOM_NULL ? text->script : code->filename;
}
/// Where it begins, from 1 on. A line of 0 or less: the code has no place that anybody should see.
JS_DOOR int js_code_line(const JSCode *code) { return code->line_num; }
JS_DOOR int js_code_column(const JSCode *code) { return code->col_num; }
JS_DOOR JSContext *js_code_realm(const JSCode *code) { return code->realm; }

/// The text of the function in UTF-8, NULL if it was left out or lies with the host. It does not end with a zero.
JS_DOOR const char *js_code_text(const JSCode *code) { return code->source; }
JS_DOOR size_t js_code_text_length(const JSCode *code) { return code->source_len; }
/// The text of the whole script that the function was compiled out of; js_code_text() lies in it. NULL if it was not kept.
JS_DOOR const char *js_code_whole_text(const JSCode *code, size_t *length)
{
    const JSSourceText *text = js_code_kept_text(code);
    *length = text ? text->len : 0;
    return text ? text->buf : NULL;
}
/// The text for Function.prototype.toString, owned; undefined if there is none to show, as for a function of the built-in library.
JS_DOOR JSValue js_code_text_value(JSContext *ctx, const JSCode *code)
{
    if (code->source && !code->is_builtin)
        return JS_NewStringLen(ctx, code->source, code->source_len);
    if (code->has_place)
        return js_sub_string(ctx, code->program, code->source_pos, code->source_pos + code->source_len);
    return JS_UNDEFINED;
}

/// Line and column of an instruction, by js_walk_position().
JS_DOOR int js_code_position(JSContext *ctx, const JSCode *code, uint32_t position, int *column) { return find_line_num(ctx, (JSCode *)code, position, column); }
/// The code says more than where it begins.
JS_DOOR bool js_code_has_positions(const JSCode *code) { return js_pc2line_len(code); }
/// Where in its code the frame of a function that waits stands, for js_code_position(). The frame must have run.
JS_DOOR uint32_t js_frame_position(const CallFrame *frame, const JSCode *code) { return frame->cur_pc - code->byte_code_buf - 1; }
/// The function has begun: js_walk_position() is one of its instructions. For a walk that has `code`.
JS_DOOR bool js_walk_has_position(const JSWalk *walk) { return walk->pc && walk->pc > walk->code->byte_code_buf; }

/// What the function of a walk does at this moment.
typedef enum JSStep { JSStep_getVariable, JSStep_putVariable, JSStep_in } JSStep;
/// JSStep_getVariable and _putVariable: of a global variable called `name`. False for a walk without code or position.
JS_DOOR_FAR bool js_walk_is_at(const JSWalk *walk, JSStep step, JSAtom name)
{
    if (!walk->code || !walk->pc)
        return false;
    ptrdiff_t behind = walk->pc - walk->code->byte_code_buf;
    switch (step) {
    case JSStep_getVariable: return behind >= 5 && walk->pc[-5] == OP_get_var && get_u32(walk->pc - 4) == name;
    case JSStep_putVariable: return behind >= 5 && walk->pc[-5] == OP_put_var && get_u32(walk->pc - 4) == name;
    case JSStep_in: return behind > 0 && walk->pc[-1] == OP_in;
    }
    abort();
}

/// The functions that stand directly in it, NULL behind the last one. Begins with a cursor of 0. A function of an image that nobody has called yet shows none.
JS_DOOR JSCode *js_code_next_inner(const JSCode *code, uint32_t *cursor)
{
    while (*cursor < (uint32_t)code->cpool_count) {
        JSCode *inner = js_value_code(code->cpool[(*cursor)++]);
        if (inner)
            return inner;
    }
    return NULL;
}

/// Parameters up to a rest one, also those with a default. Function.length is another number.
JS_DOOR int js_code_argument_count(const JSCode *code) { return code->arg_count; }
JS_DOOR int js_code_variable_count(const JSCode *code) { return code->var_count; }
/// The variables of functions around it that it uses, or a function inside of it.
JS_DOOR int js_code_captured_count(const JSCode *code) { return code->closure_var_count; }
/// JS_ATOM_NULL for a function of an image that nobody has called yet.
JS_DOOR JSAtom js_code_captured_name(const JSCode *code, int index) { return code->closure_var ? code->closure_var[index].var_name : JS_ATOM_NULL; }

/// A value that the host has compiled into the code, for node:vm and a `//# sourceURL`, or anything else that happens to be its last constant: ask what it is. Undefined without one.
JS_DOOR JSValue js_code_host_value(const JSCode *code) { return code->cpool_count ? code->cpool[code->cpool_count - 1] : JS_UNDEFINED; }
/// Only for code that has one already.
JS_DOOR void js_code_set_host_value(JSContext *ctx, JSCode *code, JSValue owned) { set_value(ctx, &code->cpool[code->cpool_count - 1], owned); }

/// Of this function alone, not of those inside of it. So with all doors that change something.
JS_DOOR void js_code_set_file(JSContext *ctx, JSCode *code, JSAtom file)
{
    JSAtom before = code->filename;
    code->filename = JS_DupAtom(ctx, file);
    JS_FreeAtom(ctx, before);
}
/// For all functions of the same text at once. Nothing happens if a script is known already, or if no text was kept.
JS_DOOR void js_code_set_script(JSContext *ctx, JSCode *code, JSAtom script)
{
    JSSourceText *text = js_code_kept_text(code);
    if (text && text->script == JS_ATOM_NULL)
        text->script = JS_DupAtom(ctx, script);
}
/// For code that has its own text (js_code_text).
JS_DOOR void js_code_drop_text(JSRuntime *rt, JSCode *code)
{
    assert(!code->has_place);
    js_free_source_text(rt, code->text);
    code->text = NULL;
    code->source = NULL;
    code->source_len = 0;
}
JS_DOOR void js_code_mark_builtin(JSCode *code) { code->is_builtin = true; }

/// Memory of the listing and the constants, and of the tables beside them, in bytes. A text counts for each function in it. For heap snapshots.
JS_DOOR size_t js_code_size(const JSCode *code) { return sizeof(*code) + (js_is_unread(code) ? 0 : code->byte_code_len) + code->cpool_count * sizeof(JSValue) + js_parts_size(code->parts); }
JS_DOOR size_t js_code_tables_size(const JSCode *code)
{
    if (js_is_unread(code) || code->parts)
        return 0;
    return (code->arg_count + code->var_count) * sizeof(JSVarDef) + code->closure_var_count * sizeof(JSClosureVar) + (code->in_image ? 0 : code->source_len + js_pc2line_len(code));
}
/// A constant belongs to the function that was compiled, not to a listing that the core has made out of it.
JS_DOOR int js_code_own_constant_count(const JSCode *code) { return code->parts ? 0 : code->cpool_count; }

JS_DOOR const uint8_t *js_listing_bytes(const JSCode *code) { return code->byte_code_buf; }
JS_DOOR int js_listing_length(const JSCode *code) { return code->byte_code_len; }
JS_DOOR int js_listing_stack_size(const JSCode *code) { return code->stack_size; }
JS_DOOR int js_listing_constant_count(const JSCode *code) { return code->cpool_count; }
JS_DOOR JSValue js_listing_constant(const JSCode *code, uint32_t index) { return code->cpool[index]; }
JS_DOOR const JSValue *js_listing_constants(const JSCode *code) { return code->cpool; }
JS_DOOR const JSClosureVar *js_listing_captured(const JSCode *code, int index) { return code->closure_var ? &code->closure_var[index] : NULL; }
/// The arguments, behind them the variables. NULL if they were left out.
JS_DOOR const JSVarDef *js_listing_variables(const JSCode *code) { return code->vardefs; }
/// Which text belongs to which instruction, for the errors that name an expression (js_find_source_range).
JS_DOOR const uint8_t *js_listing_ranges(const JSCode *code, int *length)
{
    *length = code->ranges_len;
    return *length ? code->pc2line_buf + js_pc2line_len(code) : NULL;
}
/// The table of lines and columns, as js_code_position() reads it. For dumps.
JS_DOOR const uint8_t *js_listing_positions(const JSCode *code, int *length)
{
    *length = js_pc2line_len(code);
    return code->pc2line_buf;
}
#endif
