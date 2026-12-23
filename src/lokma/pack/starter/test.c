#include <stdio.h>
#include <stdlib.h>
#include "unzstd.c"

int main(int argc, char **argv)
{
    FILE *packed = fopen(argv[1], "rb"), *plain = fopen(argv[2], "rb");
    static uint8_t in[1 << 27], want[1 << 27], out[(1 << 27) + 64];
    size_t in_size = fread(in, 1, sizeof(in) - 64, packed), want_size = fread(want, 1, sizeof(want), plain);
    if (!unzstd(in, in_size, out, want_size))
        return 1;
    return __builtin_memcmp(out, want, want_size) != 0;
}
