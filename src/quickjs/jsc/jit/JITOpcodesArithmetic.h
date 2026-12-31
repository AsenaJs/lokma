/// Our own declarations for the port.
/// Arithmetic and comparisons: which of the instructions of Baseline's arithmetic are written, and how. Held by Baseline's arithmetic; JITOpcodeList.h puts the lists together. Whoever writes an instruction takes it out of ..._MISSING.
#ifndef LOKMA_JIT_OPCODES_ARITHMETIC_H
#define LOKMA_JIT_OPCODES_ARITHMETIC_H
#define JIT_ARITHMETIC_EMIT(V) V(below) V(beloweq) V(jbelow) V(jbeloweq) V(eq_null) V(neq_null) V(jeq_null) V(jneq_null) V(jeq_ptr) V(jneq_ptr)
#define JIT_ARITHMETIC_EMIT_WITH_SLOW(V) \
    V(add) V(sub) V(mul) V(negate) V(bitand) V(bitor) V(bitxor) V(lshift) V(less) V(lesseq) V(greater) V(greatereq) V(jless) V(jlesseq) V(jgreater) V(jgreatereq) V(jnless) V(jnlesseq) \
    V(jngreater) V(jngreatereq) V(eq) V(neq) V(jeq) V(jneq) V(jstricteq) V(jnstricteq)
#define JIT_ARITHMETIC_EMIT_WITH_SLOW_PATH(V) V(div) V(mod) V(pow) V(inc) V(dec) V(bitnot) V(rshift) V(urshift) V(unsigned) V(to_number) V(to_numeric) V(stricteq) V(nstricteq)
#define JIT_ARITHMETIC_SLOW_PATH_ONLY(V)
#define JIT_ARITHMETIC_MISSING(V)
#endif
