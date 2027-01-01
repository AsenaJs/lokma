#ifndef LOKMA_B3_STACKMAP_SPECIAL_H
#define LOKMA_B3_STACKMAP_SPECIAL_H
/// JavaScriptCore: b3/B3StackmapSpecial.h (BSD, two clauses). Written anew in C. What patchpoints and checks have in common: operands of the Patch behind the first `numIgnoredAirArgs` stand for the
/// children of the stackmap behind the first `numIgnoredB3Args`.
#include "B3Internal.h"

typedef struct B3StackmapArgs { uint32_t numIgnoredB3Args, numIgnoredAirArgs; } B3StackmapArgs;
enum { B3StackmapSpecial_none = -1 };

static inline B3StackmapValue *B3StackmapSpecial_valueOf(const AirInst *i)
{
    B3_check(i->origin && B3Opcode_isStackmap((B3Opcode)i->origin->kind.opcode), "a Patch whose origin is no stackmap");
    return (B3StackmapValue *)i->origin;
}
static inline Bank B3StackmapSpecial_bankForType(B3Type type) { return B3Type_isInt(type) ? GP : FP; }

void B3StackmapSpecial_reportUsedRegisters(AirSpecial *s, AirInst *i, const RegisterSet *used);
RegisterSet B3StackmapSpecial_extraClobberedRegs(AirSpecial *s, AirInst *i), B3StackmapSpecial_extraEarlyClobberedRegs(AirSpecial *s, AirInst *i);
/// `firstRecoverableIndex`: the operand of the Patch from which on two can be worked out again on the way out. `defArgWidth`: how much the hidden branch writes. B3StackmapSpecial_none if there is none.
void B3StackmapSpecial_forEachArgImpl(B3StackmapArgs ignored, AirInst *i, B3StackmapSpecialRoleMode mode, int firstRecoverableIndex, AirArgCallback *f, void *data, int defArgWidth);
bool B3StackmapSpecial_isValidImpl(const AirSpecial *s, B3StackmapArgs ignored, const AirInst *i);
bool B3StackmapSpecial_admitsStackImpl(B3StackmapArgs ignored, const AirInst *i, uint32_t argIndex);
/// Writes one rep for each child that is not ignored.
void B3StackmapSpecial_repsImpl(const AirGenerationContext *context, B3StackmapArgs ignored, const AirInst *i, B3ValueRep *into);
bool B3StackmapSpecial_isArgValidForType(const AirArg *arg, B3Type type);
const char *B3StackmapSpecialRoleMode_name(B3StackmapSpecialRoleMode mode);
#endif
