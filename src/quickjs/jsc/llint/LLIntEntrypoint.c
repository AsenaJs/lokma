/// The machine code with which a new CodeBlock begins: the prologue of the interpreter for its kind, one JITCode for all of the kind. After llint/LLIntEntrypoint.cpp (two-clause BSD).
#include "LowLevelInterpreter.h"
#include "jsc/bytecode/CodeBlockWanted.h"

/// Shared and never freed: each holds a count of its own.
static const JITCodeMethods noMethods;
#define ENTRY(name, call, arityCheck) static JITCode name = { .vtable = &noMethods, .refCount = 1, .jitType = JITType_InterpreterThunk, .entry = { (void *)(call), (void *)(arityCheck) } };
ENTRY(programCode, llint_program_prologue, llint_program_prologue)
ENTRY(moduleProgramCode, llint_module_program_prologue, llint_module_program_prologue)
ENTRY(evalCode, llint_eval_prologue, llint_eval_prologue)
ENTRY(functionForCallCode, llint_function_for_call_prologue, llint_function_for_call_arity_check)
ENTRY(functionForConstructCode, llint_function_for_construct_prologue, llint_function_for_construct_arity_check)

static JITCode *codeFor(const CodeBlock *code)
{
    switch ((CodeType)code->unlinkedCode->codeType) {
    case GlobalCode: return &programCode;
    case ModuleCode: return &moduleProgramCode;
    case EvalCode: return &evalCode;
    case FunctionCode: return code->specializationKind == CodeForCall ? &functionForCallCode : &functionForConstructCode;
    }
    __builtin_trap();
}

void LLInt_setEntrypoint(CodeBlock *code)
{
    JITCode *entry = codeFor(code);
    JITCode_ref(entry);
    code->jitCode = entry;
}

const void *LLInt_handleCatch(uint8_t width)
{
    return width == 1 ? (const void *)llint_op_catch_narrow : width == 2 ? (const void *)llint_op_catch_wide16 : (const void *)llint_op_catch_wide32;
}
