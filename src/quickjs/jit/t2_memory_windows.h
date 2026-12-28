/// Windows on x64: one reservation, code first. Pages of code are committed when they are written for the first time.
///
/// Whoever walks the stack there needs a table that says how far the stack pointer moved, or a crash report ends at the first frame of code.
/// Every piece that calls something moves it by T2_FRAME, so one entry describes the whole region. In a piece that calls nothing, or before
/// the stack pointer has moved, the entry is wrong: a walk that begins exactly there does not find the callers.

typedef struct T2Unwind {
    RUNTIME_FUNCTION function;
    uint8_t version, prologue_size, code_count, frame_register;
    uint8_t code_offset, code;
    uint16_t padding;
} T2Unwind;

enum { T2_UNWIND_VERSION = 1, T2_UNWIND_ALLOC_SMALL = 2 };
_Static_assert(T2_FRAME % 8 == 0 && T2_FRAME >= 8 && T2_FRAME <= 128, "this frame needs another unwind code");

/// Free addresses within reach, below the program and above it.
static uint8_t *t2_memory_close_to(uintptr_t home, size_t size)
{
    uintptr_t step = (T2_REACH >> 6) + 1, reach = T2_REACH - T2_REACH / 8 - step, middle = home - home % step;
    uint8_t *at;

    for (uintptr_t away = size; away < reach && away < middle; away += step)
        if ((at = VirtualAlloc((void *)(middle - away), size, MEM_RESERVE, PAGE_NOACCESS)))
            return at;
    for (uintptr_t away = step; away < reach - size; away += step)
        if ((at = VirtualAlloc((void *)(middle + away), size, MEM_RESERVE, PAGE_NOACCESS)))
            return at;
    return NULL;
}

static bool t2_memory_protect(const T2Memory *memory, uint8_t *at, size_t size, DWORD rights)
{
    size_t before = (uintptr_t)at % memory->page;
    DWORD old;
    return VirtualProtect(at - before, before + size, rights, &old);
}

static bool t2_memory_write(const T2Memory *memory, uint8_t *at, size_t size)
{
    size_t before = (uintptr_t)at % memory->page;
    return VirtualAlloc(at - before, before + size, MEM_COMMIT, PAGE_READWRITE) && t2_memory_protect(memory, at, size, PAGE_READWRITE);
}

static bool t2_memory_run(const T2Memory *memory, uint8_t *at, size_t size)
{
    return t2_memory_protect(memory, at, size, PAGE_EXECUTE_READ) && FlushInstructionCache(GetCurrentProcess(), at, size);
}

static bool t2_memory_get(T2Memory *memory, uintptr_t home, size_t code_size, size_t data_size)
{
    SYSTEM_INFO system;
    size_t size;
    uint8_t *at;
    T2Unwind *unwind;

    GetSystemInfo(&system);
    size = code_size + data_size + system.dwAllocationGranularity;
    size_t returns;
    bool searches = t2_begin_near_search(size, &returns);
    at = searches ? t2_memory_close_to(home, size) : NULL;
    if (at && searches)
        t2_end_near_search(size, returns, true);
    if (!at) {
        at = VirtualAlloc(NULL, size, MEM_RESERVE, PAGE_NOACCESS);
        if (at && searches)
            t2_end_near_search(size, returns, false);
    }
    if (!at)
        return false;
    *memory = (T2Memory){ .code = at, .data = at + code_size, .code_size = code_size, .data_size = data_size, .page = system.dwPageSize };
    unwind = (T2Unwind *)(at + code_size + data_size);
    if (!VirtualAlloc(memory->data, data_size + sizeof(T2Unwind), MEM_COMMIT, PAGE_READWRITE) || !t2_memory_write(memory, at, 1) || !t2_memory_run(memory, at, 1))
        goto fail;
    *unwind = (T2Unwind){
        .function = { .BeginAddress = 0, .EndAddress = code_size, .UnwindData = (uint8_t *)&unwind->version - at },
        .version = T2_UNWIND_VERSION,
        .code_count = 1,
        .code = T2_UNWIND_ALLOC_SMALL | (T2_FRAME - 8) / 8 << 4,
    };
    if (!RtlAddFunctionTable(&unwind->function, 1, (uintptr_t)at))
        goto fail;
    memory->handle = &unwind->function;
    return true;
fail:
    VirtualFree(at, 0, MEM_RELEASE);
    *memory = (T2Memory){ 0 };
    return false;
}

static bool t2_memory_put(const T2Memory *memory, uint8_t *at, const uint8_t *from, size_t size)
{
    if (!t2_memory_write(memory, at, size))
        return false;
    memcpy(at, from, size);
    if (!t2_memory_run(memory, at, size))
        abort();
    return true;
}

static void t2_memory_give_back(T2Memory *memory)
{
    RtlDeleteFunctionTable(memory->handle);
    VirtualFree(memory->code, 0, MEM_RELEASE);
}
