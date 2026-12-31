/// Where one register of Baseline is found at an exit. After ftl/FTLExitValue.cpp and .h of JavaScriptCore (two-clause BSD).
#include "FTLOSRExit.h"

FTLExitValue FTLExitValue_withLocalsOffset(FTLExitValue v, int32_t offset)
{
    switch ((FTLExitValueKind)v.kind) {
    case FTLExitValue_InJSStack:
    case FTLExitValue_InJSStackAsInt32:
    case FTLExitValue_InJSStackAsInt52:
    case FTLExitValue_InJSStackAsDouble:
        if (VirtualRegister_isLocal(v.place))
            v.place += offset;
        return v;
    case FTLExitValue_Invalid:
    case FTLExitValue_Dead:
    case FTLExitValue_Argument:
    case FTLExitValue_Constant:
    case FTLExitValue_MaterializeNewObject: return v;
    }
    FTL_REQUIRE(false);
    return v;
}

DataFormat FTLExitValue_dataFormat(FTLExitValue v)
{
    switch ((FTLExitValueKind)v.kind) {
    case FTLExitValue_Invalid: break;
    case FTLExitValue_Dead:
    case FTLExitValue_Constant:
    case FTLExitValue_InJSStack:
    case FTLExitValue_MaterializeNewObject: return DataFormatJS;
    case FTLExitValue_Argument: return (DataFormat)v.format;
    case FTLExitValue_InJSStackAsInt32: return DataFormatInt32;
    case FTLExitValue_InJSStackAsInt52: return DataFormatInt52;
    case FTLExitValue_InJSStackAsDouble: return DataFormatDouble;
    }
    FTL_REQUIRE(false);
    return DataFormatNone;
}
