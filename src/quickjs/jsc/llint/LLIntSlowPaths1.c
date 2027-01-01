/// The slow ways of the comparisons and of the jumps that compare, after llint/LLIntSlowPaths.cpp (two-clause BSD).
#include "../runtime/CommonSlowPaths.h"

#define COMPARISON(name, operator) \
    SLOW_PATH(llint_slow_path_##name) { BEGIN(); RETURN_BOOLEAN(operator(globalObject, OPERAND(1), OPERAND(2))); }
COMPARISON(less, jsLess)
COMPARISON(lesseq, jsLessEq)
COMPARISON(greater, jsGreater)
COMPARISON(greatereq, jsGreaterEq)
#undef COMPARISON

/// The condition is worked out before anybody asks for an exception: -1 is one, and then nobody looks at it.
#define JUMP(name, condition) \
    SLOW_PATH(llint_slow_path_##name) { BEGIN(); JSValue left = OPERAND(0), right = OPERAND(1); BRANCH(condition); }
JUMP(jless, jsLess(globalObject, left, right))
JUMP(jlesseq, jsLessEq(globalObject, left, right))
JUMP(jgreater, jsGreater(globalObject, left, right))
JUMP(jgreatereq, jsGreaterEq(globalObject, left, right))
JUMP(jnless, !jsLess(globalObject, left, right))
JUMP(jnlesseq, !jsLessEq(globalObject, left, right))
JUMP(jngreater, !jsGreater(globalObject, left, right))
JUMP(jngreatereq, !jsGreaterEq(globalObject, left, right))
JUMP(jeq, JSValue_equal(globalObject, left, right))
JUMP(jneq, !JSValue_equal(globalObject, left, right))
JUMP(jstricteq, JSValue_strictEqual(globalObject, left, right))
JUMP(jnstricteq, !JSValue_strictEqual(globalObject, left, right))
#undef JUMP
