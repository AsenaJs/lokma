/// Baseline selection after JavaScriptCore bytecode/CodeBlock.cpp (WebKit 84806acd06f6, three-clause BSD).
#include "code_block.h"

CodeBlock *CodeBlock_baselineAlternative(CodeBlock *code)
{
    CodeBlock *result = code->alternative ? code->alternative : code;
    JITType type = CodeBlock_jitType(result);
    if (type != JITType_None && !JITCode_isBaselineCode(type))
        __builtin_trap();
    return result;
}
