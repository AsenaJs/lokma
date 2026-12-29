/// The unit back once more, with the writer for arm64. Its code is followed by a simulator (jit2/simulate.h), so a change of the back end is tried for both processors on
/// x64. On arm64 the unit back itself runs this code.
#if defined(__x86_64__) && defined(__linux__)
#define B2_SIMULATES
#include "back.c"
#else
#include "../engine/cutils.h"
#include "../engine/libregexp.h"
bool lre_check_stack_overflow(void *opaque, size_t size) { abort(); }
int lre_check_timeout(void *opaque) { abort(); }
void *lre_realloc(void *opaque, void *block, size_t size) { abort(); }
const uint64_t *lre_hash_key(void *opaque) { abort(); }
int main(void)
{
    puts("0 checks, 0 failures: the unit back runs this code here");
    return 0;
}
#endif
