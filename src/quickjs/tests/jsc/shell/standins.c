//! Stand-ins from the tables: each operation of operations.def is a weak function that jumps to the body that a test gave, or says its name and stops the process. A part's own body, which
//! is strong, takes its place at the link. The jump keeps every argument and result register, so any signature goes through it.
#include "testing.h"
#include "private.h"

#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)

__attribute__((visibility("hidden"))) void *Shell_bodies[numberOfJITOperations];

__attribute__((used, visibility("hidden"), noreturn)) void Shell_standInCalled(int operation)
{
    Shell_standInDied(operation);
}

#define SYMBOL(name) TEXT(__USER_LABEL_PREFIX__) name
#define BODIES SYMBOL("Shell_bodies")
#define CALLED SYMBOL("Shell_standInCalled")

#if defined(__APPLE__)
#define WEAK(name) ".globl " SYMBOL(name) "\n.weak_definition " SYMBOL(name) "\n"
#define SIZE(name) ""
#elif defined(__ELF__)
#define WEAK(name) ".weak " SYMBOL(name) "\n.type " SYMBOL(name) ",%function\n"
#define SIZE(name) ".size " SYMBOL(name) ", . - " SYMBOL(name) "\n"
#else
#error "the unit shell knows ELF and Mach-O"
#endif

#if defined(__x86_64__)
#define ALIGN ".p2align 4\n"
#define JUMP(n) "movq " BODIES "+8*(" n ")(%rip), %r11\ntestq %r11, %r11\njz 1f\njmpq *%r11\n1:\nmovl $(" n "), %edi\njmp " CALLED "\n"
#elif defined(__aarch64__)
#define ALIGN ".p2align 2\n"
#if defined(__APPLE__)
#define PAGE "adrp x16, " BODIES "@PAGE\nadd x16, x16, " BODIES "@PAGEOFF\n"
#else
#define PAGE "adrp x16, " BODIES "\nadd x16, x16, :lo12:" BODIES "\n"
#endif
#define JUMP(n) PAGE "ldr x16, [x16, #(8*(" n "))]\ncbz x16, 1f\nbr x16\n1:\nmov w0, #(" n ")\nb " CALLED "\n"
#else
#error "the unit shell knows x86-64 and arm64"
#endif

#define STAND_IN_(name, counter) \
    __asm__(".text\n" ALIGN WEAK("operation" name) SYMBOL("operation" name) ":\n" \
        "Shell_standIn_" name ":\n" JUMP(#counter "-1") SIZE("operation" name));
#define STAND_IN(name, counter) STAND_IN_(name, counter)
_Static_assert(__COUNTER__ == 0, "a header uses __COUNTER__: the numbers of the stand-ins would be wrong");
#define JIT_OPERATION(name, declaredThrowing, result, arguments) STAND_IN(#name, __COUNTER__)
#include "operations.def"
#undef JIT_OPERATION
_Static_assert(__COUNTER__ == numberOfJITOperations + 1, "a stand-in for each operation");

#define JIT_OPERATION(name, declaredThrowing, result, arguments) extern const char Shell_standIn_##name[] __asm__("Shell_standIn_" #name);
#include "operations.def"
#undef JIT_OPERATION
static const void *const standIns[numberOfJITOperations] = {
#define JIT_OPERATION(name, declaredThrowing, result, arguments) [operationID##name] = Shell_standIn_##name,
#include "operations.def"
#undef JIT_OPERATION
};

#define COUNT_(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, count, ...) count
#define COUNT(...) COUNT_(__VA_ARGS__, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)
__attribute__((weak)) const JITOperationInfo jitOperations[numberOfJITOperations] = {
#define JIT_OPERATION(name, declaredThrowing, result, arguments) \
    [operationID##name] = { #name, (const void *)operation##name, declaredThrowing, ResultIs##result, sizeof(#arguments) == sizeof("(void)") && #arguments[1] == 'v' ? 0 : COUNT arguments },
#include "operations.def"
#undef JIT_OPERATION
};

__attribute__((weak)) const JITOperationEffects jitOperationEffects[numberOfJITOperations] = {
#define JIT_OPERATION_EFFECTS(name, frame, collects, script, exception, writes, evidence) \
    [operationID##name] = { OperationFrame_##frame, OperationCollects_##collects, OperationScript_##script, OperationException_##exception, OperationWrites_##writes, OperationEvidence_##evidence },
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
};
enum {
#define JIT_OPERATION_EFFECTS(name, ...) effectsOf##name,
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
    numberOfEffects
};
#define JIT_OPERATION_EFFECTS(name, ...) _Static_assert((int)effectsOf##name == (int)operationID##name, "the effects stand in the order of the operations");
#include "operation_effects.def"
#undef JIT_OPERATION_EFFECTS
_Static_assert((int)numberOfEffects == (int)numberOfJITOperations, "effects for each operation");

__attribute__((weak)) const JITOperationInfo *JITOperation_find(const void *address)
{
    for (int i = 0; i < numberOfJITOperations; i++) {
        if (jitOperations[i].address == address)
            return &jitOperations[i];
    }
    return NULL;
}

void Test_setOperation(JITOperationID id, const void *body)
{
    if ((unsigned)id >= numberOfJITOperations)
        Shell_refuse("no operation has the number %u", (unsigned)id);
    if (jitOperations[id].address != standIns[id])
        Shell_refuse("operation%s has a body in this unit already, a test cannot give another", jitOperations[id].name);
    if (Shell_runsBesideOthers())
        Shell_refuse("operation%s: bodies are of the whole process. Give them in addAll, or run with TEST_THREADS=1", jitOperations[id].name);
    Shell_bodies[id] = (void *)body;
}
