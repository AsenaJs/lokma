#include "code_block.h"
#include "osr.h"
#include <stdio.h>

void *__real_DFG_prepareOSREntry(VM *, CallFrame *, CodeBlock *, BytecodeIndex);

void *__wrap_DFG_prepareOSREntry(VM *vm, CallFrame *frame, CodeBlock *code, BytecodeIndex index)
{
    void *buffer = __real_DFG_prepareOSREntry(vm, frame, code, index);
    if (buffer && BytecodeIndex_offset(index))
        fprintf(stderr, "DFG loop OSR accepted %p\n", (void *)code->ownerExecutable);
    return buffer;
}
