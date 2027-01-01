/// bytecode/ValueRecovery.h (BSD, two clauses): makers and questions for the struct of `osr.h`. One that is not set has the technique DontKnow, not zeros.
#ifndef LOKMA_VALUE_RECOVERY_H
#define LOKMA_VALUE_RECOVERY_H
#include "osr.h"

static inline ValueRecovery ValueRecovery_none(void) { return (ValueRecovery){ .technique = DontKnow }; }
static inline bool ValueRecovery_isSet(ValueRecovery r) { return r.technique != DontKnow; }
static inline ValueRecovery ValueRecovery_inGPR(GPRReg gpr, DataFormat format)
{
    uint8_t technique = format == DataFormatInt32 ? UnboxedInt32InGPR : format == DataFormatInt52 ? UnboxedInt52InGPR : format == DataFormatStrictInt52 ? UnboxedStrictInt52InGPR
        : format == DataFormatCell ? UnboxedCellInGPR : InGPR;
    return (ValueRecovery){ .technique = technique, .source.gpr = gpr };
}
static inline ValueRecovery ValueRecovery_inFPR(FPRReg fpr, DataFormat format) { return (ValueRecovery){ .technique = format == DataFormatDouble ? UnboxedDoubleInFPR : InFPR, .source.fpr = fpr }; }
static inline ValueRecovery ValueRecovery_inRegister(Reg reg, DataFormat format) { return reg < firstFPRIndex ? ValueRecovery_inGPR(reg, format) : ValueRecovery_inFPR(reg, format); }
static inline ValueRecovery ValueRecovery_displacedInJSStack(VirtualRegister slot, DataFormat format)
{
    uint8_t technique = format == DataFormatInt32 ? Int32DisplacedInJSStack : format == DataFormatInt52 ? Int52DisplacedInJSStack : format == DataFormatStrictInt52 ? StrictInt52DisplacedInJSStack
        : format == DataFormatDouble ? DoubleDisplacedInJSStack : format == DataFormatCell ? CellDisplacedInJSStack : format == DataFormatBoolean ? BooleanDisplacedInJSStack : DisplacedInJSStack;
    return (ValueRecovery){ .technique = technique, .source.virtualReg = slot };
}
static inline ValueRecovery ValueRecovery_constant(JSValue value) { return (ValueRecovery){ .technique = ValueRecovery_Constant, .source.constant = value }; }
static inline bool ValueRecovery_isConstant(ValueRecovery r) { return r.technique == ValueRecovery_Constant; }
static inline bool ValueRecovery_isInGPR(ValueRecovery r) { return r.technique <= UnboxedCellInGPR; }
static inline bool ValueRecovery_isInFPR(ValueRecovery r) { return r.technique == InFPR || r.technique == UnboxedDoubleInFPR; }
static inline bool ValueRecovery_isInRegisters(ValueRecovery r) { return ValueRecovery_isInGPR(r) || ValueRecovery_isInFPR(r); }
static inline bool ValueRecovery_isInJSStack(ValueRecovery r) { return r.technique >= DisplacedInJSStack && r.technique <= BooleanDisplacedInJSStack; }
static inline DataFormat ValueRecovery_dataFormat(ValueRecovery r)
{
    switch ((ValueRecoveryTechnique)r.technique) {
    case InGPR: case InFPR: case DisplacedInJSStack: case ValueRecovery_Constant: return DataFormatJS;
    case UnboxedInt32InGPR: case Int32DisplacedInJSStack: return DataFormatInt32;
    case UnboxedInt52InGPR: case Int52DisplacedInJSStack: return DataFormatInt52;
    case UnboxedStrictInt52InGPR: case StrictInt52DisplacedInJSStack: return DataFormatStrictInt52;
    case UnboxedCellInGPR: case CellDisplacedInJSStack: return DataFormatCell;
    case UnboxedDoubleInFPR: case DoubleDisplacedInJSStack: return DataFormatDouble;
    case BooleanDisplacedInJSStack: return DataFormatBoolean;
    case DirectArgumentsThatWereNotCreated: case ClonedArgumentsThatWereNotCreated: case DontKnow: break;
    }
    return DataFormatNone;
}
#endif
