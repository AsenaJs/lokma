#include <stdio.h>
#include <stdlib.h>
#include "unzstd.c"

int main(int argc, char **argv)
{
    FILE *packed = fopen(argv[1], "rb"), *plain = fopen(argv[2], "rb");
    static uint8_t in[1 << 27], want[1 << 27];
    static Unzstd state;
    size_t in_size = fread(in, 1, sizeof(in) - 64, packed), want_size = fread(want, 1, sizeof(want), plain);
    uint8_t *out = malloc(want_size ? want_size : 1);
    if (!out || !unzstd(&state, in, in_size, out, want_size))
        return 1;
    int differs = __builtin_memcmp(out, want, want_size) != 0;
    free(out);
    return differs;
}
