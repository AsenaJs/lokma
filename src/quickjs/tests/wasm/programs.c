/// Programs that clang makes a module of: `prepare.ts` compiles this file for wasm32, `../wasm.c` and `speed.js` run it. No C library is there.
#include <stdint.h>
#include <stddef.h>

#define EXPORT(name) __attribute__((export_name(#name))) name
#define IMPORT(name) __attribute__((import_module("host"), import_name(#name))) name

extern int IMPORT(add_one)(int);
extern unsigned char __heap_base;

void *memcpy(void *to, const void *from, size_t size)
{
    unsigned char *a = to;
    const unsigned char *b = from;
    while (size--)
        *a++ = *b++;
    return to;
}

void *memset(void *to, int value, size_t size)
{
    unsigned char *a = to;
    while (size--)
        *a++ = value;
    return to;
}

/// How many steps the Collatz sequences of the numbers below `n` take: nothing but integers.
uint32_t EXPORT(collatz)(uint32_t n)
{
    uint32_t steps = 0;
    for (uint32_t i = 1; i < n; i++)
        for (uint32_t x = i; x != 1; steps++)
            x = x & 1 ? 3 * x + 1 : x / 2;
    return steps;
}

uint32_t EXPORT(primes)(uint32_t n)
{
    unsigned char *sieve = &__heap_base;
    uint32_t count = 0;
    size_t have = __builtin_wasm_memory_size(0) * 65536, need = (size_t)sieve + n;
    if (need > have && __builtin_wasm_memory_grow(0, (need - have + 65535) / 65536) == (size_t)-1)
        return 0;
    memset(sieve, 1, n);
    for (uint32_t i = 2; i < n; i++) {
        if (!sieve[i])
            continue;
        count++;
        for (uint64_t j = (uint64_t)i * i; j < n; j += i)
            sieve[j] = 0;
    }
    return count;
}

/// Points of the Mandelbrot set: nothing but floats.
uint32_t EXPORT(mandelbrot)(uint32_t size, uint32_t rounds)
{
    uint32_t inside = 0;
    for (uint32_t row = 0; row < size; row++) {
        for (uint32_t column = 0; column < size; column++) {
            double a = 3.0 * column / size - 2.0, b = 2.0 * row / size - 1.0, x = 0, y = 0;
            uint32_t round = 0;
            while (round < rounds && x * x + y * y < 4.0) {
                double t = x * x - y * y + a;
                y = 2 * x * y + b;
                x = t;
                round++;
            }
            inside += round == rounds;
        }
    }
    return inside;
}

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
static unsigned char message[65536 + 128];
static uint32_t digest[8];

static uint32_t rotate(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}

static void sha256_block(const unsigned char *bytes)
{
    uint32_t w[64], s[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)bytes[4 * i] << 24 | bytes[4 * i + 1] << 16 | bytes[4 * i + 2] << 8 | bytes[4 * i + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ w[i - 2] >> 10);
    for (int i = 0; i < 8; i++)
        s[i] = digest[i];
    for (int i = 0; i < 64; i++) {
        uint32_t t = s[7] + (rotate(s[4], 6) ^ rotate(s[4], 11) ^ rotate(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
        uint32_t u = (rotate(s[0], 2) ^ rotate(s[0], 13) ^ rotate(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        s[7] = s[6], s[6] = s[5], s[5] = s[4], s[4] = s[3] + t, s[3] = s[2], s[2] = s[1], s[1] = s[0], s[0] = t + u;
    }
    for (int i = 0; i < 8; i++)
        digest[i] += s[i];
}

/// Where a script writes the text for `sha256`, and where it finds the 32 bytes.
unsigned char *EXPORT(message_at)(void) { return message; }
uint32_t *EXPORT(digest_at)(void) { return digest; }

void EXPORT(sha256)(uint32_t size, uint32_t times)
{
    while (times--) {
        static const uint32_t start[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
        uint64_t bits = (uint64_t)size * 8;
        uint32_t end = size;
        memcpy(digest, start, sizeof(digest));
        message[end++] = 0x80;
        while (end % 64 != 56)
            message[end++] = 0;
        for (int i = 7; i >= 0; i--)
            message[end++] = bits >> (8 * i);
        for (uint32_t at = 0; at < end; at += 64)
            sha256_block(message + at);
    }
}

uint32_t EXPORT(fib)(uint32_t n)
{
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

uint32_t EXPORT(deep)(uint32_t n)
{
    volatile uint32_t here = n;
    return n ? deep(n - 1) + (here != 0) : 0;
}

static int twice(int x) { return 2 * x; }
static int square(int x) { return x * x; }
static int negative(int x) { return -x; }
static int (*const works[])(int) = { twice, square, negative, add_one };

/// Calls through a table, one of them out to the host.
int EXPORT(apply)(int which, int x)
{
    return works[which & 3](x);
}

int EXPORT(choose)(int x)
{
    switch (x) {
    case 0: return 10;
    case 1: return 21;
    case 2: return 35;
    case 3: return 41;
    case 5: return 57;
    case 8: return 83;
    default: return -1;
    }
}

int64_t EXPORT(divide)(int64_t a, int64_t b) { return a / b; }
float EXPORT(half)(float x) { return x / 2; }
void EXPORT(forever)(void) { for (volatile int i = 0;; i++); }

static float left[16384], right[16384];
static unsigned char pixels[65536], gray[16384];

/// Loops that clang makes vectors of when it may: a scalar product, and a picture without its colours.
float EXPORT(product)(uint32_t times)
{
    float sum = 0;
    for (uint32_t i = 0; i < 16384; i++) {
        left[i] = i % 13;
        right[i] = i % 7;
    }
    while (times--) {
        float lanes[4] = { 0 };
        for (uint32_t i = 0; i < 16384; i += 4)
            for (int lane = 0; lane < 4; lane++)
                lanes[lane] += left[i + lane] * right[i + lane];
        sum += lanes[0] + lanes[1] + lanes[2] + lanes[3];
    }
    return sum;
}

uint32_t EXPORT(picture)(uint32_t times)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < sizeof(pixels); i++)
        pixels[i] = i * 31;
    while (times--) {
        for (uint32_t i = 0; i < sizeof(gray); i++)
            gray[i] = (pixels[4 * i] * 77 + pixels[4 * i + 1] * 150 + pixels[4 * i + 2] * 29) >> 8;
        for (uint32_t i = 0; i < sizeof(gray); i++)
            sum += gray[i];
        pixels[times % sizeof(pixels)]++;
    }
    return sum;
}
