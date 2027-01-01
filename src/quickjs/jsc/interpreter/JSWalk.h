/// Our own declarations for the port.
/// The walk of the shared half (js_walk_begin and its kin) on the new core: thin over StackVisitor. Takes the place of the struct in engine/core/objects.c.
#ifndef LOKMA_JS_WALK_H
#define LOKMA_JS_WALK_H
#include "Interpreter.h"

/// `frame` is NULL at the end, `code` for a function in C. `function` is undefined for a program, a module or an eval. `pc` is the instruction that runs. The code of a function that has left by
/// a tail call, and a frame that never began (a zombie), are not shown.
struct JSWalk {
    CallFrame *frame;
    JSValueConst function;
    struct FunctionExecutable *code;
    const uint8_t *pc;
    bool is_constructor;
    StackVisitor visitor;
};
#endif
