/// The pieces of the interpreter that move the stack pointer, after llint/LowLevelInterpreter.asm, LowLevelInterpreter64.asm and LLIntThunks.cpp (two-clause BSD). Which registers hold what
/// at a dispatch says LowLevelInterpreter.h. On x64 the stack pointer lies there 8 bytes below the end of the frame, because a body expects to stand behind a call.
///
/// Each piece is `naked`; its numbers are operands with names, so the compiler takes them from the headers.
#include "LowLevelInterpreter.h"
#include "executable.h"
#include "thunks.h"

enum {
    VMEntryTotalFrameSize = (sizeof(VMEntryRecord) + 15) & ~15,
    Counter = offsetof(UnlinkedCodeBlock, llintExecuteCounter) + offsetof(ExecutionCounter, counter),
};
#define VMFIELD(field) (LLInt_VMFieldsOffset + offsetof(VMFields, field))
#define NUMBERS \
    [codeBlock] "i"(offsetof(CallFrame, codeBlock)), [callee] "i"(offsetof(CallFrame, callee)), [argc] "i"(offsetof(CallFrame, argumentCountIncludingThis)), \
    [callSite] "i"(offsetof(CallFrame, callSiteIndex)), [locals] "i"(offsetof(CodeBlock, numCalleeLocals)), [parameters] "i"(offsetof(CodeBlock, numParameters)), \
    [unlinked] "i"(offsetof(CodeBlock, unlinkedCode)), [vm] "i"(offsetof(CodeBlock, vm)), [instructions] "i"(offsetof(CodeBlock, instructionsRawPointer)), \
    [jitData] "i"(offsetof(CodeBlock, jitData)), [metadata] "i"(offsetof(CodeBlock, metadata)), [counter] "i"(Counter), [blockMask] "i"(-(int64_t)blockSize), \
    [blockVM] "i"(offsetof(MarkedBlockHeader, vm)), [topCallFrame] "i"(VMFIELD(topCallFrame)), [topEntryFrame] "i"(VMFIELD(topEntryFrame)), [exception] "i"(VMFIELD(exception)), \
    [catchFrame] "i"(VMFIELD(callFrameForCatch)), [catchPC] "i"(VMFIELD(targetInterpreterPCForThrow)), [catchMachinePC] "i"(VMFIELD(targetMachinePCForThrow)), \
    [hostReturn] "i"(VMFIELD(encodedHostCallReturnValue)), [softLimit] "i"(VMFIELD(softStackLimit)), [trapLimit] "i"(VMFIELD(trapAwareSoftStackLimit)), [record] "i"(VMEntryTotalFrameSize), \
    [recordVM] "i"(offsetof(VMEntryRecord, vm)), [recordContext] "i"(offsetof(VMEntryRecord, context)), [recordTop] "i"(offsetof(VMEntryRecord, prevTopCallFrame)), \
    [recordEntry] "i"(offsetof(VMEntryRecord, prevTopEntryFrame)), [saved] "i"(offsetof(VMEntryRecord, calleeSaveRegistersBuffer) - VMEntryTotalFrameSize), \
    [protoArgc] "i"(offsetof(ProtoCallFrame, argumentCountIncludingThis)), [protoPadded] "i"(offsetof(ProtoCallFrame, paddedArgCount)), [protoArgs] "i"(offsetof(ProtoCallFrame, args)), \
    [protoContext] "i"(offsetof(ProtoCallFrame, context)), [undefined] "i"(ValueUndefined), [valueException] "i"(ValueException), [numberTagTop] "i"(NumberTag >> 48)
/// The numbers of the calls that find their code by themselves.
#define CALL_NUMBERS \
    NUMBERS, [cellType] "i"(offsetof(JSCell, type)), [structureID] "i"(offsetof(JSCell, structureID)), [functionType] "i"(JSFunctionType), [executableType] "i"(FunctionExecutableType), \
    [executable] "i"(offsetof(JSFunction, executableOrRareData)), [rareExecutable] "i"(offsetof(FunctionRareData, executable) - 1), [callCode] "i"(offsetof(FunctionExecutable, codeBlockForCall)), \
    [constructCode] "i"(offsetof(FunctionExecutable, codeBlockForConstruct)), [callEntry] "i"(offsetof(FunctionExecutable, jitCodeForCallWithArityCheck)), \
    [constructEntry] "i"(offsetof(FunctionExecutable, jitCodeForConstructWithArityCheck)), [stub] "i"(offsetof(CallLinkInfo, stub)), [slots] "i"(offsetof(PolymorphicCallStubRoutine, slots)), \
    [slotSize] "i"(sizeof(CallSlot)), [slotTarget] "i"(offsetof(CallSlot, target)), [slotCode] "i"(offsetof(CallSlot, codeBlock)), [realm] "i"(offsetof(Structure, realm)), \
    [thisArgument] "i"(offsetof(CallFrame, thisArgument)), [arguments] "i"(offsetof(CallFrame, arguments)), [reads] "i"(offsetof(NativeExecutable, readsArguments)), \
    [scope] "i"(offsetof(JSCallee, scopeChain)), [firstEnvironment] "i"(GlobalLexicalEnvironmentType), [environments] "i"(LastScopeType - GlobalLexicalEnvironmentType), [function] "i"(offsetof(NativeExecutable, function)), [constructor] "i"(offsetof(NativeExecutable, constructor))
_Static_assert(NumberTag << 16 == 0, "one instruction on arm64");
_Static_assert(offsetof(ProtoCallFrame, thisArgument) == 24 && offsetof(CallFrame, thisArgument) == offsetof(CallFrame, codeBlock) + 24, "four words are copied as they are");
_Static_assert(offsetof(CallSlot, calleeOrExecutable) == 0 && sizeof(CallSlot) == 32, "the search goes from slot to slot");
_Static_assert(offsetof(CallFrame, callSiteIndex) == offsetof(CallFrame, argumentCountIncludingThis) + 4, "both in one word");

#define STRING2(x) #x
#define STRING(x) STRING2(x)
#define SYMBOL(name) STRING(__USER_LABEL_PREFIX__) #name
#if defined(__APPLE__)
#define HIDDEN(name) ".globl " SYMBOL(name) "\n.private_extern " SYMBOL(name) "\n"
#else
#define HIDDEN(name) ".globl " SYMBOL(name) "\n.hidden " SYMBOL(name) "\n"
#endif
#define PIECE(name) __attribute__((naked)) void name(void)
#define HANDLER(name) __attribute__((naked)) void name(LLINT_PARAMS)

#if defined(__x86_64__)

