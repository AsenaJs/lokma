#include <elf.h>
#include <stddef.h>
#include <stdint.h>

#include "unzstd.c"

/// The start of a packed executable: this program, the parts of the compressed one, and a trailer. It reserves the
/// addresses that the program was linked for, decodes the parts straight into them, on several threads, and hands over to
/// the dynamic linker. No libc and no second file: /proc/self/exe stays the packed file, so `process.execPath` names it.
///
/// Between the starter and the trailer stand a number of 64 bits and that many program headers of the program, a number
/// of 64 bits and that many `Chunk`s, and one zstd frame a chunk in the same order. The trailer is four numbers of 64
/// bits: the size of all this, where the program starts, where its program headers lie and `PACK_MARK`.
/// `src/lokma/pack/lib.rs` writes it.
#define PACK_MARK 0x324b50414d4b4f4cull
#define PACK_TRAILER 32
#define PACK_PARTS 128
#define PACK_CHUNKS 4096
#define PACK_MOST (1ull << 31)
#define PACK_PAGE 4096ull
#define PACK_THREADS 8
#define PACK_STACK (256 * 1024)
#define PACK_FILTERED 1

enum { SYS_READ = 0, SYS_WRITE = 1, SYS_OPEN = 2, SYS_CLOSE = 3, SYS_LSEEK = 8, SYS_MMAP = 9, SYS_MPROTECT = 10, SYS_MUNMAP = 11, SYS_PREAD = 17, SYS_CLONE = 56, SYS_EXIT = 60, SYS_FUTEX = 202, SYS_AFFINITY = 204 };

#define PACK_CLONE_VM 0x100
#define PACK_CLONE_FS 0x200
#define PACK_CLONE_FILES 0x400
#define PACK_CLONE_SIGHAND 0x800
#define PACK_CLONE_THREAD 0x10000
#define PACK_CLONE_SYSVSEM 0x40000
#define PACK_CLONE_PARENT_SETTID 0x100000
#define PACK_CLONE_CHILD_CLEARTID 0x200000

#define PACK_MAP_PRIVATE 0x02
#define PACK_MAP_FIXED 0x10
#define PACK_MAP_ANONYMOUS 0x20
#define PACK_MAP_NORESERVE 0x4000
#define PACK_MAP_POPULATE 0x8000
#define PACK_MAP_FIXED_NOREPLACE 0x100000

static long call(long number, long a, long b, long c, long d, long e, long f)
{
    register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return result;
}

static _Noreturn void fail(const char *why)
{
    size_t length = 0;
    while (why[length])
        length++;
    call(SYS_WRITE, 2, (long)"cannot unpack this program: ", 28, 0, 0, 0);
    call(SYS_WRITE, 2, (long)why, length, 0, 0, 0);
    call(SYS_WRITE, 2, (long)"\n", 1, 0, 0, 0);
    call(SYS_EXIT, 127, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}

void *memcpy(void *to, const void *from, size_t size)
{
    void *result = to;
    __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(size) : : "memory");
    return result;
}

void *memset(void *to, int byte, size_t size)
{
    void *result = to;
    __asm__ volatile("rep stosb" : "+D"(to), "+c"(size) : "a"(byte) : "memory");
    return result;
}

static void *map(uint64_t at, size_t size, int protection, int flags, int file, long offset)
{
    long result = call(SYS_MMAP, at, size, protection, flags, file, offset);
    if (result < 0 && result > -4096)
        fail("mmap was refused");
    return (void *)result;
}

typedef unsigned char Bytes __attribute__((vector_size(16)));

static inline unsigned opcodes(const uint8_t *at)
{
    Bytes bytes;
    __builtin_memcpy(&bytes, at, 16);
    __typeof__(bytes == bytes) hit = (bytes == 0xe8) | (bytes == 0xe9) | (bytes == 0x0f);
    return __builtin_ia32_pmovmskb128((__attribute__((vector_size(16))) char)hit);
}

