#ifndef LOKMA_AIR_C_CALLING_CONVENTION_H
#define LOKMA_AIR_C_CALLING_CONVENTION_H
/// JavaScriptCore: b3/air/AirCCallingConvention.h (BSD, two clauses). Written anew in C. Beside Air_computeCCallingConvention() of air.h, which writes one place for each child of the call: first
/// that of the callee, then those of the arguments.
#include "AirInternal.h"

uint32_t Air_cCallResultCount(const AirCode *c, const B3CCallValue *call);
B3Type Air_cCallResultType(const AirCode *c, const B3CCallValue *call, uint32_t index);
Width Air_cCallArgumentRegisterWidth(B3Type type);
/// The register in which C gives it back.
AirTmp Air_cCallResult(const AirCode *c, const B3CCallValue *call, uint32_t index);
/// The Patch that calls; `arguments` as from Air_computeCCallingConvention().
AirInst Air_buildCCall(AirCode *c, B3Value *origin, const AirArg *arguments, uint32_t count);
#endif