#define NEXT_INSTRUCTION "movzbl (%%r13,%%rsi), %%eax\n leaq " SYMBOL(LLInt_opcodeMap) "(%%rip), %%r10\n jmpq *(%%r10,%%rax,8)\n"
#define SAVE_CALLEE_SAVES "movq %%r15, -8(%%rbp)\n movq %%r14, -16(%%rbp)\n movq %%r13, -24(%%rbp)\n movq %%r12, -32(%%rbp)\n"
#define RESTORE_CALLEE_SAVES "movq -32(%%rbp), %%r12\n movq -24(%%rbp), %%r13\n movq -16(%%rbp), %%r14\n movq -8(%%rbp), %%r15\n"
/// restoreStackPointerAfterCall. `below` is 8 in front of a body and 0 in front of a call. Uses r10.
#define RESTORE_STACK_POINTER(below) \
    "movq %c[codeBlock](%%rbp), %%r10\n movl %c[locals](%%r10), %%r10d\n shlq $3, %%r10\n negq %%r10\n leaq -" #below "(%%rbp,%%r10), %%rsp\n"
/// getVMFromCallFrame, into r10. A frame with a CodeBlock says it, any other by the block of its callee.
#define VM_FROM_FRAME \
    "movq %c[codeBlock](%%rbp), %%r10\n testq %%r10, %%r10\n jz 81f\n movq %c[vm](%%r10), %%r10\n jmp 82f\n 81: movq %c[callee](%%rbp), %%r10\n" \
    "andq $%c[blockMask], %%r10\n movq %c[blockVM](%%r10), %%r10\n 82:\n"


/// doVMEntry. The function in C gets its frame from the entry, for it makes none: caller, no CodeBlock, and the realm of the callee.
#define ENTRY(name, call) \
    EncodedJSValue __attribute__((naked)) name(const void *, VM *, const ProtoCallFrame *) \
    { \
        __asm__("pushq %%rbp\n movq %%rsp, %%rbp\n subq $%c[record], %%rsp\n" \
                "movq %c[protoContext](%%rdx), %%rax\n movq %%rsi, %c[recordVM](%%rsp)\n movq %%rax, %c[recordContext](%%rsp)\n" \
                "movq %c[topCallFrame](%%rsi), %%rax\n movq %%rax, %c[recordTop](%%rsp)\n movq %c[topEntryFrame](%%rsi), %%rax\n movq %%rax, %c[recordEntry](%%rsp)\n" \
                "movl %c[protoPadded](%%rdx), %%ecx\n leaq 40(,%%rcx,8), %%rax\n movq %%rsp, %%r9\n subq %%rax, %%r9\n" \
                "cmpq %%r9, %c[softLimit](%%rsi)\n ja 9f\n movq %%r9, %%rsp\n" \
                "movq (%%rdx), %%rax\n movq %%rax, 16(%%rsp)\n movq 8(%%rdx), %%rax\n movq %%rax, 24(%%rsp)\n" \
                "movq 16(%%rdx), %%rax\n movq %%rax, 32(%%rsp)\n movq 24(%%rdx), %%rax\n movq %%rax, 40(%%rsp)\n" \
                "movl %c[protoArgc](%%rdx), %%r8d\n movq %c[protoArgs](%%rdx), %%r9\n" \
                "1: cmpl %%r8d, %%ecx\n jbe 2f\n decl %%ecx\n movq $%c[undefined], 40(%%rsp,%%rcx,8)\n jmp 1b\n" \
                "2: decl %%r8d\n jz 3f\n movq -8(%%r9,%%r8,8), %%rax\n movq %%rax, 40(%%rsp,%%r8,8)\n jmp 2b\n" \
                "3: movq %%rsp, %c[topCallFrame](%%rsi)\n movq %%rbp, %c[topEntryFrame](%%rsi)\n" \
                call \
                "4: leaq -%c[record](%%rbp), %%r10\n movq %c[recordVM](%%r10), %%rsi\n movq %c[recordTop](%%r10), %%r11\n movq %%r11, %c[topCallFrame](%%rsi)\n" \
                "movq %c[recordEntry](%%r10), %%r11\n movq %%r11, %c[topEntryFrame](%%rsi)\n movq %%rbp, %%rsp\n popq %%rbp\n retq\n" \
                "9: movq %%rsi, %%rdi\n movq %%rdx, %%rsi\n callq " SYMBOL(llint_throw_stack_overflow_error) "\n movl $%c[valueException], %%eax\n jmp 4b\n" ::CALL_NUMBERS); \
    }
#define CALL_JAVASCRIPT "addq $16, %%rsp\n callq *%%rdi\n"
#define CALL_NATIVE \
    "movq %%rdi, %%r11\n movq %%rbp, (%%rsp)\n movq $0, %c[codeBlock](%%rsp)\n movq %c[callee](%%rsp), %%rax\n movl %c[structureID](%%rax), %%edi\n" \
    "addq " SYMBOL(structureIDBase) "(%%rip), %%rdi\n movq %c[realm](%%rdi), %%rdi\n movq %c[thisArgument](%%rsp), %%rsi\n movl %c[argc](%%rsp), %%edx\n decl %%edx\n" \
    "leaq %c[arguments](%%rsp), %%rcx\n callq *%%r11\n"
ENTRY(llint_vm_entry_to_javascript, CALL_JAVASCRIPT)
ENTRY(llint_vm_entry_to_native, CALL_NATIVE)

PIECE(llint_handle_uncaught_exception)
{
    __asm__(VM_FROM_FRAME "movq %c[topEntryFrame](%%r10), %%rbp\n"
            "movq %c[saved](%%rbp), %%rbx\n movq %c[saved]+8(%%rbp), %%r12\n movq %c[saved]+16(%%rbp), %%r13\n movq %c[saved]+24(%%rbp), %%r14\n movq %c[saved]+32(%%rbp), %%r15\n"
            "movq $0, %c[catchFrame](%%r10)\n leaq -%c[record](%%rbp), %%r11\n"
            "movq %c[recordTop](%%r11), %%rax\n movq %%rax, %c[topCallFrame](%%r10)\n movq %c[recordEntry](%%r11), %%rax\n movq %%rax, %c[topEntryFrame](%%r10)\n"
            "movl $%c[valueException], %%eax\n movq %%rbp, %%rsp\n popq %%rbp\n retq\n" ::NUMBERS);
}

HANDLER(llint_throw_from_slow_path_trampoline)
{
    __asm__("andq $-16, %%rsp\n" VM_FROM_FRAME "movq %c[topEntryFrame](%%r10), %%r11\n"
            "movq %%rbx, %c[saved](%%r11)\n movq %%r12, %c[saved]+8(%%r11)\n movq %%r13, %c[saved]+16(%%r11)\n movq %%r14, %c[saved]+24(%%r11)\n movq %%r15, %c[saved]+32(%%r11)\n"
            "movq %%rbp, %%rdi\n movl %c[callSite](%%rbp), %%esi\n callq " SYMBOL(llint_slow_path_handle_exception) "\n" VM_FROM_FRAME "jmpq *%c[catchMachinePC](%%r10)\n" ::NUMBERS);
}

