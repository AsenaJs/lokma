#include "options.h"
#include <assert.h>

int main(int argc, char **argv)
{
    (void)argv;
    if (argc == 1) {
        assert(Options.useB3TailDup);
        assert(Options.maxB3TailDupBlockSize == 3);
        assert(Options.maxB3TailDupBlockSuccessors == 3);
        assert(Options.defaultB3OptLevel == 2);
        assert(Options.useJIT && Options.useGenerationalGC);
    } else {
        assert(!Options.useB3TailDup);
        assert(Options.maxB3TailDupBlockSize == 7);
        assert(Options.maxB3TailDupBlockSuccessors == 9);
    }
    Options.maxB3TailDupBlockSize = 11;
    assert(Options.maxB3TailDupBlockSize == 11);
}
