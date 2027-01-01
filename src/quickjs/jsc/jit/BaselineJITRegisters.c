/// Where each kind of place has its values. After jit/BaselineJITRegisters.h of JavaScriptCore (two-clause BSD): the values stand where the slow operation of the place wants them, the scratch
/// registers are the ones of GPRInfo that are left, in the order of GPRInfo_toRegister, without handlerGPR and without those that a callee saves. InvalidReg: the processor has no more.
#include "inline_cache.h"
#if defined(__x86_64__) || defined(_M_X64)
#define SCRATCH2 { X86_edx, X86_ecx, X86_r8, X86_r10, X86_r9 }
#define SCRATCH3 { X86_ecx, X86_r8, X86_r10, X86_r9, InvalidReg }
#define SCRATCH4 { X86_r8, X86_r10, X86_r9, InvalidReg, InvalidReg }
#define SCRATCH5 { X86_r10, X86_r9, InvalidReg, InvalidReg, InvalidReg }
#else
#define SCRATCH2 { regT2, regT3, regT4, regT5, regT6 }
#define SCRATCH3 { regT3, regT4, regT5, regT6, regT7 }
#define SCRATCH4 { regT4, regT5, regT6, regT7, regT8 }
#define SCRATCH5 { regT5, regT6, regT7, regT8, regT10 }
#endif
#define PLACE(base, value, extra, extra2, propertyCache, profile, result, ...) { { base, value, extra, extra2, propertyCache, profile }, result, __VA_ARGS__ }
#define GET_BY_ID PLACE(argumentGPR0, returnValueGPR, InvalidReg, InvalidReg, argumentGPR1, InvalidReg, returnValueGPR, SCRATCH2)
#define GET_BY_VAL PLACE(argumentGPR0, returnValueGPR, argumentGPR1, InvalidReg, argumentGPR2, argumentGPR3, returnValueGPR, SCRATCH4)
#define PUT_BY_ID PLACE(argumentGPR1, argumentGPR0, InvalidReg, InvalidReg, argumentGPR2, InvalidReg, InvalidReg, SCRATCH3)
#define PUT_BY_VAL PLACE(argumentGPR0, argumentGPR2, argumentGPR1, InvalidReg, argumentGPR3, argumentGPR4, InvalidReg, SCRATCH5)
#define DELETE_BY_VAL PLACE(argumentGPR0, returnValueGPR, argumentGPR1, InvalidReg, argumentGPR2, InvalidReg, returnValueGPR, SCRATCH3)
#define PRIVATE_BRAND PLACE(argumentGPR0, InvalidReg, argumentGPR1, InvalidReg, argumentGPR2, InvalidReg, InvalidReg, SCRATCH4)

const BaselineICRegisters baselineICRegisters[numberOfAccessTypes] = {
    [AccessType_GetById] = GET_BY_ID, [AccessType_GetByIdDirect] = GET_BY_ID, [AccessType_GetPrivateNameById] = GET_BY_ID, [AccessType_InById] = GET_BY_ID,
    [AccessType_DeleteByIdStrict] = GET_BY_ID, [AccessType_DeleteByIdSloppy] = GET_BY_ID,
    [AccessType_GetByIdWithThis] = PLACE(argumentGPR0, returnValueGPR, argumentGPR1, InvalidReg, argumentGPR2, InvalidReg, returnValueGPR, SCRATCH3),
    [AccessType_GetByVal] = GET_BY_VAL, [AccessType_GetPrivateName] = GET_BY_VAL, [AccessType_InByVal] = GET_BY_VAL, [AccessType_HasPrivateName] = GET_BY_VAL, [AccessType_HasPrivateBrand] = GET_BY_VAL,
    [AccessType_GetByValWithThis] = PLACE(argumentGPR0, returnValueGPR, argumentGPR2, argumentGPR1, argumentGPR3, argumentGPR4, returnValueGPR, SCRATCH5),
    [AccessType_PutByIdStrict] = PUT_BY_ID, [AccessType_PutByIdSloppy] = PUT_BY_ID, [AccessType_PutByIdDirectStrict] = PUT_BY_ID, [AccessType_PutByIdDirectSloppy] = PUT_BY_ID,
    [AccessType_DefinePrivateNameById] = PUT_BY_ID, [AccessType_SetPrivateNameById] = PUT_BY_ID,
    [AccessType_PutByValStrict] = PUT_BY_VAL, [AccessType_PutByValSloppy] = PUT_BY_VAL, [AccessType_PutByValDirectStrict] = PUT_BY_VAL, [AccessType_PutByValDirectSloppy] = PUT_BY_VAL,
    [AccessType_DefinePrivateNameByVal] = PUT_BY_VAL, [AccessType_SetPrivateNameByVal] = PUT_BY_VAL,
    [AccessType_DeleteByValStrict] = DELETE_BY_VAL, [AccessType_DeleteByValSloppy] = DELETE_BY_VAL,
    [AccessType_CheckPrivateBrand] = PRIVATE_BRAND, [AccessType_SetPrivateBrand] = PRIVATE_BRAND,
    [AccessType_InstanceOf] = PLACE(argumentGPR0, returnValueGPR, argumentGPR1, InvalidReg, argumentGPR2, InvalidReg, returnValueGPR, SCRATCH3),
};