/// The other direction of the filter in `src/lokma/pack/lib.rs`: the target of each near call and jump is a distance
/// again. Sixteen bytes at a time are asked whether one of them can begin such an instruction.
static void distances_back(uint8_t *data, uint32_t size)
{
    for (uint32_t i = 0; i + 6 < size;) {
        if (i + 16 <= size) {
            unsigned found = opcodes(data + i);
            if (!found) {
                i += 16;
                continue;
            }
            i += __builtin_ctz(found);
            if (i + 6 >= size)
                break;
        }
        uint32_t skip = data[i] == 0xe8 || data[i] == 0xe9 ? 1 : data[i] == 0x0f && (data[i + 1] & 0xf0) == 0x80 ? 2 : 0;
        if (!skip) {
            i++;
            continue;
        }
        uint32_t at = i + skip, value;
        __builtin_memcpy(&value, data + at, 4);
        value = __builtin_bswap32(value);
        if (value < size)
            value -= at;
        else if (value >= -at)
            value += size;
        __builtin_memcpy(data + at, &value, 4);
        i = at + 4;
    }
}

static int protection_of(uint32_t flags)
{
    return (flags & PF_R ? 1 : 0) | (flags & PF_W ? 2 : 0) | (flags & PF_X ? 4 : 0);
}

static uint64_t page_below(uint64_t at)
{
    return at & -PACK_PAGE;
}

static uint64_t page_above(uint64_t at)
{
    return (at + PACK_PAGE - 1) & -PACK_PAGE;
}

/// Loads the dynamic linker that the program names, as the kernel would. The last page of its data is zero up to its end:
/// the linker takes its first memory from there and expects it to be clear.
static uint64_t open_linker(const char *path, uint64_t *base)
{
    long file = call(SYS_OPEN, (long)path, 0, 0, 0, 0, 0);
    uint8_t head[4096];
    if (file < 0 || call(SYS_READ, file, (long)head, sizeof(head), 0, 0, 0) < (long)sizeof(Elf64_Ehdr))
        fail("the dynamic linker cannot be read");
    const Elf64_Ehdr *elf = (const Elf64_Ehdr *)head;
    const Elf64_Phdr *part = (const Elf64_Phdr *)(head + elf->e_phoff);
    uint64_t end = 0;
    for (int i = 0; i < elf->e_phnum; i++)
        if (part[i].p_type == PT_LOAD && part[i].p_vaddr + part[i].p_memsz > end)
            end = part[i].p_vaddr + part[i].p_memsz;
    uint8_t *at = map(0, page_above(end), 0, PACK_MAP_PRIVATE | PACK_MAP_ANONYMOUS, -1, 0);
    for (int i = 0; i < elf->e_phnum; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        uint64_t start = page_below(part[i].p_vaddr), skipped = part[i].p_vaddr - start;
        uint64_t in_file = part[i].p_filesz + skipped, in_memory = part[i].p_memsz + skipped;
        if (in_file)
            map((uint64_t)at + start, in_file, protection_of(part[i].p_flags), PACK_MAP_PRIVATE | PACK_MAP_FIXED, file, part[i].p_offset - skipped);
        uint64_t mapped = page_above(in_file);
        if (in_memory > in_file && (part[i].p_flags & PF_W))
            memset(at + start + in_file, 0, mapped - in_file);
        if (in_memory > mapped)
            map((uint64_t)at + start + mapped, in_memory - mapped, protection_of(part[i].p_flags), PACK_MAP_PRIVATE | PACK_MAP_FIXED | PACK_MAP_ANONYMOUS, -1, 0);
    }
    call(SYS_CLOSE, file, 0, 0, 0, 0, 0);
    *base = (uint64_t)at;
    return (uint64_t)at + elf->e_entry;
}

typedef struct {
    uint64_t at;
    uint32_t plain, packed, flags, zero;
} Chunk;

/// What the threads that unpack share. `next` is the first chunk that nobody has taken, `broken` is set if one did not
/// decode.
typedef struct {
    const Chunk *chunk;
    const uint8_t *frame[PACK_CHUNKS];
    uint32_t chunks, next;
    int broken;
} Work;

typedef struct {
    Work *work;
    Unzstd *state;
    int tid;
} Worker;

static Work work;

static void unpack_chunks(Worker *worker)
{
    Work *shared = worker->work;
    for (;;) {
        uint32_t i = __atomic_fetch_add(&shared->next, 1, __ATOMIC_RELAXED);
        if (i >= shared->chunks)
            return;
        const Chunk *chunk = &shared->chunk[i];
        uint8_t *to = (uint8_t *)chunk->at;
        if (!unzstd(worker->state, shared->frame[i], chunk->packed, to, chunk->plain))
            __atomic_store_n(&shared->broken, 1, __ATOMIC_RELAXED);
        else if (chunk->flags & PACK_FILTERED)
            distances_back(to, chunk->plain);
    }
}

