/// The memory of a plan, of our own: what fastMalloc is to JavaScriptCore's compilers, with one owner that gives all of it back. Under AddressSanitizer each allocation keeps a poisoned
/// zone behind it, so that a write past its end is reported although the blocks are large.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "wtf.h"

#if defined(__SANITIZE_ADDRESS__)
#define LOKMA_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define LOKMA_ASAN 1
#endif
#endif

#ifdef LOKMA_ASAN
#include <sanitizer/asan_interface.h>
enum { redzone = 16 };
#define poison(p, n) __asan_poison_memory_region((p), (n))
#define unpoison(p, n) __asan_unpoison_memory_region((p), (n))
#else
enum { redzone = 0 };
#define poison(p, n) ((void)0)
#define unpoison(p, n) ((void)0)
#endif

enum { alignment = 16, firstBlockSize = 4096, largestBlockSize = 65536 };

struct ArenaBlock {
    ArenaBlock *next;
    size_t size;
    _Alignas(alignment) char data[];
};

_Noreturn void crashBecauseMemoryIsExhausted(const char *what)
{
    static const char head[] = "lokma: out of memory: ";
    ssize_t ignored = write(2, head, sizeof head - 1);
    ignored = write(2, what, strlen(what));
    ignored = write(2, "\n", 1);
    (void)ignored;
    abort();
}

static ArenaBlock *newBlock(Arena *arena, ArenaBlock **list, size_t size)
{
    ArenaBlock *block = calloc(1, sizeof(ArenaBlock) + size);
    if (!block)
        crashBecauseMemoryIsExhausted("memory of a compile");
    block->size = size;
    block->next = *list;
    *list = block;
    arena->bytes += sizeof(ArenaBlock) + size;
    poison(block->data, size);
    return block;
}

static size_t roundedSize(size_t size)
{
    if (!size)
        return alignment;
    if (size > SIZE_MAX / 2)
        crashBecauseMemoryIsExhausted("an allocation of a compile is too large");
    return (size + alignment - 1) & ~(size_t)(alignment - 1);
}

void Arena_begin(Arena *arena) { *arena = (Arena){ 0 }; }

void *Arena_allocate(Arena *arena, size_t size)
{
    size_t taken = roundedSize(size) + redzone;
    char *result;
    if (arena->next && taken <= (size_t)(arena->end - arena->next)) {
        arena->current = arena->blocks;
        result = arena->next;
        arena->next += taken;
    } else {
        size_t blockSize = firstBlockSize;
        if (arena->next) {
            size_t current = (size_t)(arena->end - (char *)arena->blocks->data);
            blockSize = current < largestBlockSize ? current * 2 : largestBlockSize;
        }
        if (arena->isSmall || taken > blockSize / 4) {
            arena->current = NULL;
            result = newBlock(arena, &arena->ownBlocks, taken)->data;
        } else {
            ArenaBlock *block = newBlock(arena, &arena->blocks, blockSize);
            arena->current = block;
            result = block->data;
            arena->next = result + taken;
            arena->end = result + blockSize;
        }
    }
    unpoison(result, size);
    return result;
}

bool Arena_extend(Arena *arena, void *data, size_t oldSize, size_t newSize)
{
    if (redzone > 0 || !data || !arena->current)
        return false;
    size_t oldTaken = roundedSize(oldSize);
    size_t newTaken = roundedSize(newSize);
    if ((uintptr_t)data + oldTaken != (uintptr_t)arena->next || newTaken > (size_t)(arena->end - (char *)data))
        return false;
    if (newTaken <= oldTaken)
        return true;
    arena->next = (char *)data + newTaken;
    return true;
}

static void freeBlock(ArenaBlock *block)
{
    unpoison(block->data, block->size);
    free(block);
}

void Arena_giveBack(Arena *arena, void *data, size_t size)
{
    if (!data)
        return;
    size_t taken = roundedSize(size) + redzone;
    if (arena->isSmall || taken > firstBlockSize / 4) {
        for (ArenaBlock **link = &arena->ownBlocks; *link; link = &(*link)->next) {
            ArenaBlock *block = *link;
            if (block->data != data)
                continue;
            *link = block->next;
            arena->bytes -= sizeof(ArenaBlock) + block->size;
            freeBlock(block);
            return;
        }
    }
    poison(data, taken);
}

static void freeAll(ArenaBlock *block)
{
    while (block) {
        ArenaBlock *next = block->next;
        freeBlock(block);
        block = next;
    }
}

void Arena_end(Arena *arena)
{
    freeAll(arena->ownBlocks);
    freeAll(arena->blocks);
    *arena = (Arena){ 0 };
}
