#if defined(__x86_64__) || defined(_M_X64)
#include "jsc/assembler/MacroAssemblerX86_64.c"
#else
#include "jsc/assembler/MacroAssemblerARM64.c"
#endif
