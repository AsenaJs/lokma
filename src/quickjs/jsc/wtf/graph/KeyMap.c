#include "wtf_graph.h"

static uint32_t KeyMap_bucket(uint64_t hash, uint32_t capacity)
{
    return (uint32_t)(hash ^ (hash >> 32)) & (capacity - 1);
}

static void KeyMap_link(KeyMap *m, uint32_t at)
{
    uint32_t bucket = KeyMap_bucket(m->entries[at].hash, m->capacity);
    m->index[(size_t)m->capacity + at] = m->index[bucket];
    m->index[bucket] = at + 1;
}

KeyMapEntry *KeyMap_find(const KeyMap *m, uint64_t hash, const void *key)
{
    if (!m->size)
        return NULL;
    uint32_t link = m->index[KeyMap_bucket(hash, m->capacity)];
    while (link) {
        KeyMapEntry *entry = &m->entries[link - 1];
        if (entry->hash == hash && m->equal(entry->key, key))
            return entry;
        link = m->index[(size_t)m->capacity + link - 1];
    }
    return NULL;
}

static size_t KeyMap_bytes(uint32_t capacity)
{
    return capacity * (sizeof(KeyMapEntry) + 2 * sizeof(uint32_t));
}

static void KeyMap_grow(Arena *arena, KeyMap *m)
{
    if (m->capacity > UINT32_MAX / 2)
        __builtin_trap();
    uint32_t capacity = m->capacity ? 2 * m->capacity : 8;
    KeyMapEntry *entries = Arena_allocate(arena, KeyMap_bytes(capacity));
    if (m->entries) {
        memcpy(entries, m->entries, m->size * sizeof *entries);
        Arena_giveBack(arena, m->entries, KeyMap_bytes(m->capacity));
    }
    m->entries = entries;
    m->capacity = capacity;
    m->index = (uint32_t *)(entries + capacity);
    for (uint32_t i = 0; i < m->size; i++)
        KeyMap_link(m, i);
}

KeyMapEntry *KeyMap_add(Arena *arena, KeyMap *m, uint64_t hash, const void *key, bool *is_new)
{
    KeyMapEntry *entry = KeyMap_find(m, hash, key);
    if (is_new)
        *is_new = !entry;
    if (entry)
        return entry;
    if (m->size == m->capacity)
        KeyMap_grow(arena, m);
    entry = &m->entries[m->size];
    *entry = (KeyMapEntry){ .hash = hash, .key = key };
    KeyMap_link(m, m->size++);
    return entry;
}

void KeyMap_remove(KeyMap *m, KeyMapEntry *entry)
{
    for (uint32_t i = 0; i < m->size; i++)
        m->index[KeyMap_bucket(m->entries[i].hash, m->capacity)] = 0;
    m->size--;
    memmove(entry, entry + 1, (m->entries + m->size - entry) * sizeof *entry);
    for (uint32_t i = 0; i < m->size; i++)
        KeyMap_link(m, i);
}
