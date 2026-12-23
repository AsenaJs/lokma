/// Where `shadow.c` finds the JavaScript function that runs. Compile it to assembly with the flags that the build has for
/// `src/quickjs/lokma.c`: each line with an `@` in it is a line of the header that `LOKMA_SHADOW_ENGINE` names.
///
///     clang <flags> -O0 -S -o - src/lokma/cut/shadow_offsets.c | sed -n 's/.*"@\([A-Z_]*\) \$*\([0-9]*\)".*/#define \1 \2/p'
#include "../../quickjs/core.c"

#define SAY(name, value) __asm__ volatile("\n.ascii \"@" #name " %0\"" ::"i"((long)(value)))

void lokma_shadow_offsets(void)
{
    SAY(CONTEXT_RUNTIME, offsetof(JSContext, rt));
    SAY(CONTEXT_LINK, offsetof(JSContext, link));
    SAY(RUNTIME_FRAME, offsetof(JSRuntime, current_stack_frame));
    SAY(RUNTIME_ATOMS, offsetof(JSRuntime, atom_array));
    SAY(RUNTIME_ATOM_COUNT, offsetof(JSRuntime, atom_size));
    SAY(FRAME_BEFORE, offsetof(JSStackFrame, prev_frame));
    SAY(FRAME_FUNCTION, offsetof(JSStackFrame, cur_func));
    SAY(OBJECT_CLASS, offsetof(JSObject, class_id));
    SAY(OBJECT_CODE, offsetof(JSObject, u.func.function_bytecode));
    SAY(CODE_NAME, offsetof(JSFunctionBytecode, func_name));
    SAY(CODE_FILE, offsetof(JSFunctionBytecode, filename));
    SAY(CODE_LINE, offsetof(JSFunctionBytecode, line_num));
    SAY(CODE_COLUMN, offsetof(JSFunctionBytecode, col_num));
    SAY(CLASS_FUNCTION, JS_CLASS_BYTECODE_FUNCTION);
    SAY(CLASS_GENERATOR, JS_CLASS_GENERATOR_FUNCTION);
    SAY(CLASS_ASYNC, JS_CLASS_ASYNC_FUNCTION);
    SAY(CLASS_ASYNC_GENERATOR, JS_CLASS_ASYNC_GENERATOR_FUNCTION);
    SAY(STRING_TEXT, sizeof(JSString));
}
