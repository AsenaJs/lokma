/// The part of door 3 (doors_code_today.h) that goes over the instructions of a function. `parser/functions.c` includes it, when the table of the instructions is there.
///
/// On the new core none of these reads instructions: a constructor is in `UnlinkedFunctionExecutable.constructorKind`, a `try` in the handlers of the CodeBlock, an `await` in the
/// UnlinkedCodeBlock, and a function that has made a tail call has no frame any more.
#ifndef LOKMA_DOORS_LISTING_TODAY_H
#define LOKMA_DOORS_LISTING_TODAY_H

/// The function of a walk stands in the body of a `try` that has a `catch`. One that has only a `finally` counts too, as it did before this door.
JS_DOOR_FAR bool js_walk_is_in_try(const JSWalk *walk)
{
    if (!walk->code || !walk->pc)
        return false;
    const uint8_t *bytes = walk->code->byte_code_buf;
    int length = walk->code->byte_code_len;
    if (walk->pc <= bytes || walk->pc > bytes + length)
        return false;
    int target = (int)(walk->pc - bytes);
    for (int at = 0; at < length; at += short_opcode_info(bytes[at]).size) {
        if (bytes[at] != OP_catch)
            continue;
        int64_t handler = (int64_t)at + 1 + (int32_t)get_u32(bytes + at + 1);
        if (at < target && target <= handler && handler + 5 < length && !(bytes[handler] == OP_gosub && bytes[handler + 5] == OP_throw))
            return true;
    }
    return false;
}

/// Whether the instruction at `pc` hands on the value on top, directly or behind jumps. `pc` may be inside of an instruction: the answer means nothing then, but nothing outside of the
/// code is read.
JS_DOOR_FAR bool js_listing_returns_at(const JSCode *code, int64_t pc)
{
    const uint8_t *bytes = code->byte_code_buf;
    const int64_t length = code->byte_code_len;
    for (int jumps = 0; jumps < 8 && pc >= 0 && pc < length; jumps++) {
        if (bytes[pc] == OP_goto && pc + 5 <= length)
            pc += 1 + (int64_t)(int32_t)get_u32(bytes + pc + 1);
        else if (bytes[pc] == OP_goto16 && pc + 3 <= length)
            pc += 1 + (int16_t)get_u16(bytes + pc + 1);
        else if (bytes[pc] == OP_goto8 && pc + 2 <= length)
            pc += 1 + (int8_t)bytes[pc + 1];
        else
            return bytes[pc] == OP_return;
    }
    return false;
}

/// The function of a walk waits for a call and returns what that gives, whether it is a tail call or not. `return new C(...list)` is none: that is an `OP_apply` with an operand that is not 0.
/// Only a function that has called one can be asked: the one on top runs the instruction that it is at. A call leaves `cur_pc` behind itself, `OP_apply` at its operand.
JS_DOOR_FAR bool js_walk_returns_result(const JSWalk *walk)
{
    const JSCode *code = walk->code;
    if (!code || !walk->pc)
        return false;
    const uint8_t *bytes = code->byte_code_buf;
    int at = walk->pc - bytes;
    if (at < 1 || at > code->byte_code_len)
        return false;
    bool may_be_tail_call = at >= 3 && (bytes[at - 3] == OP_tail_call || bytes[at - 3] == OP_tail_call_method);
    bool may_be_apply = bytes[at - 1] == OP_apply && js_listing_returns_at(code, at + 2);
    if (!may_be_tail_call && !may_be_apply && !js_listing_returns_at(code, at))
        return false;
    int last = OP_invalid;
    int start = 0;
    int end = 0;
    while (end < at) {
        start = end;
        last = bytes[start];
        end = start + short_opcode_info(last).size;
    }
    if (last == OP_apply)
        return start + 1 == at && !get_u16(bytes + at) && js_listing_returns_at(code, end);
    if (end != at)
        return false;
    if (last == OP_tail_call || last == OP_tail_call_method)
        return true;
    return (last == OP_call || last == OP_call_method || (last >= OP_call0 && last <= OP_call3)) && js_listing_returns_at(code, end);
}

/// The constructor of a class, written or not.
JS_DOOR_FAR bool js_code_is_class_constructor(const JSCode *code)
{
    for (int at = 0; at < code->byte_code_len; at += short_opcode_info(code->byte_code_buf[at]).size)
        if (code->byte_code_buf[at] == OP_check_ctor || code->byte_code_buf[at] == OP_init_ctor)
            return true;
    return false;
}
typedef enum JSDefaultConstructor { JSDefaultConstructor_none, JSDefaultConstructor_base, JSDefaultConstructor_derived } JSDefaultConstructor;
/// The constructor of a class that writes none. What makes a constructor one is behind the variables that the engine sets first.
JS_DOOR_FAR JSDefaultConstructor js_code_default_constructor(const JSCode *code)
{
    enum { FIRST_INSTRUCTIONS = 8 };
    if (code->func_kind != JS_FUNC_NORMAL || js_pc2line_len(code))
        return JSDefaultConstructor_none;
    uint32_t pc = 0;
    for (int i = 0; i < FIRST_INSTRUCTIONS && pc < code->byte_code_len; i++) {
        int op = code->byte_code_buf[pc];
        if (op == OP_init_ctor)
            return JSDefaultConstructor_derived;
        if (op == OP_check_ctor)
            return JSDefaultConstructor_base;
        pc += short_opcode_info(op).size;
    }
    return JSDefaultConstructor_none;
}
/// There is an `await` in it. None of a function inside of it.
JS_DOOR_FAR bool js_code_awaits(const JSCode *code)
{
    for (int at = 0; at < code->byte_code_len; at += short_opcode_info(code->byte_code_buf[at]).size)
        if (code->byte_code_buf[at] == OP_await)
            return true;
    return false;
}
#endif
