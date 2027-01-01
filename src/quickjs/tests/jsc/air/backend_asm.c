#if defined(__x86_64__) || defined(_M_X64)
#include "jsc/assembler/X86Assembler.c"
#else
#include "jsc/assembler/ARM64Assembler.c"
#endif
