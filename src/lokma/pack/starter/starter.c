#include <elf.h>
#include <stddef.h>
#include <stdint.h>

#include "unzstd.c"

/// The start of a packed executable: this program, the compressed one behind it, and a trailer. It unpacks to the
/// addresses that the program was linked for and hands over to the dynamic linker. No libc and no second file:
/// /proc/self/exe stays the packed file, so `process.execPath` names it.
///
/// The trailer is four numbers of 64 bits: the size of the compressed bytes, the size of the program, zero and
/// `PACK_MARK`. `src/lokma/pack/lib.rs` writes it.
#define PACK_MARK 0x314b50414d4b4f4cull
#define PACK_TRAILER 32
#define PACK_MOST (1ull << 31)
#define PACK_PARTS 128
#define PACK_PAGE 4096ull

enum { SYS_READ = 0, SYS_WRITE = 1, SYS_OPEN = 2, SYS_CLOSE = 3, SYS_LSEEK = 8, SYS_MMAP = 9, SYS_MPROTECT = 10, SYS_MUNMAP = 11, SYS_PREAD = 17, SYS_EXIT = 60 };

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

/// The other direction of the filter in `src/lokma/pack/lib.rs`: the target of each near call and jump is a distance
/// again.
static void distances_back(uint8_t *data, uint32_t size)
{
    for (uint32_t i = 0; i + 6 < size; i++) {
        uint32_t skip = data[i] == 0xe8 || data[i] == 0xe9 ? 1 : data[i] == 0x0f && (data[i + 1] & 0xf0) == 0x80 ? 2 : 0;
        if (!skip)
            continue;
        uint32_t at = i + skip, value;
        __builtin_memcpy(&value, data + at, 4);
        value = __builtin_bswap32(value);
        if (value < size)
            value -= at;
        else if (value >= -at)
            value += size;
        __builtin_memcpy(data + at, &value, 4);
        i = at + 3;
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

/// Copies the segments of `image` to the addresses that they were linked for, and lets go of the image as it goes.
static void place(uint8_t *image, size_t image_size, const Elf64_Phdr *part, int parts)
{
    uint64_t low = ~0ull, high = 0;
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        if (page_below(part[i].p_vaddr) < low)
            low = page_below(part[i].p_vaddr);
        if (page_above(part[i].p_vaddr + part[i].p_memsz) > high)
            high = page_above(part[i].p_vaddr + part[i].p_memsz);
    }
    map(low, high - low, 0, PACK_MAP_PRIVATE | PACK_MAP_ANONYMOUS | PACK_MAP_NORESERVE | PACK_MAP_FIXED_NOREPLACE, -1, 0);
    uint64_t given_back = 0;
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        uint64_t from = page_below(part[i].p_vaddr), to = page_above(part[i].p_vaddr + part[i].p_memsz);
        if (call(SYS_MPROTECT, from, to - from, 3, 0, 0, 0))
            fail("mprotect was refused");
        if (part[i].p_offset + part[i].p_filesz > image_size)
            fail("it is damaged");
        memcpy((void *)part[i].p_vaddr, image + part[i].p_offset, part[i].p_filesz);
        uint64_t used = page_below(part[i].p_offset + part[i].p_filesz);
        if (used > given_back) {
            call(SYS_MUNMAP, (long)(image + given_back), used - given_back, 0, 0, 0, 0);
            given_back = used;
        }
    }
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type != PT_LOAD)
            continue;
        uint64_t from = page_below(part[i].p_vaddr), to = page_above(part[i].p_vaddr + part[i].p_memsz);
        if (call(SYS_MPROTECT, from, to - from, protection_of(part[i].p_flags), 0, 0, 0))
            fail("memory that holds code cannot be made executable");
    }
    if (page_above(image_size + 64) > given_back)
        call(SYS_MUNMAP, (long)(image + given_back), page_above(image_size + 64) - given_back, 0, 0, 0, 0);
}

__attribute__((used)) uint64_t start(long *stack)
{
    long file = call(SYS_OPEN, (long)"/proc/self/exe", 0, 0, 0, 0, 0);
    if (file < 0)
        fail("/proc/self/exe cannot be opened");
    long length = call(SYS_LSEEK, file, 0, 2, 0, 0, 0);
    uint64_t trailer[4];
    if (length < PACK_TRAILER || call(SYS_PREAD, file, (long)trailer, PACK_TRAILER, length - PACK_TRAILER, 0, 0) != PACK_TRAILER || trailer[3] != PACK_MARK || trailer[0] > (uint64_t)length - PACK_TRAILER || trailer[1] > PACK_MOST)
        fail("it is damaged or cut off");
    size_t packed_size = trailer[0], image_size = trailer[1];
    const uint8_t *packed_file = map(0, length, 1, PACK_MAP_PRIVATE | PACK_MAP_POPULATE, file, 0);
    call(SYS_CLOSE, file, 0, 0, 0, 0, 0);
    uint8_t *image = map(0, image_size + 64, 3, PACK_MAP_PRIVATE | PACK_MAP_ANONYMOUS | PACK_MAP_POPULATE, -1, 0);
    if (!unzstd(packed_file + length - PACK_TRAILER - packed_size, packed_size, image, image_size))
        fail("it is damaged");
    call(SYS_MUNMAP, (long)packed_file, length, 0, 0, 0, 0);
    distances_back(image, image_size);

    const Elf64_Ehdr *elf = (const Elf64_Ehdr *)image;
    int parts = elf->e_phnum;
    uint64_t entry = elf->e_entry, headers_offset = elf->e_phoff, program_entry = elf->e_entry, headers = 0, base = 0;
    Elf64_Phdr part[PACK_PARTS];
    if (parts > PACK_PARTS || headers_offset + parts * sizeof(Elf64_Phdr) > image_size)
        fail("it is damaged");
    memcpy(part, image + headers_offset, parts * sizeof(Elf64_Phdr));
    char linker[256];
    linker[0] = 0;
    for (int i = 0; i < parts; i++) {
        if (part[i].p_type == PT_INTERP && part[i].p_filesz < sizeof(linker)) {
            memcpy(linker, image + part[i].p_offset, part[i].p_filesz);
            linker[part[i].p_filesz] = 0;
        }
        if (part[i].p_type == PT_LOAD && part[i].p_offset <= headers_offset && headers_offset < part[i].p_offset + part[i].p_filesz)
            headers = part[i].p_vaddr + headers_offset - part[i].p_offset;
    }
    place(image, image_size, part, parts);
    if (linker[0])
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
