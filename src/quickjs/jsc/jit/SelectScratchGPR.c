/// After JavaScriptCore jit/AssemblyHelpers.h (BSD, two clauses).
#include "AssemblyHelpers.h"
#include <stdlib.h>

GPRReg selectScratchGPR(RegisterSet preserved)
{
#if defined(__x86_64__) || defined(_M_X64)
    enum { numberOfTemporaries = 8 };
#else
    enum { numberOfTemporaries = 16 };
#endif
    for (uint32_t i = 0; i < numberOfTemporaries; i++) {
        GPRReg reg = GPRInfo_toRegister(i);
        if (!RegisterSet_contains(preserved, reg))
            return reg;
    }
    abort();
}
