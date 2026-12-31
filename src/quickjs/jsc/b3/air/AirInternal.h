#ifndef LOKMA_AIR_INTERNAL_H
#define LOKMA_AIR_INTERNAL_H
/// What the files of Air's core share among themselves, beyond border 2.2 (air.h).
#include <stdio.h>
#include <stdlib.h>
#include "air.h"

/// RELEASE_ASSERT: says where and ends the process.
#define Air_check(condition, what) ((condition) ? (void)0 : Air_unreachable(what))
_Noreturn static inline void Air_unreachable(const char *what)
{
    fprintf(stderr, "Air: %s\n", what);
    abort();
}

/// The opcodes that are written by hand (AirCustom.h).
typedef enum AirCustom { AirCustom_None, AirCustom_EntrySwitch, AirCustom_Shuffle, AirCustom_Patch, AirCustom_ColdCCall, AirCustom_WasmBoundsCheck } AirCustom;
enum {
    AirAttribute_terminal = 1, AirAttribute_branch = 2, AirAttribute_return = 4, AirAttribute_effects = 8, AirAttribute_nocode = 16, AirAttribute_customShift = 5,
};
/// What a form with `Tmp*` asks for beside its kinds.
typedef enum AirRule {
    AirRule_None, AirRule_IndexIsNotStackPointer, AirRule_Shift, AirRule_X86Div, AirRule_X86MulHigh, AirRule_AtomicStrongCAS, AirRule_BranchAtomicStrongCAS, AirRule_VectorSwizzle2,
} AirRule;

/// The tables of AirOpcodeGenerated.c. The overloads of opcode o are airOverloads[airOpcodeOverloads[o] .. airOpcodeOverloads[o + 1]), one for each number of operands; the forms of overload v
/// on this processor are airForms[airOverloadForms[v] .. airOverloadForms[v + 1]).
///
/// `signature`: where in airSignatures its operands begin, each a byte: role, bank << 4, width << 5. `admitsStackAlways`, `admitsStackSometimes`: a bit for each operand; for the second the forms
/// are asked. `aliasedUse`: Inst::shouldTryAliasingDef.
typedef struct AirOverload { uint16_t signature; uint8_t numArgs, admitsStackAlways, admitsStackSometimes, aliasedUse; bool aliasNotWithAVX; } AirOverload;
enum { AirOverload_noAlias = 0xff, AirForm_bitsOfKind = 5, AirForm_maximumArgs = 6 };
enum { AirFormFlag_custom = 1, AirFormFlag_CPU_AVX = 2, AirFormFlag_CPU_ARM64_LSE = 4, AirFormFlag_CPU_ARM64_SHA3 = 8 };
_Static_assert(AirArg_SIMDInfo < 1 << AirForm_bitsOfKind, "a kind has five bits");
extern const uint8_t airOpcodeAttributes[AirOpcode_count], airOpcodeRules[AirOpcode_count], airSignatures[], airFormFlags[];
extern const uint16_t airOpcodeOverloads[AirOpcode_count + 1], airOverloadForms[];
extern const AirOverload airOverloads[];
extern const uint32_t airForms[];

static inline AirCustom AirOpcode_custom(uint32_t opcode) { return (AirCustom)(airOpcodeAttributes[opcode] >> AirAttribute_customShift); }
/// NULL if the opcode does not take so many operands.
static inline const AirOverload *AirOpcode_overload(uint32_t opcode, uint32_t count)
{
    for (uint32_t i = airOpcodeOverloads[opcode]; i < airOpcodeOverloads[opcode + 1]; i++) {
        if (airOverloads[i].numArgs == count)
            return &airOverloads[i];
    }
    return NULL;
}

/// AssemblyHelpers::emitFunctionEpilogueWithEmptyFrame: the helpers of generated code writes it, assembler.h does not name it yet.
void emitFunctionEpilogueWithEmptyFrame(MacroAssembler *jit);

typedef struct AirPrinter { void (*print)(void *, const char *); void *data; } AirPrinter;
void AirPrinter_put(const AirPrinter *out, const char *text);
void AirPrinter_format(const AirPrinter *out, const char *format, ...) __attribute__((format(printf, 2, 3)));
/// BasicBlock::dumpHeader and dumpFooter: the lines around the instructions.
void AirBasicBlock_dumpHeader(const AirPrinter *out, const AirBasicBlock *b), AirBasicBlock_dumpFooter(const AirPrinter *out, const AirBasicBlock *b);
#endif
