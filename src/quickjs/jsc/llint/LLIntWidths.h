/// Our own declarations for the port.
/// Reads LLINT_FILE, a path from this folder, once for each width.
#define LLINT_WIDTH 1
#define LLINT_SUFFIX _narrow
#include LLINT_FILE
#undef LLINT_WIDTH
#undef LLINT_SUFFIX
#define LLINT_WIDTH 2
#define LLINT_SUFFIX _wide16
#include LLINT_FILE
#undef LLINT_WIDTH
#undef LLINT_SUFFIX
#define LLINT_WIDTH 4
#define LLINT_SUFFIX _wide32
#include LLINT_FILE
#undef LLINT_WIDTH
#undef LLINT_SUFFIX