/// A thread that runs `unpack_chunks` and ends. The kernel clears `worker->tid` when it is gone.
static long spawn(Worker *worker, uint8_t *stack_top)
{
    const long flags = PACK_CLONE_VM | PACK_CLONE_FS | PACK_CLONE_FILES | PACK_CLONE_SIGHAND | PACK_CLONE_THREAD | PACK_CLONE_SYSVSEM | PACK_CLONE_PARENT_SETTID | PACK_CLONE_CHILD_CLEARTID;
    uint64_t *top = (uint64_t *)((uint64_t)stack_top & -16);
    *--top = (uint64_t)worker;
    *--top = (uint64_t)unpack_chunks;
    register long r10 __asm__("r10") = (long)&worker->tid, r8 __asm__("r8") = 0;
    long result;
    __asm__ volatile(
        "syscall\n"
        "test %%rax, %%rax\n"
        "jnz 1f\n"
        "pop %%rax\n"
        "pop %%rdi\n"
        "call *%%rax\n"
        "mov $60, %%eax\n"
        "xor %%edi, %%edi\n"
        "syscall\n"
        "1:\n"
        : "=a"(result)
        : "a"((long)SYS_CLONE), "D"(flags), "S"(top), "d"(&worker->tid), "r"(r10), "r"(r8)
        : "rcx", "r11", "memory");
    return result;
}

static unsigned processors(void)
{
    uint64_t set[16];
    long size = call(SYS_AFFINITY, 0, sizeof(set), (long)set, 0, 0, 0);
    unsigned count = 0;
    for (long i = 0; i < size / 8; i++)
        count += __builtin_popcountll(set[i]);
    return count ? count : 1;
}

/// Decodes all chunks, with one thread a processor and no more than there are chunks. A thread that the system refuses
/// is work for the others.
static void unpack_all(void)
{
    unsigned count = processors();
    if (count > PACK_THREADS)
        count = PACK_THREADS;
    if (count > work.chunks)
        count = work.chunks;
    if (!count)
        return;
    size_t state = page_above(sizeof(Unzstd)), each = state + PACK_STACK;
    uint8_t *room = map(0, count * each, 3, PACK_MAP_PRIVATE | PACK_MAP_ANONYMOUS, -1, 0);
    Worker worker[PACK_THREADS];
    for (unsigned i = 0; i < count; i++)
        worker[i] = (Worker){ &work, (Unzstd *)(room + i * each), 0 };
    for (unsigned i = 1; i < count; i++)
        if (spawn(&worker[i], room + (i + 1) * each) < 0)
            worker[i].tid = 0;
    unpack_chunks(&worker[0]);
    for (unsigned i = 1; i < count; i++) {
        int tid;
        while ((tid = __atomic_load_n(&worker[i].tid, __ATOMIC_ACQUIRE)))
            call(SYS_FUTEX, (long)&worker[i].tid, 0, tid, 0, 0, 0);
    }
    call(SYS_MUNMAP, (long)room, count * each, 0, 0, 0, 0);
}

/// Reserves the addresses of the program and makes its segments writable.
static void reserve(const Elf64_Phdr *part, int parts, uint64_t *low, uint64_t *high)
{
    *low = ~0ull;
    *high = 0;
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        if (page_below(part[i].p_vaddr) < *low)
            *low = page_below(part[i].p_vaddr);
        if (page_above(part[i].p_vaddr + part[i].p_memsz) > *high)
            *high = page_above(part[i].p_vaddr + part[i].p_memsz);
    }
    if (*low >= *high || *high - *low > PACK_MOST * 2)
        fail("it is damaged");
    map(*low, *high - *low, 0, PACK_MAP_PRIVATE | PACK_MAP_ANONYMOUS | PACK_MAP_NORESERVE | PACK_MAP_FIXED_NOREPLACE, -1, 0);
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        uint64_t from = page_below(part[i].p_vaddr), to = page_above(part[i].p_vaddr + part[i].p_memsz);
        if (call(SYS_MPROTECT, from, to - from, 3, 0, 0, 0))
            fail("mprotect was refused");
    }
}

