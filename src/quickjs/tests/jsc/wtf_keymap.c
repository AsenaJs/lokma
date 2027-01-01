#include "wtf_graph.h"

#include <assert.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef KEYMAP_TEST_ARENA
static bool failAllocation;

void *Arena_allocate(Arena *arena, size_t size)
{
    if (failAllocation)
        abort();
    size_t *block = calloc(1, 16 + size);
    assert(block);
    *block = size;
    arena->bytes += size;
    return (char *)block + 16;
}

void Arena_giveBack(Arena *arena, void *data, size_t size)
{
    size_t *block = (size_t *)((char *)data - 16);
    assert(*block == size && arena->bytes >= size);
    arena->bytes -= size;
    free(block);
}
#endif

typedef struct Key { uint64_t prefix, suffix; } Key;

static bool sameKey(const void *a, const void *b)
{
    const Key *x = a, *y = b;
    return x->prefix == y->prefix && x->suffix == y->suffix;
}

static void exercise(Arena *arena, bool collide)
{
    enum { count = 1025 };
    Key keys[count];
    KeyMap map = { .equal = sameKey };
    assert(!KeyMap_find(&map, 0, keys));
    for (uint32_t i = 0; i < count; i++) {
        keys[i] = (Key){ i % 7, i / 7 };
        uint64_t hash = collide ? UINT64_MAX : (uint64_t)i << 32;
        bool fresh = false;
        KeyMapEntry *entry = KeyMap_add(arena, &map, hash, &keys[i], &fresh);
        assert(fresh && entry == map.entries + i && !entry->value);
        entry->value = UINTPTR_MAX - i;
        Key copy = keys[i];
        assert(KeyMap_add(arena, &map, hash, &copy, &fresh) == entry);
        assert(!fresh && entry->key == &keys[i] && entry->value == UINTPTR_MAX - i);
        assert(!KeyMap_find(&map, hash ^ (UINT64_C(1) << 63), &copy));
    }
    while (map.size) {
        uint32_t at = map.size % 3 == 0 ? 0 : map.size % 3 == 1 ? map.size - 1 : map.size / 2;
        KeyMapEntry removed = map.entries[at];
        KeyMap_remove(&map, &map.entries[at]);
        assert(!KeyMap_find(&map, removed.hash, removed.key));
        if (map.size % 64)
            continue;
        const Key *previous = NULL;
        for (uint32_t i = 0; i < map.size; i++) {
            KeyMapEntry *entry = &map.entries[i];
            const Key *key = entry->key;
            assert(!previous || previous < key);
            assert(entry->value == UINTPTR_MAX - (uintptr_t)(key - keys));
            Key copy = *key;
            assert(KeyMap_find(&map, entry->hash, &copy) == entry);
            previous = key;
        }
    }
    assert(!KeyMap_add(arena, &map, 0, keys, NULL)->value);
    assert(KeyMap_find(&map, 0, keys) == map.entries);
#ifdef KEYMAP_TEST_ARENA
    Arena_giveBack(arena, map.entries, arena->bytes);
    assert(!arena->bytes);
#endif
}

int main(void)
{
    Arena arena = { 0 };
#ifdef KEYMAP_TEST_ARENA
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        KeyMap map = { .equal = sameKey };
        Key key = { 0 };
        failAllocation = true;
        KeyMap_add(&arena, &map, 0, &key, NULL);
        _exit(1);
    }
    int status;
    assert(waitpid(child, &status, 0) == child);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
#else
    Arena_begin(&arena);
#endif
    exercise(&arena, true);
    exercise(&arena, false);
#ifndef KEYMAP_TEST_ARENA
    Arena_end(&arena);
#endif
    assert(!arena.bytes);
    return 0;
}