#define CATCH(size) \
    HANDLER(llint_op_catch_##size) \
    { \
        __asm__(VM_FROM_FRAME "movq %c[topEntryFrame](%%r10), %%r11\n movq %c[saved](%%r11), %%rbx\n movq %c[catchFrame](%%r10), %%rbp\n movq $0, %c[catchFrame](%%r10)\n" \
                "movq %c[catchPC](%%r10), %%rsi\n" RESTORE_STACK_POINTER(8) "movq %c[codeBlock](%%rbp), %%r10\n movq %c[metadata](%%r10), %%r12\n movq %c[instructions](%%r10), %%r13\n" \
                "movabsq $%c[numberTagTop]<<48, %%r14\n leaq 3(%%r14), %%r15\n subq %%r13, %%rsi\n movq %%rbp, %%rdi\n jmp " SYMBOL(llint_catch_body_##size) "\n" ::NUMBERS); \
    }

HANDLER(llint_call_slow_path)
{
    __asm__("pushq %%rcx\n addq %%r13, %%rsi\n callq *%%rdx\n popq %%rcx\n cmpq $-1, %%rdx\n je 1f\n"
            "leaq (%%rax,%%rcx), %%rsi\n subq %%r13, %%rsi\n movq %%rbp, %%rdi\n" NEXT_INSTRUCTION "1: jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

HANDLER(llint_call_slow_path_then)
{
    __asm__("pushq %%rcx\n addq %%r13, %%rsi\n callq *%%rdx\n popq %%rcx\n cmpq $-1, %%rdx\n je 1f\n"
            "movq %%rax, %%rsi\n subq %%r13, %%rsi\n movq %%rbp, %%rdi\n jmpq *%%rcx\n 1: jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

HANDLER(llint_call_varargs_frame)
{
    __asm__("subq $24, %%rsp\n movq %%rcx, 8(%%rsp)\n movq %%r8, (%%rsp)\n addq %%r13, %%rsi\n callq *%%rdx\n movq 8(%%rsp), %%rcx\n movq (%%rsp), %%r8\n cmpq $-1, %%rdx\n je 1f\n"
            "leaq -16(%%rdx), %%rsp\n movq %%r8, 8(%%rsp)\n movl %c[callSite](%%rbp), %%esi\n addq %%r13, %%rsi\n movq %%rbp, %%rdi\n callq *%%rcx\n popq %%r8\n popq %%rcx\n cmpq $-1, %%rdx\n je 1f\n"
            "leaq -8(%%rdx), %%rsp\n movl %c[callSite](%%rbp), %%esi\n movq %%rbp, %%rdi\n jmpq *%%rcx\n 1: jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

/// Behind the label nothing is right but rbp, the four registers and rax: an exit comes here too.
#define RETURN_LOCATION(name, size) \
    HIDDEN(llint_op_##name##_return_location_##size) SYMBOL(llint_op_##name##_return_location_##size) ":\n" RESTORE_STACK_POINTER(8) \
    "movl %c[callSite](%%rbp), %%esi\n movq %%rbp, %%rdi\n movq %%rax, %%rdx\n jmp " SYMBOL(llint_after_##name##_##size) "\n"
#define CALL_TARGET "movq %c[callee](%%rcx), %%rax\n leaq 16(%%rcx), %%rsp\n callq *%%r8\n"
#define STOP "ud2\n"

#define TAIL_CALL(size) \
    HANDLER(llint_piece_tail_call_##size) \
    { \
        __asm__(RESTORE_CALLEE_SAVES "movl %c[argc](%%rbp), %%eax\n movq %c[codeBlock](%%rbp), %%r9\n movl %c[parameters](%%r9), %%r9d\n cmpl %%r9d, %%eax\n cmovbl %%r9d, %%eax\n" \
                "leaq 55(,%%rax,8), %%rax\n andq $-16, %%rax\n leaq (%%rbp,%%rax), %%r9\n movl %c[argc](%%rcx), %%r10d\n leaq 55(,%%r10,8), %%r10\n andq $-16, %%r10\n subq %%r10, %%r9\n" \
                "movq 8(%%rbp), %%r11\n movq %%r11, 8(%%rcx)\n movq %c[callee](%%rcx), %%rax\n movq (%%rbp), %%rbp\n" \
                "1: subq $8, %%r10\n movq (%%rcx,%%r10), %%r11\n movq %%r11, (%%r9,%%r10)\n cmpq $8, %%r10\n jne 1b\n leaq 8(%%r9), %%rsp\n jmpq *%%r8\n" ::NUMBERS); \
    }

HANDLER(llint_do_return)
{
    __asm__("movq %%rdx, %%rax\n" RESTORE_CALLEE_SAVES "movq %%rbp, %%rsp\n popq %%rbp\n retq\n" ::NUMBERS);
}

/// Way 2, and with ARITY way 6. r9 is the slots that the frame moves by, below 0.
#define PROLOGUE(name, osr, arity, skip) \
    PIECE(name) \
    { \
        __asm__("pushq %%rbp\n movq %%rsp, %%rbp\n movq %c[codeBlock](%%rbp), %%rsi\n movq %c[unlinked](%%rsi), %%rax\n addl $5, %c[counter](%%rax)\n js 1f\n" \
                "movq %%rbp, %%rdi\n xorl %%esi, %%esi\n callq " SYMBOL(osr) "\n testq %%rax, %%rax\n jz 2f\n movq %%rbp, %%rsp\n popq %%rbp\n jmpq *%%rax\n" \
                "2: movq %c[codeBlock](%%rbp), %%rsi\n 1:\n" SAVE_CALLEE_SAVES "subq $32, %%rsp\n" \
                "movl %c[locals](%%rsi), %%eax\n shlq $3, %%rax\n negq %%rax\n addq %%rbp, %%rax\n movq %c[vm](%%rsi), %%rdx\n cmpq %%rax, %c[trapLimit](%%rdx)\n jbe 4f\n" \
                "movq %%rax, %%rdx\n movq %%rbp, %%rdi\n movq %c[instructions](%%rsi), %%rsi\n callq " SYMBOL(llint_check_stack_and_vm_traps) "\n testq %%rdx, %%rdx\n jnz 8f\n" \
                "movq %c[codeBlock](%%rbp), %%rsi\n movl %c[locals](%%rsi), %%eax\n shlq $3, %%rax\n negq %%rax\n addq %%rbp, %%rax\n" \
                "4: xorl %%ecx, %%ecx\n 5: cmpq %%rax, %%rsp\n jbe 6f\n pushq %%rcx\n pushq %%rcx\n jmp 5b\n 6:\n" arity \
                "movq %%rbp, %%rdi\n movq $" #skip ", %%rdx\n subq $8, %%rsp\n jmp " SYMBOL(llint_function_initialization) "\n" \
                "8:" RESTORE_CALLEE_SAVES "movq %%rdx, %%rbp\n jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS); \
    }
#define NO_ARITY ""
#define ARITY \
    "movl %c[argc](%%rbp), %%eax\n movl %c[parameters](%%rsi), %%ecx\n cmpl %%ecx, %%eax\n jae 7f\n leal 5(%%rcx), %%edx\n andl $1, %%edx\n addl %%edx, %%ecx\n subl %%eax, %%ecx\n" \
    "leal 1(%%rcx), %%edx\n andl $-2, %%edx\n shlq $3, %%rdx\n movq %%rsp, %%r9\n subq %%rdx, %%r9\n movq %c[vm](%%rsi), %%rdx\n cmpq %%r9, %c[softLimit](%%rdx)\n jbe 31f\n" \
    "movq %%rbp, %%rdi\n movq %c[instructions](%%rsi), %%rsi\n callq " SYMBOL(llint_slow_path_arityCheck) "\n testl %%eax, %%eax\n jnz 8f\n movl %%edx, %%ecx\n testl %%ecx, %%ecx\n jz 7f\n" \
    "31: movl %c[argc](%%rbp), %%eax\n addl $5, %%eax\n testl $1, %%ecx\n jz 32f\n movq $%c[undefined], (%%rbp,%%rax,8)\n incl %%eax\n andl $-2, %%ecx\n jz 7f\n" \
    "32: movl %%ecx, %%r9d\n negq %%r9\n leaq -32(%%rbp), %%r10\n addl $4, %%eax\n leaq (%%rbp,%%r9,8), %%rbp\n leaq (%%rsp,%%r9,8), %%rsp\n" \
    "33: movq (%%r10), %%rdx\n movq %%rdx, (%%r10,%%r9,8)\n addq $8, %%r10\n decl %%eax\n jnz 33b\n 34: movq $%c[undefined], (%%r10,%%r9,8)\n addq $8, %%r10\n decl %%ecx\n jnz 34b\n 7:\n"

PIECE(llint_normal_osr_exit_trampoline)
{
    __asm__("movq %%r8, %%rsi\n movq %%rbp, %%rdi\n" RESTORE_STACK_POINTER(8) NEXT_INSTRUCTION ::NUMBERS);
}

#define CHECKPOINT_EXIT(name, function) \
    PIECE(name) \
    { \
        __asm__(RESTORE_STACK_POINTER(0) "movq %%rbp, %%rdi\n movq %%rax, %%rsi\n callq " SYMBOL(function) "\n movq %c[codeBlock](%%rbp), %%r10\n movq %c[vm](%%r10), %%r11\n" \
                "cmpq $0, %c[exception](%%r11)\n jne 1f\n cmpq $1, %%rax\n jne 2f\n movq %c[jitData](%%r10), %%r13\n 2: movq %%rax, %%r8\n subq %%r13, %%r8\n jmpq *%%rdx\n" \
                "1: jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS); \
    }

/// checkSwitchToJITForLoop: t0 is llint_loop_osr, t1 the length of the instruction. Code of Baseline is entered with the stack pointer of the second word and its data in r13.
HANDLER(llint_call_loop_osr)
{
    __asm__("pushq %%rcx\n addq %%r13, %%rsi\n callq *%%rdx\n popq %%rcx\n testq %%rax, %%rax\n jz 1f\n movq %%rdx, %%rsp\n movq %c[codeBlock](%%rbp), %%r13\n movq %c[jitData](%%r13), %%r13\n jmpq *%%rax\n"
            "1: movl %c[callSite](%%rbp), %%esi\n addq %%rcx, %%rsi\n movq %%rbp, %%rdi\n" NEXT_INSTRUCTION ::NUMBERS);
}

/// The calls below begin behind the call: the callee in rax, the CallLinkInfo in rdx, the CodeBlock of the new frame at 8(rsp). Until they jump, both registers stay.
/// linkFor: the return address on the stack becomes that of a small frame, the new one lies above it.
#define LINK_FOR(function) \
    "pushq %%rbp\n movq %%rsp, %%rbp\n movq %%rbp, %%rdi\n movq %%rdx, %%rsi\n callq " SYMBOL(function) "\n testq %%rdx, %%rdx\n jnz 71f\n popq %%rbp\n jmpq *%%rax\n" \
    "71: jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n"
/// Into r11, or to 70.
#define EXECUTABLE_OF_CALLEE \
    "movabsq $%c[numberTagTop]<<48, %%r10\n orq $3, %%r10\n testq %%r10, %%rax\n jnz 70f\n cmpb $%c[functionType], %c[cellType](%%rax)\n jne 70f\n" UNTAG_EXECUTABLE("rax")
#define UNTAG_EXECUTABLE(callee) "movq %c[executable](%%" callee "), %%r11\n testb $1, %%r11b\n jz 72f\n movq %c[rareExecutable](%%r11), %%r11\n 72:\n"
#define VIRTUAL(name, entry, code) \
    PIECE(name) \
    { \
        __asm__(EXECUTABLE_OF_CALLEE "movq %c[" #entry "](%%r11), %%r8\n testq %%r8, %%r8\n jz 70f\n xorl %%ecx, %%ecx\n cmpb $%c[executableType], %c[cellType](%%r11)\n jne 1f\n" \
                "movq %c[" #code "](%%r11), %%rcx\n 1: movq %%rcx, 8(%%rsp)\n jmpq *%%r8\n 70:\n" LINK_FOR(llint_virtual_call)::CALL_NUMBERS); \
    }
#define POLYMORPHIC(name, find, wanted) \
    PIECE(name) \
    { \
        __asm__(find "movq %c[stub](%%rdx), %%r9\n addq $%c[slots], %%r9\n 1: movq (%%r9), %%rcx\n cmpq " wanted ", %%rcx\n je 2f\n testq %%rcx, %%rcx\n jz 70f\n addq $%c[slotSize], %%r9\n jmp 1b\n" \
                "2: movq %c[slotCode](%%r9), %%rcx\n movq %%rcx, 8(%%rsp)\n jmpq *%c[slotTarget](%%r9)\n 70:\n" LINK_FOR(llint_polymorphic_call)::CALL_NUMBERS); \
    }
#define CALLEE_ITSELF "%%rax"
#define CALLEE_EXECUTABLE "%%r11"

/// A cell comes back protected, as the library of quickjs-ng gives what the caller owns; from here on the frame holds it. The realm is the scope of the callee. A function in C that reads more arguments than came gets a copy with `undefined` behind them, below the frame.
/// toThis() for a function in C: an environment, which a call of a plain name inside of `with` has as `this`, becomes undefined. JavaScriptCore's host functions ask for themselves.
#define THIS_WITHOUT_SCOPE \
    "movabsq $%c[numberTagTop]<<48, %%r8\n orq $3, %%r8\n testq %%r8, %%rsi\n jnz 8f\n movzbl %c[cellType](%%rsi), %%r8d\n subl $%c[firstEnvironment], %%r8d\n cmpl $%c[environments], %%r8d\n ja 8f\n" \
    "movq $%c[undefined], %%rsi\n 8:\n"
#define NATIVE(name, function, hide) \
    PIECE(name) \
    { \
        __asm__("pushq %%rbp\n movq %%rsp, %%rbp\n movq $0, %c[codeBlock](%%rbp)\n movq %c[callee](%%rbp), %%rax\n" UNTAG_EXECUTABLE("rax") VM_FROM_FRAME "movq %%rbp, %c[topCallFrame](%%r10)\n" \
                "movq %c[scope](%%rax), %%rdi\n movq %c[thisArgument](%%rbp), %%rsi\n" hide \
                "movl %c[argc](%%rbp), %%edx\n decl %%edx\n leaq %c[arguments](%%rbp), %%rcx\n movzbl %c[reads](%%r11), %%r8d\n cmpl %%r8d, %%edx\n jae 3f\n" \
                "leal 1(%%r8), %%r9d\n andl $-2, %%r9d\n shlq $3, %%r9\n movq %%rsp, %%rax\n subq %%r9, %%rax\n cmpq %c[softLimit](%%r10), %%rax\n jb 7f\n movq %%rax, %%rsp\n" \
                "1: decl %%r8d\n movq $%c[undefined], %%rax\n cmpl %%edx, %%r8d\n jae 2f\n movq (%%rcx,%%r8,8), %%rax\n 2: movq %%rax, (%%rsp,%%r8,8)\n testl %%r8d, %%r8d\n jnz 1b\n movq %%rsp, %%rcx\n" \
                "3: callq *%c[" #function "](%%r11)\n movq %%rbp, %%rsp\n" VM_FROM_FRAME \
                "movabsq $%c[numberTagTop]<<48, %%r11\n orq $3, %%r11\n testq %%r11, %%rax\n jnz 5f\n cmpq $%c[deleted], %%rax\n jbe 5f\n" \
                "pushq %%r10\n pushq %%rax\n movq %%r10, %%rdi\n movq %%rax, %%rsi\n callq " SYMBOL(Heap_unprotectCell) "\n popq %%rax\n popq %%r10\n" \
                "5: cmpq $0, %c[exception](%%r10)\n jne 4f\n popq %%rbp\n retq\n" \
                "7: movq %%r10, %%rdi\n xorl %%esi, %%esi\n callq " SYMBOL(llint_throw_stack_overflow_error) "\n" VM_FROM_FRAME \
                "4: movq %%rbp, %c[topCallFrame](%%r10)\n jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::CALL_NUMBERS, [deleted] "i"(ValueDeleted)); \
    }

/// linkFor has run a callee that is no JSFunction and left the result in the VM.
PIECE(llint_get_host_call_return_value)
{
    __asm__("movq %c[callee]-8(%%rsp), %%r10\n andq $%c[blockMask], %%r10\n movq %c[blockVM](%%r10), %%r10\n movq %c[hostReturn](%%r10), %%rax\n retq\n" ::NUMBERS);
}

PIECE(llint_throw_during_call_trampoline)
{
    __asm__("popq %%rdx\n jmp " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

#elif defined(__aarch64__)

#if defined(__APPLE__)
#define ADDRESS_OF(reg, name) "adrp " reg ", " SYMBOL(name) "@PAGE\n add " reg ", " reg ", " SYMBOL(name) "@PAGEOFF\n"
#else
#define ADDRESS_OF(reg, name) "adrp " reg ", " SYMBOL(name) "\n add " reg ", " reg ", :lo12:" SYMBOL(name) "\n"
#endif
#define RELOAD "mov x5, x25\n mov x6, x26\n mov x7, x27\n"
#define NEXT_INSTRUCTION "ldrb w9, [x26, x1]\n" ADDRESS_OF("x10", LLInt_opcodeMap) "ldr x9, [x10, x9, lsl #3]\n br x9\n"
#define SAVE_CALLEE_SAVES "stp x25, x26, [x29, #-32]\n stp x27, x28, [x29, #-16]\n"
#define RESTORE_CALLEE_SAVES "ldp x25, x26, [x29, #-32]\n ldp x27, x28, [x29, #-16]\n"
#define RESTORE_STACK_POINTER(below) "ldr x9, [x29, #%c[codeBlock]]\n ldr w9, [x9, #%c[locals]]\n sub sp, x29, x9, lsl #3\n"
/// Into x10.
#define VM_FROM_FRAME \
    "ldr x10, [x29, #%c[codeBlock]]\n cbz x10, 81f\n ldr x10, [x10, #%c[vm]]\n b 82f\n 81: ldr x10, [x29, #%c[callee]]\n and x10, x10, #%c[blockMask]\n ldr x10, [x10, #%c[blockVM]]\n 82:\n"
#define ALL_CALLEE_SAVES(pair, base) \
    pair " x19, x20, [" base "]\n" pair " x21, x22, [" base ", #16]\n" pair " x23, x24, [" base ", #32]\n" pair " x25, x26, [" base ", #48]\n" pair " x27, x28, [" base ", #64]\n" \
    pair " d8, d9, [" base ", #80]\n" pair " d10, d11, [" base ", #96]\n" pair " d12, d13, [" base ", #112]\n" pair " d14, d15, [" base ", #128]\n"

#define ENTRY(name, call) \
    EncodedJSValue __attribute__((naked)) name(const void *, VM *, const ProtoCallFrame *) \
    { \
        __asm__("stp x29, x30, [sp, #-16]!\n mov x29, sp\n sub sp, sp, #%c[record]\n" \
                "ldr x3, [x2, #%c[protoContext]]\n str x1, [sp, #%c[recordVM]]\n str x3, [sp, #%c[recordContext]]\n" \
                "ldr x3, [x1, #%c[topCallFrame]]\n str x3, [sp, #%c[recordTop]]\n ldr x3, [x1, #%c[topEntryFrame]]\n str x3, [sp, #%c[recordEntry]]\n" \
                "ldr w4, [x2, #%c[protoPadded]]\n add x3, x4, #5\n sub x9, sp, x3, lsl #3\n ldr x3, [x1, #%c[softLimit]]\n cmp x3, x9\n b.hi 9f\n mov sp, x9\n" \
                "ldp x3, x5, [x2]\n stp x3, x5, [sp, #16]\n ldp x3, x5, [x2, #16]\n stp x3, x5, [sp, #32]\n" \
                "ldr w8, [x2, #%c[protoArgc]]\n ldr x6, [x2, #%c[protoArgs]]\n add x7, sp, #40\n mov x5, #%c[undefined]\n" \
                "1: cmp w4, w8\n b.ls 2f\n sub w4, w4, #1\n str x5, [x7, x4, lsl #3]\n b 1b\n" \
                "2: subs w8, w8, #1\n b.eq 3f\n sub x3, x8, #1\n ldr x5, [x6, x3, lsl #3]\n str x5, [x7, x8, lsl #3]\n b 2b\n" \
                "3: mov x3, sp\n str x3, [x1, #%c[topCallFrame]]\n str x29, [x1, #%c[topEntryFrame]]\n" call \
                "4: sub x10, x29, #%c[record]\n ldr x1, [x10, #%c[recordVM]]\n ldr x11, [x10, #%c[recordTop]]\n str x11, [x1, #%c[topCallFrame]]\n" \
                "ldr x11, [x10, #%c[recordEntry]]\n str x11, [x1, #%c[topEntryFrame]]\n mov sp, x29\n ldp x29, x30, [sp], #16\n ret\n" \
                "9: mov x0, x1\n mov x1, x2\n bl " SYMBOL(llint_throw_stack_overflow_error) "\n mov x0, #%c[valueException]\n b 4b\n" ::CALL_NUMBERS); \
    }
#define CALL_JAVASCRIPT "add sp, sp, #16\n blr x0\n"
#define CALL_NATIVE \
    "mov x11, x0\n str x29, [sp]\n str xzr, [sp, #%c[codeBlock]]\n ldr x12, [sp, #%c[callee]]\n ldr w9, [x12, #%c[structureID]]\n" ADDRESS_OF("x10", structureIDBase) \
    "ldr x10, [x10]\n add x0, x10, x9\n ldr x0, [x0, #%c[realm]]\n ldr x1, [sp, #%c[thisArgument]]\n ldr w2, [sp, #%c[argc]]\n sub w2, w2, #1\n add x3, sp, #%c[arguments]\n blr x11\n"
ENTRY(llint_vm_entry_to_javascript, CALL_JAVASCRIPT)
ENTRY(llint_vm_entry_to_native, CALL_NATIVE)

PIECE(llint_handle_uncaught_exception)
{
    __asm__(VM_FROM_FRAME "ldr x29, [x10, #%c[topEntryFrame]]\n add x11, x29, #%c[saved]\n" ALL_CALLEE_SAVES("ldp", "x11")
            "str xzr, [x10, #%c[catchFrame]]\n sub x11, x29, #%c[record]\n ldr x9, [x11, #%c[recordTop]]\n str x9, [x10, #%c[topCallFrame]]\n"
            "ldr x9, [x11, #%c[recordEntry]]\n str x9, [x10, #%c[topEntryFrame]]\n mov x0, #%c[valueException]\n mov sp, x29\n ldp x29, x30, [sp], #16\n ret\n" ::NUMBERS);
}

HANDLER(llint_throw_from_slow_path_trampoline)
{
    __asm__(VM_FROM_FRAME "ldr x11, [x10, #%c[topEntryFrame]]\n add x11, x11, #%c[saved]\n" ALL_CALLEE_SAVES("stp", "x11")
            "mov x0, x29\n ldr w1, [x29, #%c[callSite]]\n bl " SYMBOL(llint_slow_path_handle_exception) "\n" VM_FROM_FRAME "ldr x9, [x10, #%c[catchMachinePC]]\n br x9\n" ::NUMBERS);
}

#define CATCH(size) \
    HANDLER(llint_op_catch_##size) \
    { \
        __asm__(VM_FROM_FRAME "ldr x11, [x10, #%c[topEntryFrame]]\n add x11, x11, #%c[saved]\n" ALL_CALLEE_SAVES("ldp", "x11") \
                "ldr x29, [x10, #%c[catchFrame]]\n str xzr, [x10, #%c[catchFrame]]\n ldr x1, [x10, #%c[catchPC]]\n" RESTORE_STACK_POINTER(0) \
                "ldr x10, [x29, #%c[codeBlock]]\n ldr x25, [x10, #%c[metadata]]\n ldr x26, [x10, #%c[instructions]]\n mov x27, #%c[numberTagTop]<<48\n add x28, x27, #3\n" RELOAD \
                "sub x1, x1, x26\n mov x0, x29\n b " SYMBOL(llint_catch_body_##size) "\n" ::NUMBERS); \
    }

HANDLER(llint_call_slow_path)
{
    __asm__("str x3, [sp, #-16]!\n add x1, x26, x1\n blr x2\n ldr x3, [sp], #16\n cmn x1, #1\n b.eq 1f\n"
            "sub x1, x0, x26\n add x1, x1, x3\n mov x0, x29\n" RELOAD NEXT_INSTRUCTION "1: b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

HANDLER(llint_call_slow_path_then)
{
    __asm__("str x3, [sp, #-16]!\n add x1, x26, x1\n blr x2\n ldr x3, [sp], #16\n cmn x1, #1\n b.eq 1f\n"
            "mov x2, x1\n sub x1, x0, x26\n mov x0, x29\n" RELOAD "br x3\n 1: b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

HANDLER(llint_call_varargs_frame)
{
    __asm__("stp x3, x4, [sp, #-16]!\n add x1, x26, x1\n blr x2\n ldp x3, x4, [sp]\n cmn x1, #1\n b.eq 1f\n"
            "sub sp, x1, #16\n str x4, [sp]\n ldr w1, [x29, #%c[callSite]]\n add x1, x26, x1\n mov x0, x29\n blr x3\n ldr x3, [sp], #16\n cmn x1, #1\n b.eq 1f\n"
            "mov sp, x1\n mov x2, x1\n ldr w1, [x29, #%c[callSite]]\n mov x0, x29\n" RELOAD "br x3\n 1: b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}

/// Behind the label nothing is right but x29, the four registers and x0: an exit comes here too.
#define RETURN_LOCATION(name, size) \
    HIDDEN(llint_op_##name##_return_location_##size) SYMBOL(llint_op_##name##_return_location_##size) ":\n" RESTORE_STACK_POINTER(0) \
    "mov x2, x0\n ldr w1, [x29, #%c[callSite]]\n mov x0, x29\n" RELOAD "b " SYMBOL(llint_after_##name##_##size) "\n"
#define CALL_TARGET "ldr x0, [x3, #%c[callee]]\n add sp, x3, #16\n blr x4\n"
#define STOP "brk #1\n"

#define TAIL_CALL(size) \
    HANDLER(llint_piece_tail_call_##size) \
    { \
        __asm__(RESTORE_CALLEE_SAVES "ldr w9, [x29, #%c[argc]]\n ldr x10, [x29, #%c[codeBlock]]\n ldr w10, [x10, #%c[parameters]]\n cmp w9, w10\n csel w9, w10, w9, lo\n" \
                "lsl x9, x9, #3\n add x9, x9, #55\n and x9, x9, #-16\n add x11, x29, x9\n ldr w10, [x3, #%c[argc]]\n lsl x10, x10, #3\n add x10, x10, #55\n and x10, x10, #-16\n sub x11, x11, x10\n" \
                "ldr x0, [x3, #%c[callee]]\n ldp x29, x30, [x29]\n" \
                "1: sub x10, x10, #16\n add x12, x3, x10\n ldp x13, x14, [x12]\n add x12, x11, x10\n stp x13, x14, [x12]\n cmp x10, #16\n b.ne 1b\n add sp, x11, #16\n br x4\n" ::NUMBERS); \
    }

HANDLER(llint_do_return)
{
    __asm__("mov x0, x2\n" RESTORE_CALLEE_SAVES "mov sp, x29\n ldp x29, x30, [sp], #16\n ret\n" ::NUMBERS);
}

/// Way 2, and with ARITY way 6. x9 is the bytes that the frame moves by.
#define PROLOGUE(name, osr, arity, skip) \
    PIECE(name) \
    { \
        __asm__("stp x29, x30, [sp, #-16]!\n mov x29, sp\n ldr x1, [x29, #%c[codeBlock]]\n ldr x9, [x1, #%c[unlinked]]\n mov w11, #%c[counter]\n ldr w10, [x9, x11]\n adds w10, w10, #5\n str w10, [x9, x11]\n b.mi 1f\n" \
                "mov x0, x29\n mov x1, #0\n bl " SYMBOL(osr) "\n cbz x0, 2f\n mov sp, x29\n ldp x29, x30, [sp], #16\n br x0\n" \
                "2: ldr x1, [x29, #%c[codeBlock]]\n 1: sub sp, sp, #32\n" SAVE_CALLEE_SAVES \
                "ldr w9, [x1, #%c[locals]]\n sub x2, x29, x9, lsl #3\n ldr x10, [x1, #%c[vm]]\n ldr x10, [x10, #%c[trapLimit]]\n cmp x10, x2\n b.ls 4f\n" \
                "mov x0, x29\n ldr x1, [x1, #%c[instructions]]\n bl " SYMBOL(llint_check_stack_and_vm_traps) "\n cbnz x1, 8f\n" \
                "ldr x1, [x29, #%c[codeBlock]]\n ldr w9, [x1, #%c[locals]]\n sub x2, x29, x9, lsl #3\n" \
                "4: mov x9, sp\n mov sp, x2\n 5: cmp x9, x2\n b.ls 6f\n stp xzr, xzr, [x9, #-16]!\n b 5b\n 6:\n" arity \
                "mov x0, x29\n mov x2, #" #skip "\n b " SYMBOL(llint_function_initialization) "\n" \
                "8:" RESTORE_CALLEE_SAVES "mov x29, x1\n b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS); \
    }
#define NO_ARITY ""
#define ARITY \
    "ldr w2, [x29, #%c[argc]]\n ldr w3, [x1, #%c[parameters]]\n cmp w2, w3\n b.hs 7f\n add w4, w3, #5\n and w4, w4, #1\n add w3, w3, w4\n sub w3, w3, w2\n" \
    "add w4, w3, #1\n and w4, w4, #0xfffffffe\n sub x9, sp, x4, lsl #3\n ldr x10, [x1, #%c[vm]]\n ldr x10, [x10, #%c[softLimit]]\n cmp x10, x9\n b.ls 31f\n" \
    "mov x0, x29\n ldr x1, [x1, #%c[instructions]]\n bl " SYMBOL(llint_slow_path_arityCheck) "\n cbnz w0, 8f\n mov w3, w1\n cbz w3, 7f\n" \
    "31: ldr w2, [x29, #%c[argc]]\n add w2, w2, #5\n mov x5, #%c[undefined]\n tbz w3, #0, 32f\n str x5, [x29, x2, lsl #3]\n add w2, w2, #1\n and w3, w3, #0xfffffffe\n cbz w3, 7f\n" \
    "32: lsl x9, x3, #3\n sub x10, x29, #32\n sub x11, x10, x9\n add w2, w2, #4\n sub x29, x29, x9\n mov x12, sp\n sub sp, x12, x9\n" \
    "33: ldr x4, [x10], #8\n str x4, [x11], #8\n subs w2, w2, #1\n b.ne 33b\n 34: str x5, [x11], #8\n subs w3, w3, #1\n b.ne 34b\n 7:\n"

PIECE(llint_normal_osr_exit_trampoline)
{
    __asm__("mov x1, x4\n mov x0, x29\n" RESTORE_STACK_POINTER(0) RELOAD NEXT_INSTRUCTION ::NUMBERS);
}

#define CHECKPOINT_EXIT(name, function) \
    PIECE(name) \
    { \
        __asm__(RESTORE_STACK_POINTER(0) "mov x1, x0\n mov x0, x29\n bl " SYMBOL(function) "\n ldr x10, [x29, #%c[codeBlock]]\n ldr x11, [x10, #%c[vm]]\n" \
                "ldr x11, [x11, #%c[exception]]\n cbnz x11, 1f\n cmp x0, #1\n b.ne 2f\n ldr x26, [x10, #%c[jitData]]\n 2: sub x4, x0, x26\n br x1\n" \
                "1: b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS); \
    }

HANDLER(llint_call_loop_osr)
{
    __asm__("str x3, [sp, #-16]!\n add x1, x26, x1\n blr x2\n ldr x3, [sp], #16\n cbz x0, 1f\n mov sp, x1\n ldr x26, [x29, #%c[codeBlock]]\n ldr x26, [x26, #%c[jitData]]\n br x0\n"
            "1: ldr w1, [x29, #%c[callSite]]\n add x1, x1, x3\n mov x0, x29\n" RELOAD NEXT_INSTRUCTION ::NUMBERS);
}

/// The calls below begin behind the call: the callee in x0, the CallLinkInfo in x2, the CodeBlock of the new frame at [sp]. Until they jump, both registers and x30 stay.
#define LINK_FOR(function) \
    "stp x29, x30, [sp, #-16]!\n mov x29, sp\n mov x0, x29\n mov x1, x2\n bl " SYMBOL(function) "\n cbnz x1, 71f\n ldp x29, x30, [sp], #16\n br x0\n" \
    "71: b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n"
/// Into x11, or to 70.
#define EXECUTABLE_OF_CALLEE \
    "mov x10, #%c[numberTagTop]<<48\n add x10, x10, #3\n tst x0, x10\n b.ne 70f\n ldrb w10, [x0, #%c[cellType]]\n cmp w10, #%c[functionType]\n b.ne 70f\n" UNTAG_EXECUTABLE("x0")
#define UNTAG_EXECUTABLE(callee) "ldr x11, [" callee ", #%c[executable]]\n tbz x11, #0, 72f\n ldur x11, [x11, #%c[rareExecutable]]\n 72:\n"
#define VIRTUAL(name, entry, code) \
    PIECE(name) \
    { \
        __asm__(EXECUTABLE_OF_CALLEE "ldr x9, [x11, #%c[" #entry "]]\n cbz x9, 70f\n mov x12, #0\n ldrb w10, [x11, #%c[cellType]]\n cmp w10, #%c[executableType]\n b.ne 1f\n" \
                "ldr x12, [x11, #%c[" #code "]]\n 1: str x12, [sp]\n br x9\n 70:\n" LINK_FOR(llint_virtual_call)::CALL_NUMBERS); \
    }
#define POLYMORPHIC(name, find, wanted) \
    PIECE(name) \
    { \
        __asm__(find "ldr x9, [x2, #%c[stub]]\n add x9, x9, #%c[slots]\n 1: ldr x12, [x9]\n cmp x12, " wanted "\n b.eq 2f\n cbz x12, 70f\n add x9, x9, #%c[slotSize]\n b 1b\n" \
                "2: ldr x12, [x9, #%c[slotCode]]\n str x12, [sp]\n ldr x9, [x9, #%c[slotTarget]]\n br x9\n 70:\n" LINK_FOR(llint_polymorphic_call)::CALL_NUMBERS); \
    }
#define CALLEE_ITSELF "x0"
#define CALLEE_EXECUTABLE "x11"

#define THIS_WITHOUT_SCOPE \
    "mov x9, #%c[numberTagTop]<<48\n add x9, x9, #3\n tst x1, x9\n b.ne 8f\n ldrb w9, [x1, #%c[cellType]]\n sub w9, w9, #%c[firstEnvironment]\n cmp w9, #%c[environments]\n b.hi 8f\n mov x1, #%c[undefined]\n 8:\n"
#define NATIVE(name, function, hide) \
    PIECE(name) \
    { \
        __asm__("stp x29, x30, [sp, #-16]!\n mov x29, sp\n str xzr, [x29, #%c[codeBlock]]\n ldr x12, [x29, #%c[callee]]\n" UNTAG_EXECUTABLE("x12") VM_FROM_FRAME "str x29, [x10, #%c[topCallFrame]]\n" \
                "ldr x0, [x12, #%c[scope]]\n ldr x1, [x29, #%c[thisArgument]]\n" hide \
                "ldr w2, [x29, #%c[argc]]\n sub w2, w2, #1\n add x3, x29, #%c[arguments]\n ldrb w9, [x11, #%c[reads]]\n cmp w2, w9\n b.hs 3f\n" \
                "add w13, w9, #1\n and w13, w13, #0xfffffffe\n sub x13, sp, x13, lsl #3\n ldr x12, [x10, #%c[softLimit]]\n cmp x13, x12\n b.lo 7f\n mov sp, x13\n" \
                "1: sub w9, w9, #1\n mov x12, #%c[undefined]\n cmp w9, w2\n b.hs 2f\n ldr x12, [x3, x9, lsl #3]\n 2: str x12, [x13, x9, lsl #3]\n cbnz w9, 1b\n mov x3, sp\n" \
                "3: ldr x9, [x11, #%c[" #function "]]\n blr x9\n mov sp, x29\n" VM_FROM_FRAME \
                "mov x9, #%c[numberTagTop]<<48\n add x9, x9, #3\n tst x0, x9\n b.ne 5f\n cmp x0, #%c[deleted]\n b.ls 5f\n" \
                "stp x0, x10, [sp, #-16]!\n mov x1, x0\n mov x0, x10\n bl " SYMBOL(Heap_unprotectCell) "\n ldp x0, x10, [sp], #16\n" \
                "5: ldr x9, [x10, #%c[exception]]\n cbnz x9, 4f\n ldp x29, x30, [sp], #16\n ret\n" \
                "7: mov x0, x10\n mov x1, xzr\n bl " SYMBOL(llint_throw_stack_overflow_error) "\n" VM_FROM_FRAME \
                "4: str x29, [x10, #%c[topCallFrame]]\n b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::CALL_NUMBERS, [deleted] "i"(ValueDeleted)); \
    }

PIECE(llint_get_host_call_return_value)
{
    __asm__("ldr x10, [sp, #%c[callee]-16]\n and x10, x10, #%c[blockMask]\n ldr x10, [x10, #%c[blockVM]]\n ldr x0, [x10, #%c[hostReturn]]\n ret\n" ::NUMBERS);
}

/// The return address is in x30 and nowhere else.
PIECE(llint_throw_during_call_trampoline)
{
    __asm__("b " SYMBOL(llint_throw_from_slow_path_trampoline) "\n" ::NUMBERS);
}
#endif

CATCH(narrow)
CATCH(wide16)
CATCH(wide32)
TAIL_CALL(narrow)
TAIL_CALL(wide16)
TAIL_CALL(wide32)
PROLOGUE(llint_program_prologue, llint_entry_osr, NO_ARITY, -1)
PROLOGUE(llint_module_program_prologue, llint_entry_osr, NO_ARITY, -1)
PROLOGUE(llint_eval_prologue, llint_entry_osr, NO_ARITY, -1)
PROLOGUE(llint_function_for_call_prologue, llint_entry_osr_function_for_call, NO_ARITY, 0)
PROLOGUE(llint_function_for_construct_prologue, llint_entry_osr_function_for_construct, NO_ARITY, 1)
PROLOGUE(llint_function_for_call_arity_check, llint_entry_osr_function_for_call_arityCheck, ARITY, 0)
PROLOGUE(llint_function_for_construct_arity_check, llint_entry_osr_function_for_construct_arityCheck, ARITY, 1)
CHECKPOINT_EXIT(llint_checkpoint_osr_exit_trampoline, llint_slow_path_checkpoint_osr_exit)
CHECKPOINT_EXIT(llint_checkpoint_osr_exit_from_inlined_call_trampoline, llint_slow_path_checkpoint_osr_exit_from_inlined_call)
CHECKPOINT_EXIT(llint_array_sort_comparator_return_trampoline, llint_slow_path_array_sort_comparator_return)
PIECE(llint_default_call_trampoline) { __asm__(LINK_FOR(llint_default_call)::NUMBERS); }
VIRTUAL(llint_virtual_call_trampoline, callEntry, callCode)
VIRTUAL(llint_virtual_construct_trampoline, constructEntry, constructCode)
VIRTUAL(llint_virtual_tail_call_trampoline, callEntry, callCode)
POLYMORPHIC(llint_polymorphic_normal_call_trampoline, "", CALLEE_ITSELF)
POLYMORPHIC(llint_polymorphic_closure_call_trampoline, EXECUTABLE_OF_CALLEE, CALLEE_EXECUTABLE)
NATIVE(llint_native_call_trampoline, function, THIS_WITHOUT_SCOPE)
NATIVE(llint_native_construct_trampoline, constructor, "")

#define CALL_IN_ONE_WIDTH(name, size) HANDLER(llint_piece_##name##_##size) { __asm__(CALL_TARGET RETURN_LOCATION(name, size)::NUMBERS); }
#define CALL(name) CALL_IN_ONE_WIDTH(name, narrow) CALL_IN_ONE_WIDTH(name, wide16) CALL_IN_ONE_WIDTH(name, wide32)
FOR_EACH_LLINT_CALL(CALL)
/// Nothing falls into these: an exit has made the frame, and the accessor comes back here.
#define ACCESSOR_IN_ONE_WIDTH(name, size) PIECE(llint_unreachable_##name##_##size) { __asm__(STOP RETURN_LOCATION(name, size)::NUMBERS); }
#define ACCESSOR(name) ACCESSOR_IN_ONE_WIDTH(name, narrow) ACCESSOR_IN_ONE_WIDTH(name, wide16) ACCESSOR_IN_ONE_WIDTH(name, wide32)
FOR_EACH_LLINT_ACCESSOR(ACCESSOR)
