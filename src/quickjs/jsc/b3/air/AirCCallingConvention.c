/// JavaScriptCore: b3/air/AirCCallingConvention.cpp (BSD, two clauses). Written anew in C. ArgumentValueList and computeCCallArguments are not here: only WebAssembly and a test ask for them.
#include "AirCCallingConvention.h"

Width Air_cCallArgumentRegisterWidth(B3Type type)
{
    Air_check(type != B3_Void && !B3Type_isTuple(type), "a type without a width");
    return type == B3_Int32 || type == B3_Float ? Width32 : type == B3_V128 ? Width128 : Width64;
}

static AirArg marshallCCallArgument(uint32_t *gpArgumentCount, uint32_t *fpArgumentCount, uint32_t *stackOffset, B3Type type)
{
    static const Reg gprs[] = {
        argumentGPR0, argumentGPR1, argumentGPR2, argumentGPR3, argumentGPR4, argumentGPR5,
#if !defined(__x86_64__) && !defined(_M_X64)
        argumentGPR6, argumentGPR7,
#endif
    };
    enum { numberOfArgumentFPRs = 8 };
    _Static_assert(sizeof gprs / sizeof *gprs == NUMBER_OF_ARGUMENT_REGISTERS, "all argument registers");
    if (B3Type_isInt(type)) {
        if (*gpArgumentCount < NUMBER_OF_ARGUMENT_REGISTERS)
            return AirArg_tmp(AirTmp_fromReg(gprs[(*gpArgumentCount)++]));
    } else if (*fpArgumentCount < numberOfArgumentFPRs)
        return AirArg_tmp(AirTmp_fromReg((Reg)(firstFPRIndex + (*fpArgumentCount)++)));
#if defined(__APPLE__) && defined(__aarch64__)
    uint32_t slotSize = 1u << Air_cCallArgumentRegisterWidth(type);
#else
    uint32_t slotSize = 8;
#endif
    *stackOffset = (*stackOffset + slotSize - 1) / slotSize * slotSize;
    AirArg result = AirArg_callArg((int32_t)*stackOffset);
    *stackOffset += slotSize;
    return result;
}

uint32_t Air_computeCCallingConvention(AirCode *c, B3CCallValue *call, AirArg *into)
{
    uint32_t gpArgumentCount = 0, fpArgumentCount = 0, stackOffset = 0, count = B3Value_numChildren(&call->base);
    into[0] = AirArg_tmp(AirTmp_fromReg(nonPreservedNonArgumentGPR0));
    for (uint32_t i = 1; i < count; i++)
        into[i] = marshallCCallArgument(&gpArgumentCount, &fpArgumentCount, &stackOffset, B3Value_children(&call->base)[i]->type);
    AirCode_requestCallArgAreaSizeInBytes(c, stackOffset);
    return count;
}

uint32_t Air_cCallResultCount(const AirCode *c, const B3CCallValue *call)
{
    B3Type type = call->base.type;
    if (type == B3_Void)
        return 0;
    if (!B3Type_isTuple(type))
        return 1;
    __auto_type tuple = &c->proc->tuples.data[type & ~(uint32_t)B3_Tuple];
    Air_check(tuple->count == 2 && B3Type_isInt(tuple->types[0]) && tuple->types[1] == B3_Int64, "C gives back two values at most, in general registers");
    return 2;
}

B3Type Air_cCallResultType(const AirCode *c, const B3CCallValue *call, uint32_t index)
{
    Air_check(index < Air_cCallResultCount(c, call), "a result that is not there");
    B3Type type = call->base.type;
    return B3Type_isTuple(type) ? c->proc->tuples.data[type & ~(uint32_t)B3_Tuple].types[index] : type;
}

AirTmp Air_cCallResult(const AirCode *c, const B3CCallValue *call, uint32_t index)
{
    B3Type type = Air_cCallResultType(c, call, index);
    Air_check(type != B3_V128, "C gives back no vector");
    return AirTmp_fromReg(!B3Type_isInt(type) ? returnValueFPR : index ? returnValueGPR2 : returnValueGPR);
}

AirInst Air_buildCCall(AirCode *c, B3Value *origin, const AirArg *arguments, uint32_t count)
{
    enum { inRegisters = 5 + NUMBER_OF_ARGUMENT_REGISTERS + 8 };
    AirArg args[inRegisters] = {
        AirArg_special(AirCode_cCallSpecial(c)), arguments[0], AirArg_tmp(AirTmp_fromReg(returnValueGPR)), AirArg_tmp(AirTmp_fromReg(returnValueGPR2)), AirArg_tmp(AirTmp_fromReg(returnValueFPR)),
    };
    uint32_t numArgs = 5;
    for (uint32_t i = 1; i < count; i++) {
        if (AirArg_isTmp(&arguments[i]))
            args[numArgs++] = arguments[i];
    }
    return AirInst_make(c, Air_Patch, origin, numArgs, args);
}