static void protect(const Elf64_Phdr *part, int parts)
{
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        uint64_t from = page_below(part[i].p_vaddr), to = page_above(part[i].p_vaddr + part[i].p_memsz);
        if (call(SYS_MPROTECT, from, to - from, protection_of(part[i].p_flags), 0, 0, 0))
            fail("memory that holds code cannot be made executable");
    }
}

/// Whether the `size` bytes at `at` are file bytes of one segment, which are the only ones that a chunk may write.
static int in_segment(const Elf64_Phdr *part, int parts, uint64_t at, uint64_t size)
{
    for (int i = 0; i < parts; i++)
        if (part[i].p_type == PT_LOAD && part[i].p_filesz <= part[i].p_memsz && size <= part[i].p_filesz && at >= part[i].p_vaddr && at - part[i].p_vaddr <= part[i].p_filesz - size)
            return 1;
    return 0;
}

/// The next `size` bytes at `*from`, which is moved behind them.
static const uint8_t *take(const uint8_t **from, const uint8_t *end, size_t size)
{
    const uint8_t *here = *from;
    if (size > (size_t)(end - here))
        fail("it is damaged");
    *from += size;
    return here;
}

__attribute__((used)) uint64_t start(long *stack)
{
    long file = call(SYS_OPEN, (long)"/proc/self/exe", 0, 0, 0, 0, 0);
    if (file < 0)
        fail("/proc/self/exe cannot be opened");
    long length = call(SYS_LSEEK, file, 0, 2, 0, 0, 0);
    uint64_t trailer[4];
    if (length < PACK_TRAILER || call(SYS_PREAD, file, (long)trailer, PACK_TRAILER, length - PACK_TRAILER, 0, 0) != PACK_TRAILER || trailer[3] != PACK_MARK || trailer[0] > (uint64_t)length - PACK_TRAILER)
        fail("it is damaged or cut off");
    const uint8_t *packed_file = map(0, length, 1, PACK_MAP_PRIVATE | PACK_MAP_POPULATE, file, 0);
    call(SYS_CLOSE, file, 0, 0, 0, 0, 0);
    const uint8_t *end = packed_file + length - PACK_TRAILER, *from = end - trailer[0];
    uint64_t parts, chunks, low, high, base = 0, entry = trailer[1], program_entry = trailer[1], headers = trailer[2];
    Elf64_Phdr part[PACK_PARTS];
    memcpy(&parts, take(&from, end, 8), 8);
    if (parts > PACK_PARTS)
        fail("it is damaged");
    memcpy(part, take(&from, end, parts * sizeof(Elf64_Phdr)), parts * sizeof(Elf64_Phdr));
    memcpy(&chunks, take(&from, end, 8), 8);
    if (chunks > PACK_CHUNKS)
        fail("it is damaged");
    work.chunk = (const Chunk *)take(&from, end, chunks * sizeof(Chunk));
    work.chunks = chunks;
    reserve(part, parts, &low, &high);
    for (uint64_t i = 0; i < chunks; i++) {
        if (work.chunk[i].at < low || work.chunk[i].plain > high - low || work.chunk[i].at > high - work.chunk[i].plain || !in_segment(part, parts, work.chunk[i].at, work.chunk[i].plain))
            fail("it is damaged");
        work.frame[i] = take(&from, end, work.chunk[i].packed);
    }
    unpack_all();
    if (work.broken)
        fail("it is damaged");
    call(SYS_MUNMAP, (long)packed_file, length, 0, 0, 0, 0);
    protect(part, parts);
    const char *linker = 0;
    for (uint64_t i = 0; i < parts; i++)
        if (part[i].p_type == PT_INTERP)
            linker = (const char *)part[i].p_vaddr;
    if (linker)
        entry = open_linker(linker, &base);

    long *at = stack + 1 + *stack + 1;
    while (*at++) {
    }
    for (; *at; at += 2) {
        if (*at == AT_PHDR)
            at[1] = headers;
        else if (*at == AT_PHNUM)
            at[1] = parts;
        else if (*at == AT_ENTRY)
            at[1] = program_entry;
        else if (*at == AT_BASE)
            at[1] = base;
    }
    return entry;
}

__asm__(".globl _start\n_start:\n mov %rsp, %rdi\n mov %rsp, %rbx\n and $-16, %rsp\n call start\n mov %rbx, %rsp\n xor %edx, %edx\n jmp *%rax\n");
