/// Three instruction widths and two metadata layouts. Frames, code and tables are made by hand; the numbers of the frame are typed here and not taken from the interpreter.
/// Runs with and without a C library (arm64 in arm64_run.c). The operation `nop` is the probe: it looks at every register that the protocol names.
#define _GNU_SOURCE
#include "../../../jsc/llint/LowLevelInterpreter.h"
#include "executable.h"
#include "thunks.h"
#if defined(__x86_64__)
#include <stdlib.h>
#include <unistd.h>
static void say(const char *text) { (void)!write(1, text, __builtin_strlen(text)); }
#else
static long system3(long number, long a, long b, long c)
{
    register long x8 __asm__("x8") = number, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}
static void say(const char *text) { system3(64, 1, (long)text, (long)__builtin_strlen(text)); }
[[noreturn]] static void _Exit(int code) { system3(93, code, 0, 0); __builtin_trap(); }
void *memset(void *at, int byte, size_t n) { for (volatile char *p = at; n; n--) *p++ = (char)byte; return at; }
void *memcpy(void *to, const void *from, size_t n) { volatile char *p = to; for (const char *q = from; n; n--) *p++ = *q++; return to; }
size_t strlen(const char *s) { size_t n = 0; while (((const volatile char *)s)[n]) n++; return n; }
#endif
static void sayHex(uint64_t v) { char b[20] = "0x"; for (int i = 0; i < 16; i++) b[2 + i] = "0123456789abcdef"[v >> (60 - 4 * i) & 15]; b[18] = 0; say(b); }
static const char *caseName = "";
static int width;
static uint64_t checks, probes;
static void check(const char *what, uint64_t got, uint64_t wanted)
{
    checks++;
    if (got == wanted) return;
    say("FAIL "); say(caseName); say(width == 1 ? " narrow: " : width == 2 ? " wide16: " : " wide32: "); say(what); say(" is "); sayHex(got); say(", not "); sayHex(wanted); say("\n");
    _Exit(1);
}
#define INT(n) (UINT64_C(0xfffe000000000000) | (uint32_t)(n))
#define UNDEFINED UINT64_C(0xa)
#define POISON ((void *)(uintptr_t)UINT64_C(0x0badbeef0badbeef))

struct JSRuntime { VMFields fields; HeapBarrierState barrier; };
static struct JSRuntime vm;
typedef struct Code { CodeBlock block; UnlinkedCodeBlock unlinked; uint8_t bytes[1024]; uint32_t size; EncodedJSValue constants[16]; HandlerInfo handler; uint64_t table[1200]; ArgumentValueProfile profiles[16]; } Code;
typedef EncodedJSValue NativeTest(CallFrame *frame);
typedef struct Function { JSCallee callee; uintptr_t executable; Code *code; NativeTest *native; } Function;
static FunctionExecutable executables[16];
static NativeExecutable nativeExecutable;
static FunctionRareData rareData;
static int executableCount, linksAsked, trapsServed;
static const void *entryOverride, *returnOverride;
uintptr_t structureIDBase, startOfStructureHeap;
static _Alignas(16) Structure structure;
typedef struct Object { JSCell cell; Function *done, *value; uint64_t pad; } Object;
typedef struct Exception { JSCell cell; EncodedJSValue value; } Exception;
static _Alignas(16384) union { MarkedBlockHeader header; char bytes[16384]; } block;
static char *nextCell;
static Code codes[8];
static int codeCount;
static int lastSkippedFrames, osrAsked, stackAsked, arityAsked, thrown, checkpointExits, inlinedCheckpointExits;
static CallFrame *caughtIn;
static const CodeBlock *checkedCode;
static uint32_t checkedArgc;
static EncodedJSValue checkedThis;
static const EncodedJSValue *checkedArgs;
static int checkedHits;

static void (*onTrip)(void);
static int replaceAsked;
static uint8_t realOpcode, *realPlace;
static void put(Code *c, int64_t v, int bytes) { for (int i = 0; i < bytes; i++) c->bytes[c->size++] = (uint8_t)(v >> 8 * i); }
#define K(n) (0x40000000 + (n))
static uint32_t emit(Code *c, int op, int count, const int64_t *operands)
{
    uint32_t at = c->size;
    if (width != 1) put(c, width == 2 ? op_wide16 : op_wide32, 1);
    put(c, op, 1);
    for (int i = 0; i < count; i++) {
        int64_t v = operands[i];
        if (v >= K(0)) v = v - K(0) + (width == 1 ? 16 : width == 2 ? 64 : K(0));
        put(c, v, width);
    }
    return at;
}
#define EMIT(c, op, ...) emit(c, op, sizeof((int64_t[]){ __VA_ARGS__ }) / 8, (int64_t[]){ __VA_ARGS__ })
#define PROBE(c) emit(c, op_nop, 0, NULL)
#define LOCAL(n) (-1 - (n))
#define ARG(n) (5 + (n))
enum { Locals = 40, Frame = 40 };

static bool longTable;
static void *metadataOf(Code *c, int op, size_t size)
{
    uint16_t *table = (uint16_t *)&c->table[200];
    uint32_t offset = table[op] ? table[op] : ((uint32_t *)(void *)((char *)table + 104))[op];
    return (char *)table + ((offset + 7) & ~7u) + 0 * size;
}
static Code *newCode(int parameters)
{
    Code *c = &codes[codeCount++];
    __builtin_memset(c, 0, sizeof(*c));
    c->block.unlinkedCode = &c->unlinked, c->block.vm = &vm, c->block.instructionsRawPointer = c->bytes, c->block.constantRegisters = (JSValue *)c->constants;
    c->block.numCalleeLocals = Locals, c->block.numVars = 12, c->block.numParameters = (uint32_t)parameters, c->block.argumentValueProfiles = parameters <= 16 ? c->profiles : NULL, c->block.cell.cellState = 1;
    c->unlinked.llintExecuteCounter.counter = -1000000000, c->unlinked.scopeRegister = LOCAL(4);
    uint16_t *table = (uint16_t *)&c->table[200];
    c->block.metadata = table;
    static const uint8_t used[] = { op_call, op_tail_call, op_construct, op_iterator_next, op_call_varargs, op_call_ignore_result, op_get_by_id };
    for (unsigned i = 0; i < sizeof(used); i++) {
        uint32_t offset = 400 + 512 * i;
        if (longTable) ((uint32_t *)(void *)((char *)table + 104))[used[i]] = offset;
        else table[used[i]] = (uint16_t)offset;
    }
    check("records of the table", numberOfBytecodesWithMetadata, 50);
    return c;
}
static void *newCell(size_t size) { char *p = nextCell; nextCell += (size + 15) & ~15u; return p; }
static Function *newFunction(Code *code, NativeTest *native)
{
    Function *f = newCell(sizeof(Function));
    if (code) {
        FunctionExecutable *e = &executables[executableCount++];
        __builtin_memset(e, 0, sizeof(*e));
        e->cell.type = 12, e->codeBlockForCall = e->codeBlockForConstruct = &code->block;
        e->jitCodeForCallWithArityCheck = (const void *)llint_function_for_call_arity_check, e->jitCodeForConstructWithArityCheck = (const void *)llint_function_for_construct_arity_check;
        f->executable = (uintptr_t)e;
    }
    f->callee.object.cell.type = 37, f->callee.object.cell.structureID = (uint32_t)(uintptr_t)&structure;
    f->code = code, f->native = native, f->callee.scopeChain = (JSScope *)(uintptr_t)0x5c09e0;
    return f;
}
static void catchHere(Code *c, uint32_t start, uint32_t end)
{
    c->handler = (HandlerInfo){ .start = start, .end = end, .target = c->size };
    c->block.exceptionHandlers = &c->handler, c->block.exceptionHandlerCount = 1;
}
static void begin(const char *name)
{
    caseName = name, codeCount = 0, nextCell = block.bytes + ((sizeof(MarkedBlockHeader) + 15) & ~15u), block.header.vm = &vm;
    __builtin_memset(&vm, 0, sizeof(vm));
    executableCount = linksAsked = trapsServed = 0, entryOverride = returnOverride = NULL;
    structureIDBase = (uintptr_t)&structure & ~UINT64_C(0xffffffff), structure.realm = (JSGlobalObject *)(uintptr_t)0x4ea10;
    onTrip = NULL, lastSkippedFrames = replaceAsked = osrAsked = stackAsked = arityAsked = thrown = checkpointExits = inlinedCheckpointExits = 0;
    checkedCode = NULL, checkedArgs = NULL, checkedArgc = 0, checkedThis = 0, checkedHits = 0;
}

