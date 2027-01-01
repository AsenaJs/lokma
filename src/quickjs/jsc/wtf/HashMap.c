/// The maps of a compile, of our own: entries in the order of insertion, and beside them an open table of their places (0 is free, else the place plus 1) of twice the capacity. No order
/// of addresses is ever seen, so two compiles of one function walk alike.
#include "wtf.h"

enum { firstCapacity = 8 };

static uint32_t hashOf(uint64_t key)
{
    key ^= key >> 30;
    key *= 0xbf58476d1ce4e5b9u;
    key ^= key >> 27;
    key *= 0x94d049bb133111ebu;
    return (uint32_t)(key ^ key >> 31);
}

static uint32_t slotOf(const HashMap *m, uint64_t key)
{
    uint32_t mask = m->capacity * 2 - 1;
    uint32_t slot = hashOf(key) & mask;
    while (m->index[slot] && m->entries[m->index[slot] - 1].key != key)
        slot = (slot + 1) & mask;
    return slot;
}

uint64_t *HashMap_find(const HashMap *m, uint64_t key)
{
    if (!m->size)
        return NULL;
    uint32_t place = m->index[slotOf(m, key)];
    return place ? &m->entries[place - 1].value : NULL;
}

static void rehash(Arena *arena, HashMap *m)
{
    if (m->capacity >= 1u << 30)
        crashBecauseMemoryIsExhausted("a hash map of a compile is too large");
    uint32_t capacity = m->capacity ? m->capacity * 2 : firstCapacity;
    void *entries = Arena_allocate(arena, (size_t)capacity * sizeof *m->entries);
    if (m->capacity) {
        memcpy(entries, m->entries, (size_t)m->size * sizeof *m->entries);
        Arena_giveBack(arena, m->entries, (size_t)m->capacity * sizeof *m->entries);
        Arena_giveBack(arena, m->index, (size_t)m->capacity * 2 * sizeof *m->index);
    }
    m->entries = entries;
    m->index = Arena_allocate(arena, (size_t)capacity * 2 * sizeof *m->index);
    m->capacity = capacity;
    for (uint32_t i = 0; i < m->size; i++)
        m->index[slotOf(m, m->entries[i].key)] = i + 1;
}

static bool hasReverseIndex(const HashMap *m) { return m->size < m->capacity / 4; }

static uint64_t *reverseSlot(HashMap *m, uint32_t place)
{
    return &m->entries[m->capacity - place].key;
}

uint64_t *HashMap_add(Arena *arena, HashMap *m, uint64_t key, uint64_t value, bool *is_new)
{
    uint64_t *found = HashMap_find(m, key);
    if (is_new)
        *is_new = !found;
    if (found)
        return found;
    if (m->size == m->capacity)
        rehash(arena, m);
    uint32_t place = m->size++;
    m->entries[place].key = key;
    m->entries[place].value = value;
    uint32_t slot = slotOf(m, key);
    m->index[slot] = place + 1;
    if (hasReverseIndex(m))
        *reverseSlot(m, place + 1) = slot;
    return &m->entries[place].value;
}

bool HashMap_remove(HashMap *m, uint64_t key)
{
    if (!m->size)
        return false;
    uint32_t mask = m->capacity * 2 - 1;
    uint32_t hole = slotOf(m, key);
    uint32_t place = m->index[hole];
    if (!place)
        return false;
    for (uint32_t slot = (hole + 1) & mask; m->index[slot]; slot = (slot + 1) & mask) {
        uint32_t home = hashOf(m->entries[m->index[slot] - 1].key) & mask;
        if (((slot - home) & mask) >= ((slot - hole) & mask)) {
            m->index[hole] = m->index[slot];
            if (hasReverseIndex(m))
                *reverseSlot(m, m->index[hole]) = hole;
            hole = slot;
        }
    }
    m->index[hole] = 0;
    if (hasReverseIndex(m)) {
        for (uint32_t i = place; i < m->size; i++) {
            uint32_t slot = (uint32_t)*reverseSlot(m, i + 1);
            *reverseSlot(m, i) = slot;
            m->index[slot] = i;
            m->entries[i - 1] = m->entries[i];
        }
        m->size--;
        return true;
    }
    memmove(&m->entries[place - 1], &m->entries[place], (size_t)(m->size - place) * sizeof *m->entries);
    m->size--;
    if (place - 1 != m->size || hasReverseIndex(m)) {
        for (uint32_t slot = 0; slot <= mask; slot++) {
            if (m->index[slot] > place)
                m->index[slot]--;
            if (hasReverseIndex(m) && m->index[slot])
                *reverseSlot(m, m->index[slot]) = slot;
        }
    }
    return true;
}