typedef struct Registers { uint64_t fixed[4], copies[4], cfr, PC, framePointer, stackPointer; } Registers;
void probe_check(const Registers *r);
void probe_check(const Registers *r)
{
    probes++;
    CallFrame *frame = (CallFrame *)(uintptr_t)r->cfr;
    check("frame pointer", r->framePointer, r->cfr);
    CodeBlock *code = frame->codeBlock;
    bool known = false;
    for (int i = 0; i < codeCount; i++) known |= code == &codes[i].block;
    check("CodeBlock of the frame", known, true);
#if defined(__x86_64__)
    check("stack pointer", r->stackPointer, r->cfr - Locals * 8 - 8);
#else
    check("stack pointer", r->stackPointer, r->cfr - Locals * 8);
    for (int i = 0; i < 4; i++) check("copy of a fixed register", r->copies[i], i == 3 ? UINT64_C(0xfffe000000000003) : r->fixed[i]);
#endif
    check("metadata table", r->fixed[0], (uintptr_t)code->metadata);
    check("PB", r->fixed[1], (uintptr_t)code->instructionsRawPointer);
    check("number tag", r->fixed[2], UINT64_C(0xfffe000000000000));
    check("mask of non-cells", r->fixed[3], UINT64_C(0xfffe000000000003));
    check("PC is in the code", r->PC < ((Code *)code)->size, true);
    check("the probe stands at PC", code->instructionsRawPointer[r->PC + (width != 1)], op_nop);
    check("frame is aligned", r->cfr & 15, 0);
    if (frame->callerFrame != (CallFrame *)vm.fields.topEntryFrame && frame->callerFrame->codeBlock) {
        CallFrame *caller = frame->callerFrame;
        const uint8_t *at = caller->codeBlock->instructionsRawPointer + caller->callSiteIndex;
        check("width of the calling instruction", width == 1 ? 1 : at[0] == op_wide16 ? 2 : at[0] == op_wide32 ? 4 : 0, (uint64_t)width);
        int op = at[width != 1];
#define PLACE(name) (width == 1 ? llint_op_##name##_return_location_narrow : width == 2 ? llint_op_##name##_return_location_wide16 : llint_op_##name##_return_location_wide32)
        const char *wanted = op == op_call ? PLACE(call) : op == op_iterator_next ? PLACE(iterator_next) : op == op_call_varargs ? PLACE(call_varargs) : op == op_construct ? PLACE(construct)
            : op == op_call_ignore_result ? PLACE(call_ignore_result) : op == op_get_by_id ? PLACE(get_by_id) : NULL;
        if (returnOverride) wanted = returnOverride;
        check("return address", (uintptr_t)frame->returnPC, (uintptr_t)wanted);
    }
    if (checkedCode && code == checkedCode) {
        checkedHits++;
        check("frame argumentCountIncludingThis", frame->argumentCountIncludingThis, checkedArgc);
        check("frame thisArgument", frame->thisArgument, checkedThis);
        uint32_t actual = checkedArgc - 1;
        uint32_t formals = code->numParameters - 1;
        uint32_t total = actual > formals ? actual : formals;
        for (uint32_t i = 0; i < total; i++) {
            EncodedJSValue expected = i < actual ? checkedArgs[i] : UNDEFINED;
            check("frame argument", frame->arguments[i], expected);
        }
    }
}
#if defined(__x86_64__)
#define PROBE_BODY(size) \
    __attribute__((naked)) void probe_##size(LLINT_PARAMS) \
    { \
        __asm__("pushq %rdi\n pushq %rsi\n subq $104, %rsp\n movq %r12, (%rsp)\n movq %r13, 8(%rsp)\n movq %r14, 16(%rsp)\n movq %r15, 24(%rsp)\n movq %rdi, 64(%rsp)\n movq %rsi, 72(%rsp)\n" \
                "movq %rbp, 80(%rsp)\n leaq 120(%rsp), %rax\n movq %rax, 88(%rsp)\n movq %rsp, %rdi\n call probe_check\n" \
                "movq 104(%rsp), %rsi\n movq 112(%rsp), %rdi\n addq $120, %rsp\n jmp probe_next_" #size "\n"); \
    }
#else
#define PROBE_BODY(size) \
    __attribute__((naked)) void probe_##size(LLINT_PARAMS) \
    { \
        __asm__("sub sp, sp, #112\n stp x5, x6, [sp]\n orr x9, x7, #3\n stp x7, x9, [sp, #16]\n stp x25, x26, [sp, #32]\n stp x27, x28, [sp, #48]\n stp x0, x1, [sp, #64]\n" \
                "add x9, sp, #112\n stp x29, x9, [sp, #80]\n mov x0, sp\n bl probe_check\n ldp x5, x6, [sp]\n ldr x7, [sp, #16]\n ldp x0, x1, [sp, #64]\n add sp, sp, #112\n b probe_next_" #size "\n"); \
    }
#endif
#define PROBE_NEXT(size, width) void probe_next_##size(LLINT_PARAMS); void probe_next_##size(LLINT_PARAMS) { PC += (width) == 1 ? 1 : 2; LLINT_NEXT_INSTRUCTION(); } PROBE_BODY(size)
PROBE_NEXT(narrow, 1) PROBE_NEXT(wide16, 2) PROBE_NEXT(wide32, 4)

const void *innerMetadata, *innerInstructions, *exitTo;
uint32_t innerAt;
const uint64_t exitResult = UINT64_C(0x123456789abcdef0);
/// An exit that merged code has left by: the frame of `inner` is built by hand below this one and the interpreter goes on in it, although nobody has called.
static Function *innerOfExit;
static uint32_t innerPC;
static const void *exitTarget;
static CallFrame *buildExit(CallFrame *outer, const uint8_t *pc, uint64_t *fixed);
CallFrame *build_exit(CallFrame *outer, uint64_t PC, uint64_t *fixed);
CallFrame *build_exit(CallFrame *outer, uint64_t PC, uint64_t *fixed) { return buildExit(outer, outer->codeBlock->instructionsRawPointer + PC, fixed); }
LLIntHandler op_exit;
#if defined(__x86_64__)
#define SPOIL "movq $-1, %rax\n movq %rax, %rcx\n movq %rax, %rdx\n movq %rax, %rsi\n movq %rax, %rdi\n movq %rax, %r9\n movq %rax, %r10\n movq %rax, %r11\n"
__attribute__((naked)) void op_exit(LLINT_PARAMS)
{
    __asm__("subq $1064, %rsp\n movq %r12, (%rsp)\n movq %r13, 8(%rsp)\n movq %r14, 16(%rsp)\n movq %r15, 24(%rsp)\n movq %rsp, %rdx\n call build_exit\n"
            "movq %rax, %rbp\n movq innerMetadata(%rip), %r12\n movq innerInstructions(%rip), %r13\n leaq -320(%rbp), %rsp\n movl innerAt(%rip), %r8d\n" SPOIL "movq exitResult(%rip), %rax\n jmp *exitTo(%rip)\n");
}
__attribute__((naked)) void llint_test_native(void)
{
    __asm__("pushq %rbp\n movq %rsp, %rbp\n movq $0, 16(%rbp)\n movq %rbp, %rdi\n call test_native_call\n movq %rax, %r8\n" SPOIL "testq %r8, %r8\n jz 1f\n movq %r8, %rax\n popq %rbp\n ret\n"
            "1: jmp llint_throw_from_slow_path_trampoline\n");
}
/// Every register that C or a compiled caller may keep over the call has a mark.
extern const void *entryPiece;
__attribute__((naked)) EncodedJSValue guarded_entry(const void *, VM *, const ProtoCallFrame *, uint64_t *)
{
    __asm__("pushq %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n pushq %rcx\n"
            "movq (%rcx), %rbx\n movq 8(%rcx), %r12\n movq 16(%rcx), %r13\n movq 24(%rcx), %r14\n movq 32(%rcx), %r15\n movq 40(%rcx), %rbp\n"
            "call *entryPiece(%rip)\n popq %rcx\n movq %rbx, (%rcx)\n movq %r12, 8(%rcx)\n movq %r13, 16(%rcx)\n movq %r14, 24(%rcx)\n movq %r15, 32(%rcx)\n movq %rbp, 40(%rcx)\n"
            "popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");
}
enum { Guards = 6 };
#else
#define SPOIL "mov x0, #-1\n mov x1, x0\n mov x2, x0\n mov x3, x0\n mov x5, x0\n mov x6, x0\n mov x7, x0\n mov x8, x0\n mov x9, x0\n mov x10, x0\n mov x11, x0\n mov x12, x0\n mov x13, x0\n mov x14, x0\n mov x15, x0\n mov x16, x0\n mov x17, x0\n"
__attribute__((naked)) void op_exit(LLINT_PARAMS)
{
    __asm__("sub sp, sp, #1056\n stp x25, x26, [sp]\n stp x27, x28, [sp, #16]\n mov x2, sp\n bl build_exit\n mov x29, x0\n adrp x9, innerMetadata\n ldr x25, [x9, :lo12:innerMetadata]\n"
            "adrp x9, innerInstructions\n ldr x26, [x9, :lo12:innerInstructions]\n sub sp, x29, #320\n adrp x9, innerAt\n ldr w4, [x9, :lo12:innerAt]\n adrp x9, exitTo\n ldr x18, [x9, :lo12:exitTo]\n" SPOIL
            "adrp x0, exitResult\n ldr x0, [x0, :lo12:exitResult]\n br x18\n");
}
__attribute__((naked)) void llint_test_native(void)
{
    __asm__("stp x29, x30, [sp, #-16]!\n mov x29, sp\n str xzr, [x29, #16]\n mov x0, x29\n bl test_native_call\n mov x4, x0\n" SPOIL "cbz x4, 1f\n mov x0, x4\n ldp x29, x30, [sp], #16\n ret\n"
            "1: b llint_throw_from_slow_path_trampoline\n");
}
#define PAIRS(op, base) op " x19, x20, [" base "]\n" op " x21, x22, [" base ", #16]\n" op " x23, x24, [" base ", #32]\n" op " x25, x26, [" base ", #48]\n" op " x27, x28, [" base ", #64]\n" \
    op " d8, d9, [" base ", #80]\n" op " d10, d11, [" base ", #96]\n" op " d12, d13, [" base ", #112]\n" op " d14, d15, [" base ", #128]\n"
__attribute__((naked)) EncodedJSValue guarded_entry(const void *, VM *, const ProtoCallFrame *, uint64_t *)
{
    __asm__("sub sp, sp, #176\n" PAIRS("stp", "sp") "stp x29, x30, [sp, #144]\n str x3, [sp, #160]\n" PAIRS("ldp", "x3") "ldr x29, [x3, #144]\n adrp x16, entryPiece\n ldr x16, [x16, :lo12:entryPiece]\n blr x16\n"
            "ldr x3, [sp, #160]\n" PAIRS("stp", "x3") "str x29, [x3, #144]\n" PAIRS("ldp", "sp") "ldp x29, x30, [sp, #144]\n add sp, sp, #176\n ret\n");
}
enum { Guards = 19 };
#endif

const void *entryPiece = (const void *)llint_vm_entry_to_javascript;
#define GUARD_MARK(i) (UINT64_C(0x5a00000000000000) | (((uint64_t)(i) + 1) << 32) | (101 + (uint64_t)(i)))
/// Entry from C, as each function of C in this test does it.
static __attribute__((noinline)) EncodedJSValue enterCount(Function *f, int argc, const EncodedJSValue *argv)
{
    Code *c = f->code;
    uint32_t padded = c && c->block.numParameters > (uint32_t)argc + 1 ? c->block.numParameters : (uint32_t)argc + 1;
    ProtoCallFrame proto = { .codeBlock = c ? &c->block : (CodeBlock *)POISON, .callee = (uintptr_t)f, .argumentCountIncludingThis = (uint32_t)argc + 1, .thisArgument = INT(77), .paddedArgCount = padded | 1, .args = argv };
    CallFrame *top = vm.fields.topCallFrame;
    struct EntryFrame *entry = vm.fields.topEntryFrame;
    uint64_t marks[Guards];
    for (int i = 0; i < Guards; i++) marks[i] = GUARD_MARK(i);
    EncodedJSValue result = guarded_entry(entryOverride ? entryOverride : (const void *)llint_function_for_call_arity_check, &vm, &proto, marks);
    for (int i = 0; i < Guards; i++) check("a callee-save register of the caller", marks[i], GUARD_MARK(i));
    check("topCallFrame behind an entry", (uintptr_t)vm.fields.topCallFrame, (uintptr_t)top);
    check("topEntryFrame behind an entry", (uintptr_t)vm.fields.topEntryFrame, (uintptr_t)entry);
    if (entryPiece != (const void *)llint_vm_entry_to_native) check("the result tells of an exception", result == ValueException, vm.fields.exception != NULL);
    return result;
}
#define ENTER(f, ...) enterCount(f, sizeof((EncodedJSValue[]){ __VA_ARGS__ }) / 8, (EncodedJSValue[]){ __VA_ARGS__ })

static void throwValue(EncodedJSValue v) { Exception *e = newCell(sizeof(Exception)); e->value = v; vm.fields.exception = &e->cell; thrown++; }
static int64_t operand(const uint8_t *pc, int index)
{
    int64_t v = 0;
    const uint8_t *at = pc + (width == 1 ? 1 : 2) + width * index;
    for (int i = 0; i < width; i++) v |= (int64_t)at[i] << 8 * i;
    return (int64_t)((uint64_t)v << (64 - 8 * width)) >> (64 - 8 * width);
}
#define SLOW(name) UGPRPair name(CallFrame *frame, const uint8_t *pc)
#define TOP(frame) (check("frame pointer inside of a slow function", (uintptr_t)__builtin_frame_address(1), (uintptr_t)(frame)), vm.fields.topCallFrame = (frame))
static UGPRPair leave(const uint8_t *pc, uint64_t second) { vm.fields.topCallFrame = POISON; return (UGPRPair){ (uintptr_t)pc, vm.fields.exception ? UINT64_MAX : second }; }
static inline __attribute__((always_inline)) UGPRPair callAccessor(CallFrame *frame, const uint8_t *pc, Function *accessor, int dst)
{
    TOP(frame);
    frame->callSiteIndex = (uint32_t)(pc - frame->codeBlock->instructionsRawPointer);
    EncodedJSValue v = ENTER(accessor, INT(5));
    if (!vm.fields.exception) CallFrame_r(frame, (int32_t)operand(pc, dst))[0] = v;
    return leave(pc, 0);
}
SLOW(test_get_by_id); SLOW(test_get_done); SLOW(test_get_value); SLOW(test_throw); SLOW(test_size_varargs); SLOW(test_fill_varargs);
SLOW(test_get_by_id) { return callAccessor(frame, pc, ((Object *)(uintptr_t)*CallFrame_r(frame, (int32_t)operand(pc, 1)))->value, 0); }
SLOW(test_get_done) { return callAccessor(frame, pc, ((Object *)(uintptr_t)*CallFrame_r(frame, (int32_t)operand(pc, 1)))->done, 0); }
SLOW(test_get_value) { return callAccessor(frame, pc, ((Object *)(uintptr_t)*CallFrame_r(frame, (int32_t)operand(pc, 1)))->value, 1); }
SLOW(test_throw) { TOP(frame); frame->callSiteIndex = (uint32_t)(pc - frame->codeBlock->instructionsRawPointer); throwValue(*CallFrame_r(frame, (int32_t)operand(pc, 0))); return leave(pc, 0); }
enum { Spread = 5 };
SLOW(test_size_varargs) { TOP(frame); return leave(pc, (uintptr_t)frame - (Locals + 5 + 1 + Spread + 1) / 2 * 2 * 8 - 16); }
SLOW(test_fill_varargs)
{
    TOP(frame);
    CallFrame *n = (CallFrame *)((uintptr_t)frame - (Locals + 5 + 1 + Spread + 1) / 2 * 2 * 8 - 16);
    check("the stack pointer lies below the new frame", (uintptr_t)__builtin_frame_address(0) < (uintptr_t)n, true);
    n->argumentCountIncludingThis = 1 + Spread, n->thisArgument = INT(9);
    for (int i = 0; i < Spread; i++) n->arguments[i] = INT(100 + i);
    return leave(pc, (uintptr_t)n);
}
#define STOPS(name) SLOW(name) { (void)frame, (void)pc; say("met " #name "\n"); _Exit(1); }
STOPS(llint_slow_path_out_of_line_jump_target)
/// Asked twice: once there is no code, once there is, and it is the prologue itself, which has to find the frame as it was.
static inline __attribute__((always_inline)) UGPRPair osr(CallFrame *frame, const void *entry)
{
    TOP(frame);
    if (onTrip) onTrip();
    frame->codeBlock->unlinkedCode->llintExecuteCounter.counter = osrAsked++ ? -1000000 : -5;
    vm.fields.topCallFrame = POISON;
    return (UGPRPair){ osrAsked == 2 ? (uintptr_t)entry : 0, 0 };
}
SLOW(llint_entry_osr) { (void)pc; return osr(frame, entryOverride); }
SLOW(llint_entry_osr_function_for_construct) { (void)pc; return osr(frame, (const void *)llint_function_for_construct_prologue); }
SLOW(llint_entry_osr_function_for_construct_arityCheck) { (void)pc; return osr(frame, (const void *)llint_function_for_construct_arity_check); }
/// Code of Baseline for a loop: it looks at its registers and goes back into the interpreter behind the loop_hint.
void loop_target(void);
static uint64_t loopData[2];
uint64_t loop_check(const uint64_t *r);
uint64_t loop_check(const uint64_t *r)
{
    CallFrame *frame = (CallFrame *)(uintptr_t)r[4];
    check("metadata in the loop", r[0], (uintptr_t)frame->codeBlock->metadata), check("data of Baseline in the loop", r[1], (uintptr_t)loopData);
    check("number tag in the loop", r[2], UINT64_C(0xfffe000000000000)), check("mask in the loop", r[3], UINT64_C(0xfffe000000000003));
    check("stack pointer in the loop", r[5], r[4] - Locals * 8);
    osrAsked += 100, innerInstructions = frame->codeBlock->instructionsRawPointer;
    return frame->callSiteIndex + (width == 1 ? 1 : 2);
}
#if defined(__x86_64__)
__attribute__((naked)) void loop_target(void)
{
    __asm__("movq %rsp, %rax\n subq $48, %rsp\n movq %r12, (%rsp)\n movq %r13, 8(%rsp)\n movq %r14, 16(%rsp)\n movq %r15, 24(%rsp)\n movq %rbp, 32(%rsp)\n movq %rax, 40(%rsp)\n movq %rsp, %rdi\n"
            "call loop_check\n movq %rax, %r8\n movq innerInstructions(%rip), %r13\n jmp llint_normal_osr_exit_trampoline\n");
}
#else
__attribute__((naked)) void loop_target(void)
{
    __asm__("mov x9, sp\n sub sp, sp, #48\n stp x25, x26, [sp]\n stp x27, x28, [sp, #16]\n stp x29, x9, [sp, #32]\n mov x0, sp\n bl loop_check\n mov x4, x0\n"
            "adrp x9, innerInstructions\n ldr x26, [x9, :lo12:innerInstructions]\n b llint_normal_osr_exit_trampoline\n");
}
#endif
SLOW(llint_loop_osr)
{
    TOP(frame);
    check("the loop is where PC says", pc[width != 1], op_loop_hint), check("callSiteIndex of the loop", frame->callSiteIndex, (uint64_t)(pc - frame->codeBlock->instructionsRawPointer));
    frame->codeBlock->unlinkedCode->llintExecuteCounter.counter = -1;
    bool code = osrAsked++;
    vm.fields.topCallFrame = POISON;
    return code ? (UGPRPair){ (uintptr_t)loop_target, (uintptr_t)frame - Locals * 8 } : (UGPRPair){ 0, 0 };
}
UGPRPair llint_slow_path_array_sort_comparator_return(CallFrame *frame, EncodedJSValue unused)
{
    (void)unused;
    TOP(frame);
    returnOverride = NULL, vm.fields.topCallFrame = POISON;
    return (UGPRPair){ (uintptr_t)frame->codeBlock->instructionsRawPointer + frame->callSiteIndex, (uintptr_t)llint_normal_osr_exit_trampoline };
}
SLOW(llint_entry_osr_function_for_call) { (void)pc; return osr(frame, (const void *)llint_function_for_call_prologue); }
SLOW(llint_entry_osr_function_for_call_arityCheck) { (void)pc; return osr(frame, (const void *)llint_function_for_call_arity_check); }
SLOW(llint_replace) { TOP(frame); if (onTrip) onTrip(); replaceAsked++; frame->codeBlock->unlinkedCode->llintExecuteCounter.counter = -1000000; return leave(pc, 0); }
SLOW(llint_slow_path_enter) { TOP(frame); CallFrame_r(frame, LOCAL(4))[0] = 0x5c09e0; return leave(pc, 0); }
SLOW(llint_slow_path_handle_traps) { TOP(frame); vm.fields.trapBits = 0; stackAsked += 1000; trapsServed++; return leave(pc, 0); }
static CallFrame *frameThatThrows(CallFrame *frame)
{
    if (frame->callerFrame != (CallFrame *)vm.fields.topEntryFrame) return frame->callerFrame;
    frame->callSiteIndex = UINT32_MAX;
    return frame;
}
UGPRPair llint_check_stack_and_vm_traps(CallFrame *frame, const uint8_t *pc, void *newStackPointer)
{
    TOP(frame);
    stackAsked++;
    vm.fields.trapAwareSoftStackLimit = vm.fields.softStackLimit;
    if (newStackPointer >= vm.fields.softStackLimit) return leave(pc, 0);
    throwValue(INT(404));
    vm.fields.topCallFrame = POISON;
    return (UGPRPair){ 0, (uintptr_t)frameThatThrows(frame) };
}
UGPRPair llint_slow_path_arityCheck(CallFrame *frame, const uint8_t *pc)
{
    (void)pc;
    TOP(frame);
    arityAsked++;
    throwValue(INT(405));
    vm.fields.topCallFrame = POISON;
    return (UGPRPair){ 1, (uintptr_t)frameThatThrows(frame) };
}
void llint_throw_stack_overflow_error(VM *v, const ProtoCallFrame *p) { (void)v, (void)p; throwValue(INT(406)); }
/// genericUnwind, cut down to what the protocol needs.
UGPRPair llint_slow_path_handle_exception(CallFrame *frame, const uint8_t *pc)
{
    (void)pc;
    TOP(frame);
    char *entry = (char *)vm.fields.topEntryFrame;
#if defined(__x86_64__)
    uint64_t *buffer = (uint64_t *)(void *)(entry - 80 + 32) + 1;
#else
    uint64_t *buffer = (uint64_t *)(void *)(entry - 176 + 32) + 6;
#endif
    check("an exception is on its way", vm.fields.exception != NULL, true);
    for (CallFrame *f = frame; (char *)f != entry; f = f->callerFrame) {
        if (!f->codeBlock) continue;
        for (uint32_t i = 0; i < f->codeBlock->exceptionHandlerCount; i++) {
            HandlerInfo *h = &f->codeBlock->exceptionHandlers[i];
            if (f->callSiteIndex < h->start || f->callSiteIndex >= h->end) continue;
            caughtIn = vm.fields.callFrameForCatch = f;
            vm.fields.targetInterpreterPCForThrow = f->codeBlock->instructionsRawPointer + h->target;
            vm.fields.targetMachinePCForThrow = width == 1 ? (void *)llint_op_catch_narrow : width == 2 ? (void *)llint_op_catch_wide16 : (void *)llint_op_catch_wide32;
            vm.fields.topCallFrame = POISON;
            return (UGPRPair){ 0, 0 };
        }
        for (int i = 0; i < 4; i++) buffer[i] = ((uint64_t *)(void *)f)[-4 + i];
        lastSkippedFrames++;
    }
    vm.fields.callFrameForCatch = NULL;
    vm.fields.targetMachinePCForThrow = (void *)llint_handle_uncaught_exception;
    vm.fields.topCallFrame = POISON;
    return (UGPRPair){ 0, 0 };
}
SLOW(llint_slow_path_retrieve_and_clear_exception_if_catchable)
{
    TOP(frame);
    check("callFrameForCatch is empty", (uintptr_t)vm.fields.callFrameForCatch, 0);
    check("the frame of the catch", (uintptr_t)frame, (uintptr_t)caughtIn);
    JSCell *e = vm.fields.exception;
    vm.fields.exception = NULL;
    return leave(pc, (uintptr_t)e);
}
SLOW(llint_slow_path_profile_catch) { TOP(frame); return leave(pc, 0); }
static inline __attribute__((always_inline)) UGPRPair finishCheckpoint(CallFrame *frame)
{
    TOP(frame);
    if (innerPC == UINT32_MAX) throwValue(INT(33));
    vm.fields.topCallFrame = POISON;
    return (UGPRPair){ (uintptr_t)frame->codeBlock->instructionsRawPointer + innerPC, (uintptr_t)llint_normal_osr_exit_trampoline };
}
UGPRPair llint_slow_path_checkpoint_osr_exit(CallFrame *frame, EncodedJSValue unused) { (void)unused; checkpointExits++; return finishCheckpoint(frame); }
UGPRPair llint_slow_path_checkpoint_osr_exit_from_inlined_call(CallFrame *frame, EncodedJSValue result)
{
    inlinedCheckpointExits++;
    check("the result of the merged call", result, exitResult);
    return finishCheckpoint(frame);
}
UGPRPair llint_default_call(CallFrame *calleeFrame, CallLinkInfo *info)
{
    check("frame pointer inside of a link", (uintptr_t)__builtin_frame_address(1), (uintptr_t)calleeFrame);
    Function *f = (Function *)(uintptr_t)calleeFrame->callee;
    if (f->native) return (UGPRPair){ (uintptr_t)llint_test_native, 0 };
    calleeFrame->codeBlock = &f->code->block;
    bool enough = calleeFrame->argumentCountIncludingThis >= f->code->block.numParameters;
    bool construct = CallLinkInfo_specializationKindFor((CallType)info->callType) == CodeForConstruct;
    const void *target = construct
        ? (enough ? (const void *)llint_function_for_construct_prologue : (const void *)llint_function_for_construct_arity_check)
        : (enough ? (const void *)llint_function_for_call_prologue : (const void *)llint_function_for_call_arity_check);
    if (info->hasSeenShouldRepatch) info->callee = (uintptr_t)f, info->codeBlock = &f->code->block, info->monomorphicCallDestination = target, info->mode = CallLinkInfo_Monomorphic;
    info->hasSeenShouldRepatch = true;
    return (UGPRPair){ (uintptr_t)target, 0 };
}
static bool hostAnswers;
static inline __attribute__((always_inline)) UGPRPair findOrThrow(CallFrame *calleeFrame, CallLinkInfo *info)
{
    check("frame pointer inside of a link", (uintptr_t)__builtin_frame_address(1), (uintptr_t)calleeFrame);
    linksAsked++;
    Function *f = (Function *)(uintptr_t)calleeFrame->callee;
    if (hostAnswers && !(calleeFrame->callee & UINT64_C(0xfffe000000000003)) && f->callee.object.cell.type == 35) {
        vm.fields.encodedHostCallReturnValue = INT(900 + calleeFrame->argumentCountIncludingThis);
        calleeFrame->codeBlock = NULL;
        return (UGPRPair){ (uintptr_t)llint_get_host_call_return_value, 0 };
    }
    if ((calleeFrame->callee & UINT64_C(0xfffe000000000003)) || f->callee.object.cell.type != 37) {
        calleeFrame->callee = (uintptr_t)block.bytes + 8192, calleeFrame->codeBlock = NULL;
        throwValue(INT(88));
        return (UGPRPair){ 0, 1 };
    }
    bool construct = CallLinkInfo_specializationKindFor((CallType)info->callType) == CodeForConstruct;
    calleeFrame->codeBlock = &f->code->block;
    return (UGPRPair){ (uintptr_t)(construct ? llint_function_for_construct_arity_check : llint_function_for_call_arity_check), 0 };
}
UGPRPair llint_virtual_call(CallFrame *calleeFrame, CallLinkInfo *info) { check("the link", info->mode, CallLinkInfo_Virtual); return findOrThrow(calleeFrame, info); }
UGPRPair llint_polymorphic_call(CallFrame *calleeFrame, CallLinkInfo *info) { check("the link", info->mode, CallLinkInfo_Polymorphic); return findOrThrow(calleeFrame, info); }
const void *LLInt_defaultCallThunk = (const void *)llint_default_call_trampoline;
EncodedJSValue test_native_call(CallFrame *frame);
EncodedJSValue test_native_call(CallFrame *frame)
{
    vm.fields.topCallFrame = frame;
    EncodedJSValue v = ((Function *)(uintptr_t)frame->callee)->native(frame);
    vm.fields.topCallFrame = POISON;
    return vm.fields.exception ? 0 : v;
}
static CallFrame *buildExit(CallFrame *outer, const uint8_t *pc, uint64_t *fixed)
{
    Code *inner = innerOfExit->code;
    *realPlace = realOpcode;
    CallFrame *f = (CallFrame *)((EncodedJSValue *)(void *)outer - Frame);
    outer->callSiteIndex = (uint32_t)(pc - outer->codeBlock->instructionsRawPointer);
    f->callerFrame = outer, f->codeBlock = &inner->block, f->callee = (uintptr_t)innerOfExit, f->argumentCountIncludingThis = 2, f->thisArgument = INT(1), f->arguments[0] = INT(41);
    f->returnPC = (void *)(uintptr_t)(returnOverride ? returnOverride : pc[width != 1] == op_iterator_next ? PLACE(iterator_next) : pc[width != 1] == op_get_by_id ? PLACE(get_by_id) : PLACE(call));
    for (int i = 0; i < 4; i++) ((uint64_t *)(void *)f)[-4 + i] = fixed[i];
    for (int i = 4; i < Locals; i++) ((uint64_t *)(void *)f)[-1 - i] = INT(1000 + i);
    innerMetadata = inner->block.metadata, innerInstructions = inner->bytes, innerAt = innerPC, exitTo = exitTarget;
    return f;
}

static void stop(LLINT_PARAMS) { LLINT_UNUSED(); __builtin_trap(); }
#define HAS(OP) OP(mov) OP(add) OP(jmp) OP(throw) OP(get_by_id) OP(iterator_next) OP(call_varargs) OP(enter) OP(ret) OP(catch) OP(call) OP(call_ignore_result) OP(construct) OP(tail_call) OP(check_traps) OP(loop_hint)
#define DECLARE(name) LLIntHandler llint_op_##name##_narrow, llint_op_##name##_wide16, llint_op_##name##_wide32;
HAS(DECLARE)
LLIntHandler llint_op_wide16_narrow, llint_op_wide32_narrow;
#define NARROW(name) [op_##name] = llint_op_##name##_narrow,
#define WIDE16(name) [op_##name] = llint_op_##name##_wide16,
#define WIDE32(name) [op_##name] = llint_op_##name##_wide32,
#pragma clang diagnostic ignored "-Winitializer-overrides"
LLIntHandler *const LLInt_opcodeMap[3][256] = {
    { [0 ... 255] = stop, HAS(NARROW)[op_wide16] = llint_op_wide16_narrow, [op_wide32] = llint_op_wide32_narrow, [op_nop] = probe_narrow, [op_unreachable] = op_exit },
    { [0 ... 255] = stop, HAS(WIDE16)[op_nop] = probe_wide16, [op_unreachable] = op_exit },
    { [0 ... 255] = stop, HAS(WIDE32)[op_nop] = probe_wide32, [op_unreachable] = op_exit },
};

static EncodedJSValue nativeSum(CallFrame *f) { return INT(f->arguments[0] + f->arguments[1]); }
static EncodedJSValue nativeThrows(CallFrame *f) { throwValue(f->arguments[0]); return 0; }
static Function *entered;
static EncodedJSValue nativeEnters(CallFrame *f) { return ENTER(entered, f->arguments[0]); }

/// function (a, b) { return a + b }, with a probe at both ends.
static Function *adder(int probesInside)
{
    Code *c = newCode(3);
    emit(c, op_enter, 0, NULL);
    if (probesInside) PROBE(c);
    EMIT(c, op_add, LOCAL(6), ARG(1), ARG(2), 0, 0);
    if (probesInside) PROBE(c);
    EMIT(c, op_ret, LOCAL(6));
    return newFunction(c, NULL);
}
static Function *thrower(int value)
{
    Code *c = newCode(1);
    c->constants[0] = INT(value);
    emit(c, op_enter, 0, NULL);
    EMIT(c, op_mov, LOCAL(6), K(0));
    PROBE(c);
    EMIT(c, op_throw, LOCAL(6));
    return newFunction(c, NULL);
}
/// Puts argument values from constants 1.. into the frame at 40 and calls constant 0.
static uint32_t emitCall(Code *c, int op, int argc)
{
    CallLinkInfo *info = metadataOf(c, op, 0);
    EMIT(c, op_mov, -Frame + 5, K(1));
    for (int i = 0; i < argc; i++) EMIT(c, op_mov, -Frame + 6 + i, K(2 + i));
    if (op == op_construct) {
        info->callType = CallType_Construct;
        return EMIT(c, op, LOCAL(7), K(0), argc + 1, Frame, 1, 0);
    }
    if (op == op_call_ignore_result) {
        info->callType = CallType_Call;
        return EMIT(c, op, K(0), argc + 1, Frame, 0);
    }
    if (op == op_tail_call) {
        info->callType = CallType_TailCall;
        return EMIT(c, op, LOCAL(7), K(0), argc + 1, Frame, 0);
    }
    info->callType = CallType_Call;
    return EMIT(c, op, LOCAL(7), K(0), argc + 1, Frame, 1, 0);
}
static Function *caller(Function *callee, int op, int argc, Code **codeOut)
{
    Code *c = newCode(1);
    c->constants[0] = (uintptr_t)callee;
    for (int i = 1; i < 12; i++) c->constants[i] = INT(10 * i);
    c->constants[12] = INT(999);
    emit(c, op_enter, 0, NULL);
    EMIT(c, op_mov, LOCAL(7), K(12));
    PROBE(c);
    emitCall(c, op, argc);
    PROBE(c);
    EMIT(c, op_ret, LOCAL(7));
    if (codeOut) *codeOut = c;
    return newFunction(c, NULL);
}

static void ordinaryCalls(void)
{
    begin("call");
    Code *c;
    Function *f = caller(adder(1), op_call, 2, &c);
    for (int i = 0; i < 4; i++) check("result", ENTER(f, INT(1)), INT(50));
    check("value profile of the call", c->table[200 - 2 - 2], INT(50));
    check("profile of an argument", codes[0].profiles[1].buckets[0], INT(20));
    CallLinkInfo *info = metadataOf(c, op_call, 0);
    check("the place is linked", info->callee, c->constants[0]);
    begin("construct");
    Function *ctor = adder(1);
    f = caller(ctor, op_construct, 2, &c);
    for (int i = 0; i < 3; i++) check("result", ENTER(f, INT(1)), INT(50));
    check("construct leaves this unprofiled", ctor->code->profiles[0].buckets[0], 0);
    check("construct profiles first argument", ctor->code->profiles[1].buckets[0], INT(20));
    check("construct profiles second argument", ctor->code->profiles[2].buckets[0], INT(30));
    info = metadataOf(c, op_construct, 0);
    check("construct link target", (uintptr_t)info->monomorphicCallDestination, (uintptr_t)llint_function_for_construct_prologue);
    begin("call_ignore_result");
    f = caller(adder(1), op_call_ignore_result, 2, NULL);
    for (int i = 0; i < 3; i++) {
        uint64_t before = probes;
        check("result", ENTER(f, INT(1)), INT(999));
        check("callee ran", probes - before, 4);
    }
    begin("a callee in C that spoils all it may");
    f = caller(newFunction(NULL, nativeSum), op_call, 2, NULL);
    for (int i = 0; i < 3; i++) check("result", ENTER(f, INT(1)), INT(50));
}
static void missingArguments(void)
{
    static const EncodedJSValue expectedArgs[8] = { INT(20), INT(30), INT(40), INT(50), INT(60), INT(70), INT(80), INT(90) };
    for (int parameters = 1; parameters <= 8; parameters++)
        for (int argc = 0; argc <= 8; argc++) {
            begin("missing arguments");
            Code *c = newCode(parameters);
            emit(c, op_enter, 0, NULL);
            PROBE(c);
            for (int i = 1; i < parameters; i++) EMIT(c, op_mov, LOCAL(5 + i), ARG(i));
            EMIT(c, op_ret, parameters > 1 ? ARG(parameters - 1) : ARG(0));
            Function *f = caller(newFunction(c, NULL), op_call, argc, NULL);
            checkedCode = &c->block, checkedArgc = (uint32_t)(argc + 1), checkedThis = INT(10), checkedArgs = expectedArgs;
            EncodedJSValue wanted = parameters == 1 ? INT(10) : parameters - 1 <= argc ? INT(10 * parameters) : UNDEFINED;
            for (int i = 0; i < 3; i++) {
                int beforeHits = checkedHits;
                __builtin_memset(c->profiles, 0, sizeof(c->profiles));
                check("the last argument", ENTER(f, INT(1)), wanted);
                check("callee probe ran", (uint64_t)(checkedHits - beforeHits), 1);
                check("profiled this", c->profiles[0].buckets[0], INT(10));
                for (int p = 1; p < parameters; p++) {
                    EncodedJSValue expected = p <= argc ? INT(10 * (p + 1)) : UNDEFINED;
                    check("profiled formal argument", c->profiles[p].buckets[0], expected);
                }
            }
        }
}
static void accessors(void)
{
    begin("C, script, accessor in C, script");
    Function *inner = adder(1);
    Object *o = newCell(sizeof(Object)), *outerObject = newCell(sizeof(Object));
    o->value = inner;
    Code *c = newCode(1);
    c->constants[0] = (uintptr_t)o, c->constants[1] = INT(7);
    emit(c, op_enter, 0, NULL);
    EMIT(c, op_mov, LOCAL(6), K(0));
    PROBE(c);
    EMIT(c, op_get_by_id, LOCAL(7), LOCAL(6), 0, 1, 0);
    PROBE(c);
    EMIT(c, op_add, LOCAL(7), LOCAL(7), K(1), 0, 0);
    EMIT(c, op_ret, LOCAL(7));
    outerObject->value = newFunction(c, NULL);
    Code *d = newCode(1);
    d->constants[0] = (uintptr_t)outerObject;
    emit(d, op_enter, 0, NULL);
    EMIT(d, op_mov, LOCAL(6), K(0));
    EMIT(d, op_get_by_id, LOCAL(7), LOCAL(6), 0, 1, 0);
    PROBE(d);
    EMIT(d, op_ret, LOCAL(7));
    check("result", ENTER(newFunction(d, NULL), INT(1)), INT(5 + 10 + 7));
}
/// `where` 0: nobody throws; 1: next(); 2: `done`; 3: `value`.
static void steps(int where, bool caught)
{
    static const char *const names[] = { "iterator_next", "iterator_next, next() throws", "iterator_next, step 2 throws", "iterator_next, step 3 throws" };
    begin(names[where]);
    Object *result = newCell(sizeof(Object));
    result->done = where == 2 ? thrower(12) : adder(1), result->value = where == 3 ? thrower(13) : adder(1);
    Code *next = newCode(1);
    next->constants[0] = (uintptr_t)result;
    emit(next, op_enter, 0, NULL);
    PROBE(next);
    EMIT(next, op_ret, K(0));
    Function *nextFunction = where == 1 ? thrower(11) : newFunction(next, NULL);
    Code *c = newCode(1);
    c->constants[0] = (uintptr_t)nextFunction, c->constants[1] = INT(1);
    emit(c, op_enter, 0, NULL);
    EMIT(c, op_mov, LOCAL(8), K(0));
    uint32_t start = EMIT(c, op_iterator_next, LOCAL(6), LOCAL(7), LOCAL(9), LOCAL(8), LOCAL(10), Frame, 1, 2, 3, 0), end = c->size;
    PROBE(c);
    EMIT(c, op_add, LOCAL(7), LOCAL(7), LOCAL(6), 0, 0);
    EMIT(c, op_ret, LOCAL(7));
    if (caught) {
        catchHere(c, start, end);
        EMIT(c, op_catch, LOCAL(10), LOCAL(11), 0);
        PROBE(c);
        EMIT(c, op_ret, LOCAL(11));
    }
    Function *f = newFunction(c, NULL);
    for (int i = 0; i < 3; i++) {
        EncodedJSValue v = ENTER(f, INT(1));
        if (!where) check("result", v, INT(30));
        else if (caught) check("the value that was caught", v, INT(10 + where));
        else check("it comes back to C", ((Exception *)(void *)vm.fields.exception)->value, INT(10 + where));
        vm.fields.exception = NULL;
    }
    if (where && caught) check("what was in the register before the throw", thrown, 3);
}
static uint64_t lastOfTail;
static Code *tailCaller;
static void endTail(void) { tailCaller->constants[0] = lastOfTail; }
static void tailCalls(void)
{
    static const EncodedJSValue expectedArgs[9] = { INT(2), INT(3), INT(4), INT(5), INT(6), INT(7), INT(8), INT(9), INT(10) };
    for (int from = 1; from <= 9; from++)
        for (int to = 0; to <= 9; to++) {
            begin("tail call");
            Code *last = newCode(4);
            emit(last, op_enter, 0, NULL);
            PROBE(last);
            EMIT(last, op_ret, ARG(3));
            Function *lastFunction = newFunction(last, NULL);
            Code *middle = newCode(3);
            middle->constants[0] = (uintptr_t)lastFunction;
            for (int i = 1; i < 12; i++) middle->constants[i] = INT(i);
            emit(middle, op_enter, 0, NULL);
            PROBE(middle);
            emitCall(middle, op_tail_call, to);
            Function *f = caller(newFunction(middle, NULL), op_call, from, NULL);
            checkedCode = &last->block, checkedArgc = (uint32_t)(to + 1), checkedThis = INT(1), checkedArgs = expectedArgs;
            EncodedJSValue wanted = to >= 3 ? INT(4) : UNDEFINED;
            for (int i = 0; i < 3; i++) {
                int beforeHits = checkedHits;
                __builtin_memset(last->profiles, 0, sizeof(last->profiles));
                check("result", ENTER(f, INT(1)), wanted);
                check("tail callee probe ran", (uint64_t)(checkedHits - beforeHits), 1);
                check("tail call this", last->profiles[0].buckets[0], INT(1));
                for (int p = 1; p < 4; p++) {
                    EncodedJSValue expected = p <= to ? INT(p + 1) : UNDEFINED;
                    check("tail call argument", last->profiles[p].buckets[0], expected);
                }
            }
        }
    begin("two thousand tail calls in 6,000 bytes");
    Code *a = newCode(6), *b = newCode(8);
    Function *fa = newFunction(a, NULL), *fb = newFunction(b, NULL);
    a->constants[0] = (uintptr_t)fb, b->constants[0] = (uintptr_t)fa;
    a->constants[1] = b->constants[1] = INT(1);
    for (Code *c = a;; c = b) {
        emit(c, op_enter, 0, NULL);
        PROBE(c);
        EMIT(c, op_add, -Frame + 6, ARG(1), K(1), 0, 0);
        EMIT(c, op_mov, -Frame + 5, K(1));
        EMIT(c, op_mov, -Frame + 7, ARG(2));
        for (int i = 2; i < 9; i++) EMIT(c, op_mov, -Frame + 6 + i, K(1));
        EMIT(c, op_tail_call, LOCAL(7), K(0), c == a ? 10 : 2, Frame, 0);
        if (c == b) break;
    }
    Code *last = newCode(2);
    emit(last, op_enter, 0, NULL);
    EMIT(last, op_ret, ARG(1));
    a->unlinked.llintExecuteCounter.counter = -15 * 1000;
    lastOfTail = (uintptr_t)newFunction(last, NULL), tailCaller = b, onTrip = endTail;
    vm.fields.softStackLimit = vm.fields.trapAwareSoftStackLimit = (char *)__builtin_frame_address(0) - 6000;
    check("rounds", ENTER(fa, INT(0), INT(0)), INT(2000));
}
static void overflow(void)
{
    begin("no room for missing arguments");
    Code *big = newCode(120);
    emit(big, op_enter, 0, NULL);
    EMIT(big, op_ret, ARG(1));
    Code *c;
    Function *f = caller(newFunction(big, NULL), op_call, 1, &c);
    c->size = 0;
    emit(c, op_enter, 0, NULL);
    uint32_t start = emitCall(c, op_call, 1), end = c->size;
    PROBE(c);
    EMIT(c, op_ret, LOCAL(7));
    catchHere(c, start, end);
    EMIT(c, op_catch, LOCAL(8), LOCAL(9), 0);
    PROBE(c);
    EMIT(c, op_ret, LOCAL(9));
    check("with room", ENTER(f, INT(1)), INT(20));
    CallFrame *here = __builtin_frame_address(0);
    int met404 = 0, met405 = 0, refused = 0, good = 0;
    for (intptr_t room = 64; room < 6000; room += 16) {
        vm.fields.softStackLimit = vm.fields.trapAwareSoftStackLimit = (char *)here - room;
        EncodedJSValue v = ENTER(f, INT(1));
        if (v == ValueException) {
            uint64_t why = ((Exception *)(void *)vm.fields.exception)->value;
            check("why it was refused", why == INT(406) || why == INT(404), true);
            refused += why == INT(406), vm.fields.exception = NULL;
        } else {
            met404 += v == INT(404), met405 += v == INT(405), good += v == INT(20);
            check("nothing else", v == INT(404) || v == INT(405) || v == INT(20), true);
        }
        nextCell = block.bytes + 2048;
    }
    check("the entry was refused", refused > 0, true);
    check("the prologue was refused", met404 > 0, true);
    check("the missing arguments were refused", met405 > 0, true);
    check("there was room", good > 0, true);
    check("arityCheck was asked as often", (uint64_t)arityAsked, (uint64_t)met405);
}
static void stopsAndCounters(void)
{
    begin("a trap in the prologue, a tripped counter, a stop in the code");
    Code *c;
    Function *f = caller(adder(1), op_call, 2, &c);
    ENTER(f, INT(1)), ENTER(f, INT(1));
    vm.fields.trapAwareSoftStackLimit = (void *)UINTPTR_MAX;
    codes[0].unlinked.llintExecuteCounter.counter = -5;
    vm.fields.trapBits = NeedTermination;
    check("result", ENTER(f, INT(1)), INT(50));
    check("the prologue was stopped once", (uint64_t)stackAsked, 1001);
    ENTER(f, INT(1)), osrAsked = replaceAsked = 0;
    codes[0].unlinked.llintExecuteCounter.counter = -5;
    check("no code", ENTER(f, INT(1)), INT(50));
    replaceAsked = 0, codes[0].unlinked.llintExecuteCounter.counter = -5;
    check("code for the entry", ENTER(f, INT(1)), INT(50));
    codes[0].unlinked.llintExecuteCounter.counter = -10;
    check("tripped at ret", ENTER(f, INT(1)), INT(50));
    check("questions for code", (uint64_t)osrAsked, 2);
    check("questions at ret", (uint64_t)replaceAsked, 1);
    codes[0].block.cell.cellState = 0;
    check("the slow way of enter", ENTER(f, INT(1)), INT(50));
    Code *scope = newCode(1);
    emit(scope, op_enter, 0, NULL);
    EMIT(scope, op_ret, LOCAL(4));
    for (int state = 0; state < 2; state++) {
        scope->block.cell.cellState = (uint8_t)state;
        check("scope of the callee", ENTER(newFunction(scope, NULL), INT(1)), 0x5c09e0);
    }
}
static void catches(void)
{
    for (int native = 0; native < 2; native++) {
        begin(native ? "a function in C throws" : "catch two frames up, behind a frame of C");
        entered = thrower(66);
        Function *inTheMiddle = newFunction(NULL, native ? nativeThrows : nativeEnters);
        Function *middle = caller(inTheMiddle, op_call, 1, NULL);
        Code *c;
        Function *f = caller(middle, op_call, 1, &c);
        c->size = 0;
        emit(c, op_enter, 0, NULL);
        EMIT(c, op_mov, LOCAL(10), K(3));
        uint32_t start = emitCall(c, op_call, 1), end = c->size;
        EMIT(c, op_ret, LOCAL(7));
        catchHere(c, start, end);
        EMIT(c, op_catch, LOCAL(8), LOCAL(9), 0);
        PROBE(c);
        EMIT(c, op_add, LOCAL(9), LOCAL(9), LOCAL(10), 0, 0);
        EMIT(c, op_ret, LOCAL(9));
        for (int i = 0; i < 3; i++) check("result", ENTER(f, INT(1)), INT((native ? 20 : 66) + 30));
        check("frames that were left", (uint64_t)lastSkippedFrames, native ? 3 : 6);
    }
}
static void varargs(void)
{
    begin("call_varargs");
    Code *c;
    Function *f = caller(adder(1), op_call, 2, &c);
    c->size = 0;
    emit(c, op_enter, 0, NULL);
    PROBE(c);
    EMIT(c, op_call_varargs, LOCAL(7), K(0), K(1), K(1), LOCAL(9), 0, 1, 0);
    PROBE(c);
    EMIT(c, op_ret, LOCAL(7));
    for (int i = 0; i < 3; i++) check("result", ENTER(f, INT(1)), INT(201));
}
/// `how` 0: into the middle of a merged function, whose return leads to a call that never was. 1: with a checkpoint. 2: out of a merged call with a checkpoint. 3: a checkpoint that throws.
static void exits(int op, int how)
{
    static const char *const names[] = { "exit", "exit at a checkpoint", "exit at a checkpoint of a merged call", "exit at a checkpoint that throws" };
    begin(names[how]);
    Object *result = newCell(sizeof(Object));
    result->done = adder(1), result->value = adder(1);
    Code *inner = newCode(2);
    inner->constants[0] = INT(1), inner->constants[1] = (uintptr_t)result;
    emit(inner, op_enter, 0, NULL);
    innerPC = PROBE(inner);
    EMIT(inner, op_add, LOCAL(6), LOCAL(6), ARG(1), 0, 0);
    PROBE(inner);
    EMIT(inner, op_ret, op == op_iterator_next ? K(1) : LOCAL(6));
    innerOfExit = newFunction(inner, NULL);
    if (how == 3) innerPC = UINT32_MAX;
    exitTarget = how == 0 ? (const void *)llint_normal_osr_exit_trampoline : how == 2 ? (const void *)llint_checkpoint_osr_exit_from_inlined_call_trampoline : (const void *)llint_checkpoint_osr_exit_trampoline;
    Code *c = newCode(1);
    emit(c, op_enter, 0, NULL);
    PROBE(c);
    uint32_t start = op == op_iterator_next ? EMIT(c, op, LOCAL(6), LOCAL(7), LOCAL(9), LOCAL(8), LOCAL(10), Frame, 1, 2, 3, 0)
        : op == op_get_by_id ? EMIT(c, op, LOCAL(7), LOCAL(6), 0, 1, 0) : EMIT(c, op, LOCAL(7), K(0), 2, Frame, 1, 0), end = c->size;
    PROBE(c);
    EMIT(c, op_ret, LOCAL(7));
    catchHere(c, start, end);
    EMIT(c, op_catch, LOCAL(8), LOCAL(9), 0);
    PROBE(c);
    EMIT(c, op_ret, LOCAL(9));
    Function *f = newFunction(c, NULL);
    c->bytes[start + (width != 1)] = op_unreachable;
    realOpcode = (uint8_t)op, realPlace = &c->bytes[start + (width != 1)];
    EncodedJSValue v = ENTER(f, INT(1));
    check("result", v, how == 3 ? INT(33) : op == op_iterator_next ? INT(15) : INT(1006 + 41));
    check("ordinary checkpoint helper", (uint64_t)checkpointExits, how == 1 || how == 3 ? 1 : 0);
    check("inlined checkpoint helper", (uint64_t)inlinedCheckpointExits, how == 2 ? 1 : 0);
}
static CallLinkInfo *linkBy(Code *c, int op, const void *destination, CallLinkInfoMode mode)
{
    CallLinkInfo *info = metadataOf(c, op, 0);
    info->callee = 1, info->monomorphicCallDestination = destination, info->mode = (uint8_t)mode, info->codeBlock = (CodeBlock *)POISON;
    return info;
}
static void wantCalls(Function *f, uint64_t wanted, int links)
{
    linksAsked = 0;
    for (int i = 0; i < 3; i++) {
        EncodedJSValue v = ENTER(f, INT(1));
        if (wanted == ValueException) check("what was thrown", ((Exception *)(void *)vm.fields.exception)->value, INT(88)), vm.fields.exception = NULL;
        else check("result", v, wanted);
    }
    check("questions for the target", (uint64_t)linksAsked, (uint64_t)links * 3);
}
static void sharedCalls(void)
{
    static const int ops[] = { op_call, op_construct, op_tail_call };
    static void (*const virtuals[])(void) = { llint_virtual_call_trampoline, llint_virtual_construct_trampoline, llint_virtual_tail_call_trampoline };
    static _Alignas(16) char stubBytes[sizeof(PolymorphicCallStubRoutine) + 3 * sizeof(CallSlot)];
    PolymorphicCallStubRoutine *stub = (PolymorphicCallStubRoutine *)(void *)stubBytes;
    for (int kind = 0; kind < 3; kind++) {
        begin("virtual call");
        Code *c;
        Function *callee = adder(1), *f = caller(callee, ops[kind], 2, &c), *other = newFunction(callee->code, NULL);
        FunctionExecutable *e = (FunctionExecutable *)callee->executable;
        linkBy(c, ops[kind], (const void *)virtuals[kind], CallLinkInfo_Virtual);
        wantCalls(f, INT(50), 0);
        if (kind == 1) e->jitCodeForCallWithArityCheck = NULL, e->codeBlockForCall = NULL;
        else e->jitCodeForConstructWithArityCheck = NULL, e->codeBlockForConstruct = NULL;
        wantCalls(f, INT(50), 0);
        rareData.executable = &e->cell, callee->executable = (uintptr_t)&rareData | 1;
        wantCalls(f, INT(50), 0);
        e->jitCodeForCallWithArityCheck = e->jitCodeForConstructWithArityCheck = NULL;
        wantCalls(f, INT(50), 1);
        callee->callee.object.cell.type = 35;
        wantCalls(f, ValueException, 1);
        hostAnswers = true;
        wantCalls(f, INT(903), 1);
        hostAnswers = false;
        callee->callee.object.cell.type = 37, c->constants[0] = INT(3);
        wantCalls(f, ValueException, 1);
        c->constants[0] = (uintptr_t)callee;
        begin("polymorphic call");
        callee = adder(1), f = caller(callee, ops[kind], 2, &c), other = newFunction(callee->code, NULL);
        for (int closure = 0; closure < 2; closure++) {
            for (int i = 0; i < 3; i++) stub->slots[i] = (CallSlot){ .target = POISON, .codeBlock = (CodeBlock *)POISON };
            stub->slots[0].calleeOrExecutable = closure ? (JSCell *)other->executable : (JSCell *)other;
            stub->slots[1] = (CallSlot){ .calleeOrExecutable = closure ? (JSCell *)callee->executable : (JSCell *)callee, .target = (const void *)(kind == 1 ? llint_function_for_construct_prologue : llint_function_for_call_prologue), .codeBlock = &callee->code->block };
            linkBy(c, ops[kind], closure ? (const void *)llint_polymorphic_closure_call_trampoline : (const void *)llint_polymorphic_normal_call_trampoline, CallLinkInfo_Polymorphic)->stub = stub;
            wantCalls(f, INT(50), 0);
            stub->slots[1].calleeOrExecutable = NULL;
            wantCalls(f, INT(50), 1);
            c->constants[0] = INT(3);
            wantCalls(f, ValueException, 1);
            c->constants[0] = (uintptr_t)callee;
        }
        begin("a call that throws while it looks for its target");
        f = caller(adder(1), ops[kind], 2, &c);
        linkBy(c, ops[kind], (const void *)llint_throw_during_call_trampoline, CallLinkInfo_Virtual);
        if (kind == 2) continue;
        throwValue(INT(88));
        check("result", ENTER(f, INT(1)), ValueException);
        check("frames that were left", (uint64_t)lastSkippedFrames, 1);
    }
}
static int wantedArguments, wantedArgc;
static uintptr_t wantedRealm;
static EncodedJSValue wantedThis;
static const EncodedJSValue *wantedValues;
static JSValue cellGiven;
static int unprotected, nativeRuns;
static uintptr_t nativeFrame;
void Heap_unprotectCell(VM *of, JSCell *cell) { check("the VM of a result", (uintptr_t)of, (uintptr_t)&vm), check("the cell that is let go of", (uintptr_t)cell, cellGiven), check("the stack is aligned", (uintptr_t)__builtin_frame_address(0) & 15, 0), unprotected++; }
static JSValue realNative(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv)
{
    CallFrame *frame = vm.fields.topCallFrame;
    nativeRuns++;
    nativeFrame = (uintptr_t)frame;
    if (entryPiece == (const void *)llint_vm_entry_to_native) check("caller of a native function from C", (uintptr_t)frame->callerFrame, (uintptr_t)vm.fields.topEntryFrame);
    else check("topCallFrame in a native call", (uintptr_t)__builtin_frame_address(1), (uintptr_t)frame);
    if (wantedArguments > argc) {
        check("padded argv below frame", (uintptr_t)argv < (uintptr_t)frame && (uintptr_t)(argv + wantedArguments) <= (uintptr_t)frame, true);
        check("padded argv above callee frame", (uintptr_t)argv > (uintptr_t)__builtin_frame_address(0), true);
    } else {
        check("arguments in the frame", (uintptr_t)argv, (uintptr_t)frame->arguments);
    }
    check("realm", (uintptr_t)ctx, wantedRealm);
    check("this", (EncodedJSValue)thisValue, wantedThis);
    check("frame this", frame->thisArgument, wantedThis);
    check("argc", (uint64_t)argc, (uint64_t)wantedArgc);
    check("frame argc", frame->argumentCountIncludingThis - 1, (uint64_t)wantedArgc);
    check("no CodeBlock", (uintptr_t)frame->codeBlock, 0);
    check("the stack is aligned", (uintptr_t)__builtin_frame_address(0) & 15, 0);
    for (int i = 0; i < argc || i < wantedArguments; i++) {
        EncodedJSValue expected = i < argc ? wantedValues[i] : UNDEFINED;
        check("argument", (EncodedJSValue)argv[i], expected);
        if (i < argc) check("frame argument", frame->arguments[i], expected);
    }
    if (thrown < 0) { throwValue(INT(88)); return cellGiven ? cellGiven : ValueException; }
    if (cellGiven) return cellGiven;
    return (JSValue)INT(700 + argc);
}
static void wantNativeCalls(Function *f, uint64_t wanted, uint64_t expectedUnprotects)
{
    linksAsked = 0;
    for (int i = 0; i < 3; i++) {
        uint64_t beforeProbes = probes;
        int beforeUnprotected = unprotected, beforeRuns = nativeRuns, beforeSkipped = lastSkippedFrames;
        EncodedJSValue v = ENTER(f, INT(1));
        if (wanted == ValueException) check("exception result", v, ValueException), check("what was thrown", ((Exception *)(void *)vm.fields.exception)->value, INT(88)), vm.fields.exception = NULL;
        else check("result", v, wanted);
        check("native caller probe count", probes - beforeProbes, wanted == ValueException ? 1 : 2);
        check("native throw skipped frames", (uint64_t)(lastSkippedFrames - beforeSkipped), wanted == ValueException ? 1 : 0);
        check("native callback count per call", (uint64_t)(nativeRuns - beforeRuns), 1);
        check("cell unprotect count per call", (uint64_t)(unprotected - beforeUnprotected), expectedUnprotects);
    }
    check("questions for the target", (uint64_t)linksAsked, 0);
}
/// The entry from C into a function in C: it has no thunk that makes its frame.
static void nativeEntries(void)
{
    for (int argc = 0; argc <= 6; argc++) {
        begin("a native function from C");
        Function *n = newFunction(NULL, NULL);
        EncodedJSValue arguments[6];
        for (int i = 0; i < 6; i++) arguments[i] = INT(40 + i);
        wantedArguments = wantedArgc = argc, wantedRealm = 0x4ea10, wantedThis = INT(77), wantedValues = arguments, cellGiven = 0;
        entryPiece = (const void *)llint_vm_entry_to_native, entryOverride = (const void *)realNative;
        int beforeRuns = nativeRuns, beforeUnprotected = unprotected;
        check("result", enterCount(n, argc, arguments), INT(700 + argc));
        check("direct native no exception", (uintptr_t)vm.fields.exception, 0);
        check("direct native callback count", (uint64_t)(nativeRuns - beforeRuns), 1);
        check("direct native unprotect count", (uint64_t)(unprotected - beforeUnprotected), 0);
        thrown = -1000;
        beforeRuns = nativeRuns, beforeUnprotected = unprotected;
        check("result", enterCount(n, argc, arguments), ValueException);
        check("direct native throw callback count", (uint64_t)(nativeRuns - beforeRuns), 1);
        check("direct native throw unprotect count", (uint64_t)(unprotected - beforeUnprotected), 0);
        check("direct native throw value", ((Exception *)(void *)vm.fields.exception)->value, INT(88));
        vm.fields.exception = NULL;
        cellGiven = UINT64_C(0x0000123400009000) + 16 * (uint64_t)argc;
        beforeRuns = nativeRuns, beforeUnprotected = unprotected;
        check("direct native protected throw result", enterCount(n, argc, arguments), cellGiven);
        check("direct native protected throw callback count", (uint64_t)(nativeRuns - beforeRuns), 1);
        check("direct native keeps caller ownership", (uint64_t)(unprotected - beforeUnprotected), 0);
        check("direct native protected throw value", ((Exception *)(void *)vm.fields.exception)->value, INT(88));
        vm.fields.exception = NULL, thrown = 0, cellGiven = 0;
        vm.fields.softStackLimit = (char *)__builtin_frame_address(0) - 200;
        beforeRuns = nativeRuns, beforeUnprotected = unprotected;
        check("no room", enterCount(n, argc, arguments), ValueException);
        check("refused direct native skipped callback", (uint64_t)(nativeRuns - beforeRuns), 0);
        check("refused direct native unprotect count", (uint64_t)(unprotected - beforeUnprotected), 0);
        check("refused direct native exception", ((Exception *)(void *)vm.fields.exception)->value, INT(406));
        entryPiece = (const void *)llint_vm_entry_to_javascript;
    }
}
static JSValue noConstructor(JSGlobalObject *ctx, JSValue thisValue, int argc, const JSValue *argv) { (void)ctx, (void)thisValue, (void)argc, (void)argv; check("the other function of the pair", 1, 0); return ValueException; }
static void nativeCalls(void)
{
    static const EncodedJSValue callValues[4] = { INT(20), INT(30), INT(40), INT(50) };
    static const EncodedJSValue directValues[2] = { INT(4), INT(5) };
    for (int construct = 0; construct < 2; construct++)
        for (int reads = 0; reads <= 5; reads++)
            for (int argc = 0; argc <= 4; argc++) {
                begin("native call");
                Function *n = newFunction(NULL, NULL);
                nativeExecutable = (NativeExecutable){ .cell.type = 8, .function = construct ? noConstructor : realNative, .constructor = construct ? realNative : noConstructor, .readsArguments = (uint8_t)reads };
                rareData.executable = &nativeExecutable.cell;
                n->callee.scopeChain = (JSScope *)(uintptr_t)0x5c09e0;
                n->executable = reads & 1 ? (uintptr_t)&rareData | 1 : (uintptr_t)&nativeExecutable;
                const void *entry = construct ? (const void *)llint_native_construct_trampoline : (const void *)llint_native_call_trampoline;
                Code *c;
                Function *f = caller(n, construct ? op_construct : op_call, argc, &c);
                linkBy(c, construct ? op_construct : op_call, entry, CallLinkInfo_Monomorphic);
                wantedArguments = reads, wantedArgc = argc, wantedRealm = 0x5c09e0, wantedThis = INT(10), wantedValues = callValues;
                unprotected = 0;
                wantNativeCalls(f, INT(700 + argc), 0);
                cellGiven = UINT64_C(0x0000123400008000) + 16 * (uint64_t)argc;
                wantNativeCalls(f, cellGiven, 1);
                thrown = -1000;
                wantNativeCalls(f, ValueException, 1);
                cellGiven = 0;
                thrown = -1000;
                wantNativeCalls(f, ValueException, 0);
                thrown = 0, entryOverride = entry;
                wantedArgc = 2, wantedThis = INT(77), wantedValues = directValues;
                int beforeRuns = nativeRuns, beforeUnprotected = unprotected;
                check("from C", ENTER(n, INT(4), INT(5)), INT(702));
                check("from C callback count", (uint64_t)(nativeRuns - beforeRuns), 1);
                check("from C unprotect count", (uint64_t)(unprotected - beforeUnprotected), 0);
                if (reads == 5 && argc == 4) {
                    nativeExecutable.readsArguments = wantedArguments = 255;
                    nativeRuns = 0;
                    vm.fields.softStackLimit = (void *)(nativeFrame - 2048);
                    check("exact native padding", ENTER(n, INT(4), INT(5)), INT(702));
                    check("exact native callback", nativeRuns, 1);
                    vm.fields.softStackLimit = (void *)(nativeFrame - 2047);
                    check("native padding overflow", ENTER(n, INT(4), INT(5)), ValueException);
                    check("overflow skipped callback", nativeRuns, 1);
                    check("overflow exception", ((Exception *)(void *)vm.fields.exception)->value, INT(406));
                    vm.fields.softStackLimit = NULL;
                    vm.fields.exception = NULL;
                }
            }
}
static void prologues(void)
{
    static void (*const entries[])(void) = { llint_program_prologue, llint_module_program_prologue, llint_eval_prologue, llint_function_for_construct_prologue, llint_function_for_construct_arity_check };
    for (int kind = 0; kind < 5; kind++) {
        begin("prologues of new, program, module, eval");
        Function *f = adder(1);
        f->code->unlinked.llintExecuteCounter.counter = -5;
        entryOverride = (const void *)entries[kind];
        for (int i = 0; i < 3; i++) {
            check("result", ENTER(f, INT(3), INT(4)), INT(7));
            if (i == 0) f->code->unlinked.llintExecuteCounter.counter = -5;
        }
        check("questions for code", (uint64_t)osrAsked, 2);
        check("profile of this", f->code->profiles[0].buckets[0], 0);
        check("profile of an argument", f->code->profiles[2].buckets[0], kind < 3 ? 0 : INT(4));
        vm.fields.trapAwareSoftStackLimit = vm.fields.softStackLimit = (char *)__builtin_frame_address(0) - 700;
        check("no room", ENTER(f, INT(3), INT(4)), ValueException);
    }
    begin("missing arguments of new");
    static const EncodedJSValue expectedNewArgs[1] = { INT(20) };
    Code *callee = newCode(4), *c;
    emit(callee, op_enter, 0, NULL);
    PROBE(callee);
    EMIT(callee, op_ret, ARG(3));
    Function *f = caller(newFunction(callee, NULL), op_construct, 1, &c);
    linkBy(c, op_construct, (const void *)llint_virtual_construct_trampoline, CallLinkInfo_Virtual);
    checkedCode = &callee->block, checkedArgc = 2, checkedThis = INT(10), checkedArgs = expectedNewArgs;
    wantCalls(f, UNDEFINED, 0);
    check("construct arity probe ran", (uint64_t)checkedHits, 3);
}
static EncodedJSValue nativeTrap(CallFrame *f) { (void)f; vm.fields.trapBits = NeedTermination; return INT(1); }
static void loopsAndTraps(void)
{
    begin("loop_hint");
    Code *c = newCode(1);
    emit(c, op_enter, 0, NULL);
    for (int i = 0; i < 3; i++) emit(c, op_loop_hint, 0, NULL), PROBE(c);
    EMIT(c, op_ret, ARG(0));
    c->block.jitData = loopData, c->unlinked.llintExecuteCounter.counter = -6;
    check("result", ENTER(newFunction(c, NULL), INT(1)), INT(77));
    check("once without code, twice with it", (uint64_t)osrAsked, 203);
    begin("check_traps");
    Function *f = caller(newFunction(NULL, nativeTrap), op_call, 0, &c);
    c->size = 0;
    emit(c, op_enter, 0, NULL);
    emit(c, op_check_traps, 0, NULL);
    emitCall(c, op_call, 0);
    emit(c, op_check_traps, 0, NULL);
    PROBE(c);
    EMIT(c, op_ret, LOCAL(7));
    for (int i = 1; i <= 3; i++) check("result", ENTER(f, INT(1)), INT(1)), check("traps that were served", (uint64_t)trapsServed, (uint64_t)i);
}
static void accessorReturns(void)
{
#define ONE(name) { op_##name, op_##name##_length, { llint_op_##name##_return_location_narrow, llint_op_##name##_return_location_wide16, llint_op_##name##_return_location_wide32 } },
    static const struct { int op, length; const char *places[3]; } all[] = { FOR_EACH_LLINT_ACCESSOR(ONE) { op_call, 0, { (const char *)llint_array_sort_comparator_return_trampoline, (const char *)llint_array_sort_comparator_return_trampoline, (const char *)llint_array_sort_comparator_return_trampoline } } };
    for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        bool sort = all[i].op == op_call;
        begin(sort ? "the comparator of sort returns" : "an accessor returns");
        Function *again = adder(1);
        Code *inner = newCode(2);
        emit(inner, op_enter, 0, NULL);
        innerPC = PROBE(inner);
        EMIT(inner, op_ret, ARG(1));
        innerOfExit = newFunction(inner, NULL), exitTarget = (const void *)llint_normal_osr_exit_trampoline;
        Code *c = newCode(1);
        c->constants[0] = (uintptr_t)again, c->constants[1] = INT(1), c->constants[2] = INT(2), c->constants[3] = INT(3);
        emit(c, op_enter, 0, NULL);
        for (int argument = 0; argument < 3; argument++) EMIT(c, op_mov, -Frame + 5 + argument, K(1 + argument));
        int64_t operands[16] = { LOCAL(7) };
        uint32_t start = sort ? emitCall(c, op_call, 2) : emit(c, all[i].op, all[i].length, operands);
        PROBE(c);
        EMIT(c, op_ret, LOCAL(7));
        returnOverride = all[i].places[width >> 1];
        realPlace = &c->bytes[start + (width != 1)];
        realOpcode = *realPlace, *realPlace = op_unreachable;
        check("result", ENTER(newFunction(c, NULL), INT(1)), sort ? INT(41 + 3) : INT(41));
    }
}
#if defined(__x86_64__)
#include <stdio.h>
#include <time.h>
/// A hundred calls of `function (a) { return a }` one behind the other, two million calls in a run, the best of nine runs.
static void bench(void)
{
    begin("bench");
    width = 1;
    Code *callee = newCode(2);
    emit(callee, op_enter, 0, NULL);
    EMIT(callee, op_ret, ARG(1));
    Code *c = newCode(1);
    c->constants[0] = (uintptr_t)newFunction(callee, NULL), c->constants[1] = INT(1);
    callee->block.numVars = c->block.numVars = 5, callee->block.numCalleeLocals = 6;
    emit(c, op_enter, 0, NULL);
    EMIT(c, op_mov, -Frame + 5, K(1));
    EMIT(c, op_mov, -Frame + 6, K(1));
    for (int i = 0; i < 100; i++) EMIT(c, op_call, LOCAL(7), K(0), 2, Frame, 1, 0);
    EMIT(c, op_ret, LOCAL(7));
    Function *f = newFunction(c, NULL);
    double best = 1e9;
    for (int run = 0; run < 9; run++) {
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        callee->unlinked.llintExecuteCounter.counter = c->unlinked.llintExecuteCounter.counter = -2000000000;
        for (int i = 0; i < 20000; i++) ENTER(f, INT(1));
        clock_gettime(CLOCK_MONOTONIC, &b);
        double ns = ((double)(b.tv_sec - a.tv_sec) * 1e9 + (double)(b.tv_nsec - a.tv_nsec)) / 2e6;
        if (ns < best) best = ns;
    }
    printf("a call with enter and ret: %.2f ns\n", best);
}
#endif

int main(int argc, char **argv);
int main(int argc, char **argv)
{
    (void)argv;
#if defined(__x86_64__)
    if (argc == 2) return bench(), 0;
#else
    (void)argc;
#endif
    for (int table = 0; table < 2; table++)
        for (width = 1; width <= 4; width *= 2) {
            longTable = table;
            ordinaryCalls();
            missingArguments();
            accessors();
            steps(0, false);
            for (int where = 1; where <= 3; where++) steps(where, true), steps(where, false);
            tailCalls();
            overflow();
            stopsAndCounters();
            catches();
            varargs();
            sharedCalls();
            nativeCalls();
            nativeEntries();
            prologues();
            loopsAndTraps();
            accessorReturns();
            for (int how = 0; how < 4; how++) exits(op_call, how), exits(op_iterator_next, how), exits(op_get_by_id, how);
        }
    say("protocol: good, probes "); sayHex(probes); say(", comparisons "); sayHex(checks); say("\n");
    _Exit(0);
}
#if defined(__aarch64__)
__attribute__((naked)) void _start(void);
__attribute__((naked)) void _start(void) { __asm__("mov x29, xzr\n mov x30, xzr\n mov x0, xzr\n b main\n"); }
#endif
