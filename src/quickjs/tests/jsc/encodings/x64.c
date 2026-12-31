#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "testing.h"
#include "assembler.h"
#include "AirInternal.h"
#include "LinkBuffer.h"
#include "ExecutableAllocator.h"
#include "MacroAssemblerVector.h"

#if defined(__x86_64__) || defined(_M_X64)
#include "X86Assembler.h"

static pthread_rwlock_t featureLock = PTHREAD_RWLOCK_INITIALIZER;

typedef struct FeatureGuard {
    bool locked, hasSaved;
    uint32_t savedMask;
    bool savedBlind;
} FeatureGuard;
static _Thread_local FeatureGuard tlsGuard;

static void releaseGuard(void)
{
    if (tlsGuard.hasSaved) {
        CPUFeatures_mask = tlsGuard.savedMask;
        MacroAssembler_forcedBlinding = tlsGuard.savedBlind;
        tlsGuard.hasSaved = false;
    }
    if (tlsGuard.locked) {
        tlsGuard.locked = false;
        pthread_rwlock_unlock(&featureLock);
    }
}

static void lockRead(void)
{
    pthread_rwlock_rdlock(&featureLock);
    tlsGuard.locked = true;
}

static void lockWrite(void)
{
    pthread_rwlock_wrlock(&featureLock);
    tlsGuard.locked = true;
    tlsGuard.savedMask = CPUFeatures_mask;
    tlsGuard.savedBlind = MacroAssembler_forcedBlinding;
    tlsGuard.hasSaved = true;
}

#undef CHECK
#define CHECK(x) ((x) ? (void)0 : (releaseGuard(), Test_fail(__FILE__, __LINE__, #x)))

static const char *const airOpcodeNames[AirOpcode_count] = {
#define AIR_OPCODE(name, ...) #name,
#include "opcodes.def"
#undef AIR_OPCODE
};

static const char *const gpr64Names[16] = {
    "%rax", "%rcx", "%rdx", "%rbx", "%rsp", "%rbp", "%rsi", "%rdi",
    "%r8", "%r9", "%r10", "%r11", "%r12", "%r13", "%r14", "%r15",
};
static const char *const gpr32Names[16] = {
    "%eax", "%ecx", "%edx", "%ebx", "%esp", "%ebp", "%esi", "%edi",
    "%r8d", "%r9d", "%r10d", "%r11d", "%r12d", "%r13d", "%r14d", "%r15d",
};
static const char *const gpr16Names[16] = {
    "%ax", "%cx", "%dx", "%bx", "%sp", "%bp", "%si", "%di",
    "%r8w", "%r9w", "%r10w", "%r11w", "%r12w", "%r13w", "%r14w", "%r15w",
};
static const char *const gpr8Names[16] = {
    "%al", "%cl", "%dl", "%bl", "%spl", "%bpl", "%sil", "%dil",
    "%r8b", "%r9b", "%r10b", "%r11b", "%r12b", "%r13b", "%r14b", "%r15b",
};
static const char *const condNames[16] = {
    "o", "no", "b", "ae", "e", "ne", "be", "a",
    "s", "ns", "p", "np", "l", "ge", "le", "g",
};

typedef struct ByteBuf {
    char *data;
    size_t size, cap;
} ByteBuf;

static void bufReserve(ByteBuf *b, size_t extra)
{
    if (b->size + extra + 1 <= b->cap)
        return;
    size_t next = b->cap ? b->cap * 2 : 4096;
    while (next < b->size + extra + 1)
        next *= 2;
    char *p = realloc(b->data, next);
    CHECK(p);
    b->data = p;
    b->cap = next;
}

static void bufAppend(ByteBuf *b, const char *s, size_t n)
{
    bufReserve(b, n);
    memcpy(b->data + b->size, s, n);
    b->size += n;
    b->data[b->size] = '\0';
}

static void bufPrintf(ByteBuf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void bufPrintf(ByteBuf *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    CHECK(n >= 0 && (size_t)n < sizeof tmp);
    bufAppend(b, tmp, (size_t)n);
}

static void bufFree(ByteBuf *b)
{
    free(b->data);
    b->data = NULL;
    b->size = b->cap = 0;
}

static int makeTempFile(void)
{
    const char *dir = getenv("TMPDIR");
    if (!dir || !*dir)
        dir = "/tmp";
    char path[512];
    int n = snprintf(path, sizeof path, "%s/lokma-mc-XXXXXX", dir);
    CHECK(n > 0 && (size_t)n < sizeof path);
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    unlink(path);
    return fd;
}

static void writeAll(int fd, const char *data, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0 && errno == EINTR)
            continue;
        CHECK(w > 0);
        off += (size_t)w;
    }
}

static void readAll(int fd, ByteBuf *out)
{
    CHECK(lseek(fd, 0, SEEK_SET) == 0);
    char chunk[4096];
    for (;;) {
        ssize_t r = read(fd, chunk, sizeof chunk);
        if (r < 0 && errno == EINTR)
            continue;
        CHECK(r >= 0);
        if (!r)
            break;
        bufAppend(out, chunk, (size_t)r);
    }
}

static void runLlvmMc(const char *modeFlag, const char *input, size_t inputLen, ByteBuf *stdoutBuf, ByteBuf *stderrBuf)
{
    const char *mc = getenv("LOKMA_LLVM_MC");
    if (!mc || !*mc)
        mc = "llvm-mc";
    int inFd = makeTempFile();
    int outFd = makeTempFile();
    int errFd = makeTempFile();
    writeAll(inFd, input, inputLen);
    CHECK(lseek(inFd, 0, SEEK_SET) == 0);

    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        if (dup2(inFd, STDIN_FILENO) < 0 || dup2(outFd, STDOUT_FILENO) < 0 || dup2(errFd, STDERR_FILENO) < 0)
            _exit(126);
        close(inFd);
        close(outFd);
        close(errFd);
        char *const argv[] = { (char *)mc, (char *)modeFlag, (char *)"--triple=x86_64", (char *)"--show-encoding", NULL };
        execvp(mc, argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0)
        CHECK(errno == EINTR);
    readAll(outFd, stdoutBuf);
    readAll(errFd, stderrBuf);
    close(inFd);
    close(outFd);
    close(errFd);

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || stderrBuf->size > 0) {
        fprintf(stderr, "llvm-mc (%s) failed (status=%d): %s\n", modeFlag, status, stderrBuf->data ? stderrBuf->data : "");
        CHECK(false);
    }
}

typedef struct EncodedCase {
    char label[96];
    char expectedAsm[192];
    uint8_t bytes[128];
    uint32_t len;
    uint32_t expectedLen;
    uint8_t expectedPrefix;
    bool checkPrefix;
    bool hasExpectedAsm;
    bool isNop;
} EncodedCase;

typedef struct Batch {
    EncodedCase *cases;
    uint32_t count, cap;
} Batch;

static void batchInit(Batch *b) { memset(b, 0, sizeof *b); }
static void batchFree(Batch *b)
{
    free(b->cases);
    b->cases = NULL;
    b->count = b->cap = 0;
}

static EncodedCase *batchPush(Batch *b, const char *label, const char *expectedAsm, const uint8_t *bytes, uint32_t len)
{
    CHECK(len > 0 && len <= sizeof(b->cases[0].bytes));
    if (b->count == b->cap) {
        uint32_t next = b->cap ? b->cap * 2 : 128;
        EncodedCase *p = realloc(b->cases, next * sizeof *p);
        CHECK(p);
        b->cases = p;
        b->cap = next;
    }
    EncodedCase *c = &b->cases[b->count++];
    memset(c, 0, sizeof *c);
    snprintf(c->label, sizeof c->label, "%s", label);
    if (expectedAsm && *expectedAsm) {
        CHECK(strlen(expectedAsm) < sizeof c->expectedAsm);
        strcpy(c->expectedAsm, expectedAsm);
        c->hasExpectedAsm = true;
    }
    memcpy(c->bytes, bytes, len);
    c->len = len;
    return c;
}

static EncodedCase *batchCapture(Batch *b, MacroAssembler *jit, const char *label, const char *expectedAsm)
{
    CHECK(jit->buffer.size > 0);
    EncodedCase *c = batchPush(b, label, expectedAsm, jit->buffer.data, jit->buffer.size);
    jit->buffer.size = 0;
    return c;
}

static void normalizeAsmLine(const char *start, const char *end, char *dst, size_t dstCap)
{
    while (start < end && (*start == ' ' || *start == '\t'))
        start++;
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r'))
        end--;
    size_t out = 0;
    bool inSpace = false;
    for (const char *p = start; p < end && out + 1 < dstCap; p++) {
        if (*p == ' ' || *p == '\t') {
            if (!inSpace && out > 0) {
                dst[out++] = ' ';
                inSpace = true;
            }
        } else {
            dst[out++] = *p;
            inSpace = false;
        }
    }
    dst[out] = '\0';
}

static uint32_t parseEncodingBytes(const char *line, const char *lineEnd, uint8_t *outBytes, uint32_t maxBytes)
{
    const char *tag = strstr(line, "# encoding: [");
    if (!tag || tag >= lineEnd)
        return 0;
    const char *p = tag + strlen("# encoding: [");
    uint32_t count = 0;
    while (p < lineEnd && *p != ']') {
        while (p < lineEnd && (*p == ' ' || *p == ',' || *p == '\t'))
            p++;
        if (p >= lineEnd || *p == ']')
            break;
        if (p + 2 < lineEnd && p[0] == '0' && p[1] == 'x') {
            char *endPtr = NULL;
            unsigned long v = strtoul(p, &endPtr, 16);
            CHECK(endPtr > p && v <= 0xff);
            if (outBytes && count < maxBytes)
                outBytes[count] = (uint8_t)v;
            count++;
            p = endPtr;
        } else if (*p >= 'A' && *p <= 'Z') {
            if (outBytes && count < maxBytes)
                outBytes[count] = 0;
            count++;
            while (p < lineEnd && *p != ',' && *p != ']')
                p++;
        } else
            p++;
    }
    return count;
}

typedef struct DecodedEntry {
    char text[512];
    uint32_t byteCount;
} DecodedEntry;

static void parseDisassemblyByHlt(const char *output, DecodedEntry *entries, uint32_t expectedCount)
{
    uint32_t idx = 0;
    memset(entries, 0, expectedCount * sizeof *entries);
    const char *p = output;
    while (*p) {
        const char *nl = strchr(p, '\n');
        const char *lineEnd = nl ? nl : p + strlen(p);
        const char *comment = memchr(p, '#', (size_t)(lineEnd - p));
        const char *textEnd = comment ? comment : lineEnd;
        char norm[256];
        normalizeAsmLine(p, textEnd, norm, sizeof norm);
        if (norm[0] && strcmp(norm, ".text")) {
            if (!strcmp(norm, "hlt")) {
                CHECK(idx < expectedCount);
                idx++;
            } else {
                CHECK(idx < expectedCount);
                DecodedEntry *e = &entries[idx];
                uint32_t nb = parseEncodingBytes(p, lineEnd, NULL, 0);
                CHECK(nb > 0);
                e->byteCount += nb;
                if (e->text[0]) {
                    size_t cur = strlen(e->text);
                    snprintf(e->text + cur, sizeof(e->text) - cur, "; %s", norm);
                } else
                    snprintf(e->text, sizeof(e->text), "%s", norm);
            }
        }
        if (!nl)
            break;
        p = nl + 1;
    }
    CHECK(idx == expectedCount);
}

static void printHex(FILE *f, const uint8_t *bytes, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        fprintf(f, "%s%02x", i ? " " : "", bytes[i]);
}

static bool isAllNopsText(const char *text)
{
    if (!text[0])
        return false;
    const char *p = text;
    while (*p) {
        while (*p == ' ' || *p == ';')
            p++;
        if (!*p)
            break;
        if (strncmp(p, "nop", 3) != 0)
            return false;
        while (*p && *p != ';')
            p++;
    }
    return true;
}

static void verifyBatch(const Batch *b)
{
    CHECK(b->count > 0);
    ByteBuf disInput = { 0 }, disOut = { 0 }, disErr = { 0 };
    for (uint32_t i = 0; i < b->count; i++) {
        const EncodedCase *c = &b->cases[i];
        if (c->expectedLen) {
            if (c->len != c->expectedLen) {
                fprintf(stderr, "FAIL %s: expected length %u, got %u [", c->label, c->expectedLen, c->len);
                printHex(stderr, c->bytes, c->len);
                fprintf(stderr, "]\n");
                CHECK(false);
            }
        }
        if (c->checkPrefix) {
            if (!c->len || c->bytes[0] != c->expectedPrefix) {
                fprintf(stderr, "FAIL %s: expected prefix 0x%02x, got 0x%02x\n", c->label, c->expectedPrefix, c->len ? c->bytes[0] : 0);
                CHECK(false);
            }
        }
        for (uint32_t k = 0; k < c->len; k++)
            bufPrintf(&disInput, "%s0x%02x", k ? " " : "", c->bytes[k]);
        bufAppend(&disInput, "\n0xf4\n", 6);
    }
    runLlvmMc("--disassemble", disInput.data, disInput.size, &disOut, &disErr);
    DecodedEntry *actual = calloc(b->count, sizeof *actual);
    CHECK(actual);
    parseDisassemblyByHlt(disOut.data ? disOut.data : "", actual, b->count);

    for (uint32_t i = 0; i < b->count; i++) {
        if (b->cases[i].isNop) {
            if (!isAllNopsText(actual[i].text) || actual[i].byteCount == 0 || actual[i].byteCount > b->cases[i].len) {
                fprintf(stderr, "FAIL %s: expected NOPs, got \"%s\" (%u bytes) [", b->cases[i].label, actual[i].text, actual[i].byteCount);
                printHex(stderr, b->cases[i].bytes, b->cases[i].len);
                fprintf(stderr, "]\n");
                CHECK(false);
            }
            continue;
        }
        if (actual[i].byteCount != b->cases[i].len || !actual[i].text[0]) {
            fprintf(stderr, "FAIL %s: decoded %u bytes (\"%s\"), emitted %u bytes [", b->cases[i].label, actual[i].byteCount, actual[i].text, b->cases[i].len);
            printHex(stderr, b->cases[i].bytes, b->cases[i].len);
            fprintf(stderr, "]\n");
            CHECK(false);
        }
    }

    uint32_t refCount = 0;
    for (uint32_t i = 0; i < b->count; i++)
        if (b->cases[i].hasExpectedAsm)
            refCount++;

    if (refCount > 0) {
        ByteBuf asmInput = { 0 }, asmOut = { 0 }, asmErr = { 0 };
        for (uint32_t i = 0; i < b->count; i++) {
            if (!b->cases[i].hasExpectedAsm)
                continue;
            bufPrintf(&asmInput, "%s\nhlt\n", b->cases[i].expectedAsm);
        }
        runLlvmMc("--assemble", asmInput.data, asmInput.size, &asmOut, &asmErr);

        ByteBuf refDisInput = { 0 }, refDisOut = { 0 }, refDisErr = { 0 };
        const char *p = asmOut.data ? asmOut.data : "";
        while (*p) {
            const char *nl = strchr(p, '\n');
            const char *lineEnd = nl ? nl : p + strlen(p);
            uint8_t enc[64];
            uint32_t nb = parseEncodingBytes(p, lineEnd, enc, sizeof enc);
            CHECK(nb <= sizeof enc);
            if (nb > 0) {
                for (uint32_t k = 0; k < nb; k++)
                    bufPrintf(&refDisInput, "%s0x%02x", k ? " " : "", enc[k]);
                bufAppend(&refDisInput, "\n", 1);
            }
            if (!nl)
                break;
            p = nl + 1;
        }
        runLlvmMc("--disassemble", refDisInput.data, refDisInput.size, &refDisOut, &refDisErr);
        DecodedEntry *ref = calloc(refCount, sizeof *ref);
        CHECK(ref);
        parseDisassemblyByHlt(refDisOut.data ? refDisOut.data : "", ref, refCount);

        uint32_t r = 0;
        for (uint32_t i = 0; i < b->count; i++) {
            if (!b->cases[i].hasExpectedAsm)
                continue;
            if (strcmp(actual[i].text, ref[r].text) != 0) {
                fprintf(stderr, "FAIL %s:\n  expected asm: %s\n  canonical:    %s\n  actual:       %s\n  bytes:        ",
                    b->cases[i].label, b->cases[i].expectedAsm, ref[r].text, actual[i].text);
                printHex(stderr, b->cases[i].bytes, b->cases[i].len);
                fprintf(stderr, "\n");
                CHECK(false);
            }
            r++;
        }
        free(ref);
        bufFree(&asmInput);
        bufFree(&asmOut);
        bufFree(&asmErr);
        bufFree(&refDisInput);
        bufFree(&refDisOut);
        bufFree(&refDisErr);
    }

    free(actual);
    bufFree(&disInput);
    bufFree(&disOut);
    bufFree(&disErr);
}

static void testRexModrmSib(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);
    char label[96], exp[128];

    for (uint32_t r = 0; r < 16; r++) {
        uint32_t d = (r + 5) & 15;
        X86Assembler_movq_rr(jit, r, d);
        snprintf(label, sizeof label, "movq_rr/%u->%u", r, d);
        snprintf(exp, sizeof exp, "movq %s, %s", gpr64Names[r], gpr64Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movl_rr(jit, r, d);
        snprintf(label, sizeof label, "movl_rr/%u->%u", r, d);
        snprintf(exp, sizeof exp, "movl %s, %s", gpr32Names[r], gpr32Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_xorq_rr(jit, r, d);
        snprintf(label, sizeof label, "xorq_rr/%u->%u", r, d);
        snprintf(exp, sizeof exp, "xorq %s, %s", gpr64Names[r], gpr64Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movsxdq_rr(jit, r, d);
        snprintf(label, sizeof label, "movsxdq_rr/%u->%u", r, d);
        snprintf(exp, sizeof exp, "movslq %s, %s", gpr32Names[r], gpr64Names[d]);
        batchCapture(&batch, jit, label, exp);
    }

    const uint32_t byteRegs[] = { X86_eax, X86_ecx, X86_edx, X86_ebx, X86_esp, X86_ebp, X86_esi, X86_edi, X86_r8, X86_r12, X86_r15 };
    for (uint32_t i = 0; i < sizeof(byteRegs) / sizeof(byteRegs[0]); i++) {
        uint32_t r = byteRegs[i];
        uint32_t d = byteRegs[(i + 3) % (sizeof(byteRegs) / sizeof(byteRegs[0]))];
        X86Assembler_testb_rr(jit, r, d);
        snprintf(label, sizeof label, "testb_rr/%s,%s", gpr8Names[r], gpr8Names[d]);
        snprintf(exp, sizeof exp, "testb %s, %s", gpr8Names[r], gpr8Names[d]);
        EncodedCase *ec = batchCapture(&batch, jit, label, exp);
        if (r >= X86_esp && r < X86_r8 && d < X86_r8) {
            ec->checkPrefix = true;
            ec->expectedPrefix = 0x40;
        }

        X86Assembler_movzbl_rr(jit, r, d);
        snprintf(label, sizeof label, "movzbl_rr/%s->%s", gpr8Names[r], gpr32Names[d]);
        snprintf(exp, sizeof exp, "movzbl %s, %s", gpr8Names[r], gpr32Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movsbl_rr(jit, r, d);
        snprintf(label, sizeof label, "movsbl_rr/%s->%s", gpr8Names[r], gpr32Names[d]);
        snprintf(exp, sizeof exp, "movsbl %s, %s", gpr8Names[r], gpr32Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movsbq_rr(jit, r, d);
        snprintf(label, sizeof label, "movsbq_rr/%s->%s", gpr8Names[r], gpr64Names[d]);
        snprintf(exp, sizeof exp, "movsbq %s, %s", gpr8Names[r], gpr64Names[d]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movb_rm(jit, r, 0, X86_ebp);
        snprintf(label, sizeof label, "movb_rm/%s->(rbp)", gpr8Names[r]);
        snprintf(exp, sizeof exp, "movb %s, (%%rbp)", gpr8Names[r]);
        batchCapture(&batch, jit, label, exp);
    }

    const uint32_t bases[] = { X86_eax, X86_esp, X86_ebp, X86_r8, X86_r12, X86_r13 };
    const int32_t offsets[] = { 0, 1, -1, 127, -128, 128, -129, 0x12345678, INT32_MIN };
    for (uint32_t bi = 0; bi < sizeof(bases) / sizeof(bases[0]); bi++) {
        for (uint32_t oi = 0; oi < sizeof(offsets) / sizeof(offsets[0]); oi++) {
            uint32_t base = bases[bi];
            int32_t off = offsets[oi];
            uint32_t dst = (bi & 1) ? X86_r14 : X86_ecx;
            X86Assembler_movq_mr(jit, off, base, dst);
            snprintf(label, sizeof label, "movq_mr/base=%u/off=%d", base, off);
            if (off == 0)
                snprintf(exp, sizeof exp, "movq (%s), %s", gpr64Names[base], gpr64Names[dst]);
            else
                snprintf(exp, sizeof exp, "movq %d(%s), %s", off, gpr64Names[base], gpr64Names[dst]);
            batchCapture(&batch, jit, label, exp);
        }
    }

    const uint32_t indices[] = { X86_ecx, X86_ebp, X86_r9, X86_r12, X86_r13 };
    for (uint32_t scale = 0; scale < 4; scale++) {
        uint32_t mult = 1u << scale;
        for (uint32_t bi = 0; bi < sizeof(bases) / sizeof(bases[0]); bi++) {
            uint32_t base = bases[bi];
            uint32_t idx = indices[bi % (sizeof(indices) / sizeof(indices[0]))];
            int32_t off = scale == 0 ? 0 : scale == 1 ? -16 : scale == 2 ? 127 : 0x2000;
            X86Assembler_leaq_mxr(jit, off, base, idx, scale, X86_r11);
            snprintf(label, sizeof label, "leaq_mxr/b=%u/i=%u/s=%u/o=%d", base, idx, mult, off);
            if (off == 0)
                snprintf(exp, sizeof exp, "leaq (%s,%s,%u), %%r11", gpr64Names[base], gpr64Names[idx], mult);
            else
                snprintf(exp, sizeof exp, "leaq %d(%s,%s,%u), %%r11", off, gpr64Names[base], gpr64Names[idx], mult);
            batchCapture(&batch, jit, label, exp);
        }
    }

    X86_instruction(jit, X86_W, 0x8b, X86_r10, X86_a(0x12345678));
    batchCapture(&batch, jit, "abs32/movq", "movq 0x12345678, %r10");

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
}

static void testMovesAndExchange(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);

    X86Assembler_testl_rr(jit, X86_r9, X86_ecx);
    batchCapture(&batch, jit, "testl_rr", "testl %r9d, %ecx");
    X86Assembler_testq_rr(jit, X86_r15, X86_r8);
    batchCapture(&batch, jit, "testq_rr", "testq %r15, %r8");
    X86Assembler_testw_rr(jit, X86_esi, X86_r10);
    batchCapture(&batch, jit, "testw_rr", "testw %si, %r10w");
    X86Assembler_cmpl_rr(jit, X86_r11, X86_eax);
    batchCapture(&batch, jit, "cmpl_rr", "cmpl %r11d, %eax");
    X86Assembler_cmpq_rr(jit, X86_r12, X86_r13);
    batchCapture(&batch, jit, "cmpq_rr", "cmpq %r12, %r13");
    X86Assembler_cmpw_rr(jit, X86_edx, X86_r8);
    batchCapture(&batch, jit, "cmpw_rr", "cmpw %dx, %r8w");
    X86Assembler_xorl_rr(jit, X86_r14, X86_r14);
    batchCapture(&batch, jit, "xorl_rr", "xorl %r14d, %r14d");

    X86Assembler_movzwl_rr(jit, X86_r10, X86_eax);
    batchCapture(&batch, jit, "movzwl_rr", "movzwl %r10w, %eax");
    X86Assembler_movswl_rr(jit, X86_edi, X86_r9);
    batchCapture(&batch, jit, "movswl_rr", "movswl %di, %r9d");
    X86Assembler_movswq_rr(jit, X86_r13, X86_r15);
    batchCapture(&batch, jit, "movswq_rr", "movswq %r13w, %r15");

    X86Assembler_movl_mr(jit, 16, X86_esp, X86_r8);
    batchCapture(&batch, jit, "movl_mr", "movl 16(%rsp), %r8d");
    X86Assembler_movl_mxr(jit, -4, X86_r12, X86_r13, TimesFour, X86_eax);
    batchCapture(&batch, jit, "movl_mxr", "movl -4(%r12,%r13,4), %eax");
    X86Assembler_movzbl_mr(jit, 3, X86_edi, X86_r9);
    batchCapture(&batch, jit, "movzbl_mr", "movzbl 3(%rdi), %r9d");
    X86Assembler_movsbl_mr(jit, -8, X86_r13, X86_edx);
    batchCapture(&batch, jit, "movsbl_mr", "movsbl -8(%r13), %edx");
    X86Assembler_movzwl_mr(jit, 0, X86_r12, X86_r11);
    batchCapture(&batch, jit, "movzwl_mr", "movzwl (%r12), %r11d");
    X86Assembler_movswl_mr(jit, 256, X86_ebp, X86_esi);
    batchCapture(&batch, jit, "movswl_mr", "movswl 256(%rbp), %esi");
    X86Assembler_movsbq_mr(jit, 7, X86_r8, X86_r14);
    batchCapture(&batch, jit, "movsbq_mr", "movsbq 7(%r8), %r14");
    X86Assembler_movswq_mr(jit, 14, X86_r9, X86_r15);
    batchCapture(&batch, jit, "movswq_mr", "movswq 14(%r9), %r15");
    X86Assembler_movslq_mr(jit, 20, X86_eax, X86_r10);
    batchCapture(&batch, jit, "movslq_mr", "movslq 20(%rax), %r10");
    X86Assembler_leal_mxr(jit, 12, X86_ecx, X86_edx, TimesEight, X86_r8);
    batchCapture(&batch, jit, "leal_mxr", "leal 12(%rcx,%rdx,8), %r8d");
    X86Assembler_cmpl_mr(jit, 8, X86_esi, X86_r11);
    batchCapture(&batch, jit, "cmpl_mr", "cmpl 8(%rsi), %r11d");
    X86Assembler_cmpq_mr(jit, 32, X86_r12, X86_r15);
    batchCapture(&batch, jit, "cmpq_mr", "cmpq 32(%r12), %r15");

    X86Assembler_movb_rmx(jit, X86_esi, 5, X86_edi, X86_r8, TimesOne);
    batchCapture(&batch, jit, "movb_rmx", "movb %sil, 5(%rdi,%r8,1)");
    X86Assembler_movw_rm(jit, X86_r10, 6, X86_ebp);
    batchCapture(&batch, jit, "movw_rm", "movw %r10w, 6(%rbp)");
    X86Assembler_movl_rmx(jit, X86_r11, 24, X86_esp, X86_ecx, TimesTwo);
    batchCapture(&batch, jit, "movl_rmx", "movl %r11d, 24(%rsp,%rcx,2)");
    X86Assembler_movq_rm(jit, X86_r14, -128, X86_r13);
    batchCapture(&batch, jit, "movq_rm", "movq %r14, -128(%r13)");
    X86Assembler_cmpl_rm(jit, X86_eax, 12, X86_edx);
    batchCapture(&batch, jit, "cmpl_rm", "cmpl %eax, 12(%rdx)");
    X86Assembler_cmpq_rm(jit, X86_r9, 0, X86_r12);
    batchCapture(&batch, jit, "cmpq_rm", "cmpq %r9, (%r12)");

    X86Assembler_movl_i32r(jit, 0x12345678, X86_eax);
    batchCapture(&batch, jit, "movl_i32r/eax", "movl $0x12345678, %eax")->expectedLen = 5;
    X86Assembler_movl_i32r(jit, -42, X86_r15);
    batchCapture(&batch, jit, "movl_i32r/r15", "movl $-42, %r15d")->expectedLen = 6;
    X86Assembler_mov_i32r(jit, -1000, X86_r11);
    batchCapture(&batch, jit, "mov_i32r/r11", "movq $-1000, %r11")->expectedLen = 7;
    X86Assembler_movq_i64r(jit, INT64_C(0x1122334455667788), X86_r12);
    batchCapture(&batch, jit, "movq_i64r/r12", "movabsq $0x1122334455667788, %r12")->expectedLen = 10;

    X86Assembler_movb_i8m(jit, 0x5a, X86_m(X86_edi, 1));
    batchCapture(&batch, jit, "movb_i8m", "movb $0x5a, 1(%rdi)");
    X86Assembler_movw_i16m(jit, 0x1234, X86_m(X86_r12, 2));
    batchCapture(&batch, jit, "movw_i16m", "movw $0x1234, 2(%r12)");
    X86Assembler_movl_i32m(jit, 0x12345678, X86_x(X86_ebp, X86_r9, TimesFour, 8));
    batchCapture(&batch, jit, "movl_i32m", "movl $0x12345678, 8(%rbp,%r9,4)");
    X86Assembler_movq_i32m(jit, -512, X86_m(X86_r13, 0));
    batchCapture(&batch, jit, "movq_i32m", "movq $-512, (%r13)");

    const void *absPtr = (const void *)(uintptr_t)UINT64_C(0x0000123456789abc);
    X86Assembler_movq_mEAX(jit, absPtr);
    batchCapture(&batch, jit, "movq_mEAX", "movabsq 0x123456789abc, %rax")->expectedLen = 10;
    X86Assembler_movq_EAXm(jit, absPtr);
    batchCapture(&batch, jit, "movq_EAXm", "movabsq %rax, 0x123456789abc")->expectedLen = 10;
    X86Assembler_movl_mEAX(jit, absPtr);
    batchCapture(&batch, jit, "movl_mEAX", "movabsl 0x123456789abc, %eax")->expectedLen = 9;
    X86Assembler_movl_EAXm(jit, absPtr);
    batchCapture(&batch, jit, "movl_EAXm", "movabsl %eax, 0x123456789abc")->expectedLen = 9;

    X86Assembler_xchgl_rr(jit, X86_eax, X86_ecx);
    batchCapture(&batch, jit, "xchgl/eax,ecx", "xchgl %ecx, %eax")->expectedLen = 1;
    X86Assembler_xchgl_rr(jit, X86_r8, X86_eax);
    batchCapture(&batch, jit, "xchgl/r8,eax", "xchgl %r8d, %eax")->expectedLen = 2;
    X86Assembler_xchgl_rr(jit, X86_r9, X86_r14);
    batchCapture(&batch, jit, "xchgl/r9,r14", "xchgl %r14d, %r9d");
    X86Assembler_xchgq_rr(jit, X86_eax, X86_r15);
    batchCapture(&batch, jit, "xchgq/rax,r15", "xchgq %r15, %rax")->expectedLen = 2;
    X86Assembler_xchgq_rr(jit, X86_ebx, X86_r12);
    batchCapture(&batch, jit, "xchgq/rbx,r12", "xchgq %r12, %rbx");

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
}

static void testGroup1Alu(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);
    char label[96], exp[128];

    static const char *const opNames[8] = { "add", "or", "adc", "sbb", "and", "sub", "xor", "cmp" };
    static const uint32_t widths[4] = { 8, 16, 32, 64 };
    static const char suffixes[4] = { 'b', 'w', 'l', 'q' };

    for (uint32_t op = 0; op < 8; op++) {
        for (uint32_t wi = 0; wi < 4; wi++) {
            uint32_t w = widths[wi];
            char suf = suffixes[wi];
            const char *srcReg = w == 8 ? gpr8Names[X86_esi] : w == 16 ? gpr16Names[X86_esi] : w == 32 ? gpr32Names[X86_esi] : gpr64Names[X86_esi];
            const char *dstReg = w == 8 ? gpr8Names[X86_r11] : w == 16 ? gpr16Names[X86_r11] : w == 32 ? gpr32Names[X86_r11] : gpr64Names[X86_r11];

            X86Assembler_group1_rm(jit, (X86Group1)op, w, X86_esi, X86_r(X86_r11));
            snprintf(label, sizeof label, "g1_rm/%s%c/reg", opNames[op], suf);
            snprintf(exp, sizeof exp, "%s%c %s, %s", opNames[op], suf, srcReg, dstReg);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_group1_rm(jit, (X86Group1)op, w, X86_esi, X86_m(X86_r12, 8));
            snprintf(label, sizeof label, "g1_rm/%s%c/mem", opNames[op], suf);
            snprintf(exp, sizeof exp, "%s%c %s, 8(%%r12)", opNames[op], suf, srcReg);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_group1_mr(jit, (X86Group1)op, w, X86_x(X86_ebp, X86_r9, TimesFour, -16), X86_r11);
            snprintf(label, sizeof label, "g1_mr/%s%c/idx", opNames[op], suf);
            snprintf(exp, sizeof exp, "%s%c -16(%%rbp,%%r9,4), %s", opNames[op], suf, dstReg);
            batchCapture(&batch, jit, label, exp);

            int32_t immVal = w == 8 ? 19 : w == 16 ? 0x1234 : 0x123456;
            X86Assembler_group1_im(jit, (X86Group1)op, w, immVal, X86_m(X86_edi, 4));
            snprintf(label, sizeof label, "g1_im/%s%c/big", opNames[op], suf);
            snprintf(exp, sizeof exp, "%s%c $%d, 4(%%rdi)", opNames[op], suf, immVal);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_group1_im(jit, (X86Group1)op, w, -7, X86_m(X86_edi, 4));
            snprintf(label, sizeof label, "g1_im/%s%c/i8", opNames[op], suf);
            snprintf(exp, sizeof exp, "%s%c $-7, 4(%%rdi)", opNames[op], suf);
            batchCapture(&batch, jit, label, exp);
        }

        X86Assembler_group1_ir(jit, (X86Group1)op, 32, 127, X86_eax);
        snprintf(label, sizeof label, "g1_ir/%sl/i8/eax", opNames[op]);
        snprintf(exp, sizeof exp, "%sl $127, %%eax", opNames[op]);
        batchCapture(&batch, jit, label, exp)->expectedLen = 3;

        X86Assembler_group1_ir(jit, (X86Group1)op, 32, 0x123456, X86_eax);
        snprintf(label, sizeof label, "g1_ir/%sl/i32/eax", opNames[op]);
        snprintf(exp, sizeof exp, "%sl $0x123456, %%eax", opNames[op]);
        batchCapture(&batch, jit, label, exp)->expectedLen = op == GROUP1_OP_AND ? 6 : 5;

        X86Assembler_group1_ir(jit, (X86Group1)op, 64, -128, X86_r14);
        snprintf(label, sizeof label, "g1_ir/%sq/i8/r14", opNames[op]);
        snprintf(exp, sizeof exp, "%sq $-128, %%r14", opNames[op]);
        batchCapture(&batch, jit, label, exp)->expectedLen = 4;

        X86Assembler_group1_ir(jit, (X86Group1)op, 64, 0x10203040, X86_r14);
        snprintf(label, sizeof label, "g1_ir/%sq/i32/r14", opNames[op]);
        snprintf(exp, sizeof exp, "%sq $0x10203040, %%r14", opNames[op]);
        batchCapture(&batch, jit, label, exp)->expectedLen = 7;
    }

    X86Assembler_cmpl_ir(jit, 42, X86_ecx);
    batchCapture(&batch, jit, "cmpl_ir", "cmpl $42, %ecx");
    X86Assembler_cmpq_ir(jit, 0x443322, X86_r9);
    batchCapture(&batch, jit, "cmpq_ir", "cmpq $0x443322, %r9");
    X86Assembler_cmpb_im(jit, 3, X86_m(X86_esi, 0));
    batchCapture(&batch, jit, "cmpb_im", "cmpb $3, (%rsi)");
    X86Assembler_cmpw_im(jit, 0x555, X86_m(X86_esi, 2));
    batchCapture(&batch, jit, "cmpw_im", "cmpw $0x555, 2(%rsi)");
    X86Assembler_cmpl_im(jit, 0x55555, X86_m(X86_esi, 4));
    batchCapture(&batch, jit, "cmpl_im", "cmpl $0x55555, 4(%rsi)");
    X86Assembler_cmpq_im(jit, -999, X86_m(X86_esi, 8));
    batchCapture(&batch, jit, "cmpq_im", "cmpq $-999, 8(%rsi)");
    X86Assembler_sbbl_ir(jit, 1, X86_r10);
    batchCapture(&batch, jit, "sbbl_ir", "sbbl $1, %r10d");

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
}

static void testGroup2Group3BitCond(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);
    char label[96], exp[128];

    static const X86Group2 g2Ops[5] = { GROUP2_OP_ROL, GROUP2_OP_ROR, GROUP2_OP_SHL, GROUP2_OP_SHR, GROUP2_OP_SAR };
    static const char *const g2Names[5] = { "rol", "ror", "shl", "shr", "sar" };
    static const uint32_t g2Widths[3] = { 16, 32, 64 };
    static const char g2Suf[3] = { 'w', 'l', 'q' };

    for (uint32_t i = 0; i < 5; i++) {
        for (uint32_t wi = 0; wi < 3; wi++) {
            uint32_t w = g2Widths[wi];
            char s = g2Suf[wi];
            const char *reg = w == 16 ? gpr16Names[X86_r10] : w == 32 ? gpr32Names[X86_r10] : gpr64Names[X86_r10];

            X86Assembler_shift_i8r(jit, g2Ops[i], w, 1, X86_r10);
            snprintf(label, sizeof label, "g2/%s%c/1", g2Names[i], s);
            snprintf(exp, sizeof exp, "%s%c $1, %s", g2Names[i], s, reg);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_shift_i8r(jit, g2Ops[i], w, 7, X86_r10);
            snprintf(label, sizeof label, "g2/%s%c/7", g2Names[i], s);
            snprintf(exp, sizeof exp, "%s%c $7, %s", g2Names[i], s, reg);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_shift_CLr(jit, g2Ops[i], w, X86_r10);
            snprintf(label, sizeof label, "g2/%s%c/cl", g2Names[i], s);
            snprintf(exp, sizeof exp, "%s%c %%cl, %s", g2Names[i], s, reg);
            batchCapture(&batch, jit, label, exp);
        }
    }

    static const X86Group3 g3Ops[6] = { GROUP3_OP_NOT, GROUP3_OP_NEG, GROUP3_OP_MUL, GROUP3_OP_IMUL, GROUP3_OP_DIV, GROUP3_OP_IDIV };
    static const char *const g3Names[6] = { "not", "neg", "mul", "imul", "div", "idiv" };
    static const uint32_t g3Widths[4] = { 8, 16, 32, 64 };
    static const char g3Suf[4] = { 'b', 'w', 'l', 'q' };
    for (uint32_t i = 0; i < 6; i++) {
        for (uint32_t wi = 0; wi < 4; wi++) {
            uint32_t w = g3Widths[wi];
            char s = g3Suf[wi];
            const char *reg = w == 8 ? gpr8Names[X86_edi] : w == 16 ? gpr16Names[X86_edi] : w == 32 ? gpr32Names[X86_edi] : gpr64Names[X86_edi];
            X86Assembler_group3(jit, g3Ops[i], w, X86_r(X86_edi));
            snprintf(label, sizeof label, "g3/%s%c/reg", g3Names[i], s);
            snprintf(exp, sizeof exp, "%s%c %s", g3Names[i], s, reg);
            batchCapture(&batch, jit, label, exp);

            X86Assembler_group3(jit, g3Ops[i], w, X86_m(X86_r12, 16));
            snprintf(label, sizeof label, "g3/%s%c/mem", g3Names[i], s);
            snprintf(exp, sizeof exp, "%s%c 16(%%r12)", g3Names[i], s);
            batchCapture(&batch, jit, label, exp);
        }
    }

    X86Assembler_inc(jit, 32, X86_r(X86_r8));
    batchCapture(&batch, jit, "incl/r8", "incl %r8d");
    X86Assembler_inc(jit, 64, X86_m(X86_esp, 8));
    batchCapture(&batch, jit, "incq/mem", "incq 8(%rsp)");
    X86Assembler_dec(jit, 32, X86_m(X86_ebp, -4));
    batchCapture(&batch, jit, "decl/mem", "decl -4(%rbp)");
    X86Assembler_dec(jit, 64, X86_r(X86_r15));
    batchCapture(&batch, jit, "decq/r15", "decq %r15");
    X86Assembler_imul_rmr(jit, 32, X86_m(X86_r13, 0), X86_r9);
    batchCapture(&batch, jit, "imull/mr", "imull (%r13), %r9d");
    X86Assembler_imul_rmr(jit, 64, X86_r(X86_r11), X86_r12);
    batchCapture(&batch, jit, "imulq/rr", "imulq %r11, %r12");
    X86Assembler_imull_i32r(jit, X86_r8, 0x123456, X86_r9);
    batchCapture(&batch, jit, "imull_i32r", "imull $0x123456, %r8d, %r9d");
    X86Assembler_cdq(jit);
    batchCapture(&batch, jit, "cdq", "cltd");
    X86Assembler_cqo(jit);
    batchCapture(&batch, jit, "cqo", "cqto");

    for (uint32_t c = 0; c < 16; c++) {
        X86Assembler_cmovq_rr(jit, (X86Condition)c, X86_r10, X86_r11);
        snprintf(label, sizeof label, "cmovq/%s", condNames[c]);
        snprintf(exp, sizeof exp, "cmov%sq %%r10, %%r11", condNames[c]);
        batchCapture(&batch, jit, label, exp);

        uint32_t dst = (c & 1) ? X86_esi : X86_r12;
        X86Assembler_setCC_r(jit, (X86Condition)c, dst);
        snprintf(label, sizeof label, "set%s/%s", condNames[c], gpr8Names[dst]);
        snprintf(exp, sizeof exp, "set%s %s", condNames[c], gpr8Names[dst]);
        batchCapture(&batch, jit, label, exp);
    }

    X86Assembler_testl_i32r(jit, 0x10203040, X86_eax);
    batchCapture(&batch, jit, "testl_i32r/eax", "testl $0x10203040, %eax")->expectedLen = 5;
    X86Assembler_testl_i32r(jit, 0x10203040, X86_r9);
    batchCapture(&batch, jit, "testl_i32r/r9", "testl $0x10203040, %r9d")->expectedLen = 7;
    X86Assembler_testq_i32r(jit, 0x76543210, X86_eax);
    batchCapture(&batch, jit, "testq_i32r/rax", "testq $0x76543210, %rax")->expectedLen = 6;
    X86Assembler_testq_i32r(jit, -100, X86_r14);
    batchCapture(&batch, jit, "testq_i32r/r14", "testq $-100, %r14")->expectedLen = 7;
    X86Assembler_testb_i8r(jit, 0x55, X86_eax);
    batchCapture(&batch, jit, "testb_i8r/al", "testb $0x55, %al")->expectedLen = 2;
    X86Assembler_testb_i8r(jit, 0x55, X86_esp);
    EncodedCase *tSpl = batchCapture(&batch, jit, "testb_i8r/spl", "testb $0x55, %spl");
    tSpl->checkPrefix = true;
    tSpl->expectedPrefix = 0x40;
    X86Assembler_testb_im(jit, 0x0f, X86_m(X86_edi, 1));
    batchCapture(&batch, jit, "testb_im", "testb $0x0f, 1(%rdi)");
    X86Assembler_testw_im(jit, 0x0ff0, X86_m(X86_edi, 2));
    batchCapture(&batch, jit, "testw_im", "testw $0x0ff0, 2(%rdi)");
    X86Assembler_testl_i32m(jit, 0x123456, X86_m(X86_r12, 4));
    batchCapture(&batch, jit, "testl_i32m", "testl $0x123456, 4(%r12)");
    X86Assembler_testq_i32m(jit, 0x123456, X86_m(X86_r13, 8));
    batchCapture(&batch, jit, "testq_i32m", "testq $0x123456, 8(%r13)");

    X86Assembler_bt_i8(jit, 32, 17, X86_r(X86_r8));
    batchCapture(&batch, jit, "btl_i8/r", "btl $17, %r8d");
    X86Assembler_bt_i8(jit, 64, 53, X86_m(X86_ebp, 8));
    batchCapture(&batch, jit, "btq_i8/m", "btq $53, 8(%rbp)");
    X86Assembler_bt_rr(jit, 32, X86_ecx, X86_r9);
    batchCapture(&batch, jit, "btl_rr", "btl %ecx, %r9d");
    X86Assembler_bt_rr(jit, 64, X86_r10, X86_r15);
    batchCapture(&batch, jit, "btq_rr", "btq %r10, %r15");
    X86Assembler_bswap_r(jit, 32, X86_eax);
    batchCapture(&batch, jit, "bswapl/eax", "bswapl %eax");
    X86Assembler_bswap_r(jit, 32, X86_r11);
    batchCapture(&batch, jit, "bswapl/r11", "bswapl %r11d");
    X86Assembler_bswap_r(jit, 64, X86_r14);
    batchCapture(&batch, jit, "bswapq/r14", "bswapq %r14");

    static const char *const bcNames[5] = { "lzcnt", "tzcnt", "popcnt", "bsr", "bsf" };
    for (uint32_t op = 0; op < 5; op++) {
        X86Assembler_bitCount(jit, (X86BitCount)op, 32, X86_r(X86_r9), X86_r10);
        snprintf(label, sizeof label, "bc/%sl/rr", bcNames[op]);
        snprintf(exp, sizeof exp, "%sl %%r9d, %%r10d", bcNames[op]);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_bitCount(jit, (X86BitCount)op, 64, X86_m(X86_r12, 16), X86_r15);
        snprintf(label, sizeof label, "bc/%sq/mr", bcNames[op]);
        snprintf(exp, sizeof exp, "%sq 16(%%r12), %%r15", bcNames[op]);
        batchCapture(&batch, jit, label, exp);
    }

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
}

static void testAtomicsControlAndNops(void *a, void *b)
{
    (void)a, (void)b;
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);
    char label[96], exp[128];

    static const uint32_t widths[4] = { 8, 16, 32, 64 };
    static const char suf[4] = { 'b', 'w', 'l', 'q' };
    for (uint32_t wi = 0; wi < 4; wi++) {
        uint32_t w = widths[wi];
        const char *reg = w == 8 ? gpr8Names[X86_esi] : w == 16 ? gpr16Names[X86_esi] : w == 32 ? gpr32Names[X86_esi] : gpr64Names[X86_esi];

        X86Assembler_lock(jit);
        X86Assembler_xadd_rm(jit, w, X86_esi, X86_m(X86_r12, 8));
        snprintf(label, sizeof label, "lock_xadd%c", suf[wi]);
        snprintf(exp, sizeof exp, "lock\nxadd%c %s, 8(%%r12)", suf[wi], reg);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_lock(jit);
        X86Assembler_cmpxchg_rm(jit, w, X86_esi, X86_x(X86_ebp, X86_r9, TimesFour, 0));
        snprintf(label, sizeof label, "lock_cmpxchg%c", suf[wi]);
        snprintf(exp, sizeof exp, "lock\ncmpxchg%c %s, (%%rbp,%%r9,4)", suf[wi], reg);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_xchg_rm(jit, w, X86_esi, X86_m(X86_r13, 0));
        snprintf(label, sizeof label, "xchg%c_rm", suf[wi]);
        snprintf(exp, sizeof exp, "xchg%c %s, (%%r13)", suf[wi], reg);
        batchCapture(&batch, jit, label, exp);
    }

    X86Assembler_push_r(jit, X86_ebp);
    batchCapture(&batch, jit, "push/rbp", "pushq %rbp");
    X86Assembler_push_r(jit, X86_r15);
    batchCapture(&batch, jit, "push/r15", "pushq %r15");
    X86Assembler_pop_r(jit, X86_r12);
    batchCapture(&batch, jit, "pop/r12", "popq %r12");
    X86Assembler_push_i32(jit, 0x123456);
    batchCapture(&batch, jit, "push/i32", "pushq $0x123456");
    X86Assembler_push_m(jit, 16, X86_esp);
    batchCapture(&batch, jit, "push/m", "pushq 16(%rsp)");
    X86Assembler_pop_m(jit, -8, X86_ebp);
    batchCapture(&batch, jit, "pop/m", "popq -8(%rbp)");

    X86Assembler_call(jit);
    batchCapture(&batch, jit, "call_rel", "callq 0");
    X86Assembler_call_r(jit, X86_r11);
    batchCapture(&batch, jit, "call_r", "callq *%r11");
    X86Assembler_call_m(jit, 24, X86_r12);
    batchCapture(&batch, jit, "call_m", "callq *24(%r12)");
    X86Assembler_jmp(jit);
    batchCapture(&batch, jit, "jmp_rel", "jmp 0");
    X86Assembler_jmp_r(jit, X86_r14);
    batchCapture(&batch, jit, "jmp_r", "jmpq *%r14");
    X86Assembler_jmp_m(jit, X86_x(X86_edi, X86_r9, TimesEight, 0));
    batchCapture(&batch, jit, "jmp_m", "jmpq *(%rdi,%r9,8)");

    for (uint32_t c = 0; c < 16; c++) {
        X86Assembler_jCC(jit, (X86Condition)c);
        snprintf(label, sizeof label, "j%s", condNames[c]);
        snprintf(exp, sizeof exp, "j%s 0", condNames[c]);
        batchCapture(&batch, jit, label, exp)->expectedLen = 6;
    }

    X86Assembler_ret(jit);
    batchCapture(&batch, jit, "ret", "retq");
    X86Assembler_int3(jit);
    batchCapture(&batch, jit, "int3", "int3");
    X86Assembler_nop(jit);
    batchCapture(&batch, jit, "nop", "nop");
    X86Assembler_ud2(jit);
    batchCapture(&batch, jit, "ud2", "ud2");

    for (uint32_t n = 1; n <= 24; n++) {
        uint8_t nops[32];
        memset(nops, 0xcc, sizeof nops);
        X86Assembler_fillNops(nops, n);
        CHECK(nops[n] == 0xcc);
        snprintf(label, sizeof label, "fillNops/%u", n);
        EncodedCase *nc = batchPush(&batch, label, NULL, nops, n);
        nc->expectedLen = n;
        nc->isNop = true;
    }

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
}

static void testSse2AvxVexAndVectors(void *a, void *b)
{
    (void)a, (void)b;
    lockRead();
    Arena arena;
    Arena_begin(&arena);
    MacroAssembler *jit = MacroAssembler_new(&arena);
    Batch batch;
    batchInit(&batch);
    char label[96], exp[128];

    for (int vex = 0; vex <= 1; vex++) {
        const char *vp = vex ? "v" : "";
        X86Assembler_movsd_mr(jit, vex, X86_m(X86_r12, 8), 9);
        snprintf(label, sizeof label, "%smovsd_mr", vp);
        snprintf(exp, sizeof exp, "%smovsd 8(%%r12), %%xmm9", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movsd_rm(jit, vex, 11, X86_m(X86_ebp, -16));
        snprintf(label, sizeof label, "%smovsd_rm", vp);
        snprintf(exp, sizeof exp, "%smovsd %%xmm11, -16(%%rbp)", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movss_mr(jit, vex, X86_x(X86_edi, X86_r9, TimesFour, 4), 10);
        snprintf(label, sizeof label, "%smovss_mr", vp);
        snprintf(exp, sizeof exp, "%smovss 4(%%rdi,%%r9,4), %%xmm10", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movss_rm(jit, vex, 3, X86_m(X86_esp, 12));
        snprintf(label, sizeof label, "%smovss_rm", vp);
        snprintf(exp, sizeof exp, "%smovss %%xmm3, 12(%%rsp)", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movaps_rr(jit, vex, 12, 4);
        snprintf(label, sizeof label, "%smovaps_rr", vp);
        snprintf(exp, sizeof exp, "%smovaps %%xmm12, %%xmm4", vp);
        EncodedCase *m = batchCapture(&batch, jit, label, exp);
        if (vex) {
            m->checkPrefix = true;
            m->expectedPrefix = 0xc4;
        }

        X86Assembler_movaps_rr(jit, vex, 2, 11);
        snprintf(label, sizeof label, "%smovaps_rr/2bytevex", vp);
        snprintf(exp, sizeof exp, "%smovaps %%xmm2, %%xmm11", vp);
        EncodedCase *m2 = batchCapture(&batch, jit, label, exp);
        if (vex) {
            m2->checkPrefix = true;
            m2->expectedPrefix = 0xc5;
        }

        X86Assembler_xorps_rr(jit, vex, 5, 5);
        snprintf(label, sizeof label, "%sxorps_rr", vp);
        if (vex)
            snprintf(exp, sizeof exp, "vxorps %%xmm5, %%xmm5, %%xmm5");
        else
            snprintf(exp, sizeof exp, "xorps %%xmm5, %%xmm5");
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movq_rf(jit, vex, X86_r13, 10);
        snprintf(label, sizeof label, "%smovq_rf", vp);
        snprintf(exp, sizeof exp, "%smovq %%r13, %%xmm10", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movq_fr(jit, vex, 14, X86_r9);
        snprintf(label, sizeof label, "%smovq_fr", vp);
        snprintf(exp, sizeof exp, "%smovq %%xmm14, %%r9", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movd_rf(jit, vex, X86_r8, 3);
        snprintf(label, sizeof label, "%smovd_rf", vp);
        snprintf(exp, sizeof exp, "%smovd %%r8d, %%xmm3", vp);
        batchCapture(&batch, jit, label, exp);

        X86Assembler_movd_fr(jit, vex, 12, X86_ecx);
        snprintf(label, sizeof label, "%smovd_fr", vp);
        snprintf(exp, sizeof exp, "%smovd %%xmm12, %%ecx", vp);
        batchCapture(&batch, jit, label, exp);
    }

    X86Assembler_sse2(jit, X86_P66, false, OP2_UCOMIS, X86_r(9), 2);
    batchCapture(&batch, jit, "sse2/ucomisd", "ucomisd %xmm9, %xmm2");
    X86Assembler_sse2(jit, X86_PF2, true, OP2_CVTSI2, X86_r(X86_r10), 4);
    batchCapture(&batch, jit, "sse2/cvtsi2sdq", "cvtsi2sdq %r10, %xmm4");
    X86Assembler_sse2(jit, X86_PF2, false, OP2_CVTT2SI, X86_r(11), X86_r8);
    batchCapture(&batch, jit, "sse2/cvttsd2sil", "cvttsd2sil %xmm11, %r8d");
    X86Assembler_sse2(jit, X86_P66, false, OP2_MOVMSKPD, X86_r(5), X86_eax);
    batchCapture(&batch, jit, "sse2/movmskpd", "movmskpd %xmm5, %eax");
    X86Assembler_sse2(jit, X86_PF2, false, OP2_SQRT, X86_m(X86_edi, 0), 6);
    batchCapture(&batch, jit, "sse2/sqrtsd", "sqrtsd (%rdi), %xmm6");
    X86Assembler_sse2(jit, X86_P66, false, OP2_AND, X86_r(7), 8);
    batchCapture(&batch, jit, "sse2/andpd", "andpd %xmm7, %xmm8");
    X86Assembler_sse2(jit, X86_P66, false, OP2_OR, X86_r(3), 12);
    batchCapture(&batch, jit, "sse2/orpd", "orpd %xmm3, %xmm12");
    X86Assembler_sse2(jit, X86_P66, false, OP2_XOR, X86_r(13), 14);
    batchCapture(&batch, jit, "sse2/xorpd", "xorpd %xmm13, %xmm14");
    X86Assembler_sse2(jit, X86_PF2, false, OP2_ADD, X86_r(1), 2);
    batchCapture(&batch, jit, "sse2/addsd", "addsd %xmm1, %xmm2");
    X86Assembler_sse2(jit, X86_PF3, false, OP2_MUL, X86_r(3), 4);
    batchCapture(&batch, jit, "sse2/mulss", "mulss %xmm3, %xmm4");
    X86Assembler_sse2(jit, X86_PF2, false, OP2_CVTS2S, X86_r(5), 6);
    batchCapture(&batch, jit, "sse2/cvtsd2ss", "cvtsd2ss %xmm5, %xmm6");
    X86Assembler_sse2(jit, X86_PF2, false, OP2_SUB, X86_r(7), 8);
    batchCapture(&batch, jit, "sse2/subsd", "subsd %xmm7, %xmm8");
    X86Assembler_sse2(jit, X86_PF3, false, OP2_DIV, X86_r(9), 10);
    batchCapture(&batch, jit, "sse2/divss", "divss %xmm9, %xmm10");
    X86Assembler_sse2(jit, X86_P66, false, OP2_PCMPEQD, X86_r(1), 2);
    batchCapture(&batch, jit, "sse2/pcmpeqd", "pcmpeqd %xmm1, %xmm2");
    X86Assembler_sse2(jit, X86_P66, false, OP2_PADDQ, X86_r(3), 4);
    batchCapture(&batch, jit, "sse2/paddq", "paddq %xmm3, %xmm4");
    X86Assembler_sse2(jit, X86_P66, false, OP2_PSUBQ, X86_r(5), 6);
    batchCapture(&batch, jit, "sse2/psubq", "psubq %xmm5, %xmm6");

    X86Assembler_vex3(jit, X86_PF2, false, OP2_ADD, true, 1, X86_r(9), 3);
    EncodedCase *comm = batchCapture(&batch, jit, "vex3/commutative-2byte", "vaddsd %xmm1, %xmm9, %xmm3");
    comm->checkPrefix = true;
    comm->expectedPrefix = 0xc5;
    comm->expectedLen = 4;

    X86Assembler_vex3(jit, X86_PF2, false, OP2_SUB, false, 1, X86_r(9), 3);
    EncodedCase *nonComm = batchCapture(&batch, jit, "vex3/noncomm-3byte", "vsubsd %xmm9, %xmm1, %xmm3");
    nonComm->checkPrefix = true;
    nonComm->expectedPrefix = 0xc4;
    nonComm->expectedLen = 5;

    X86Assembler_vex3(jit, X86_PF3, false, OP2_MUL, true, 10, X86_m(X86_r12, 16), 11);
    batchCapture(&batch, jit, "vex3/vmulss_mem", "vmulss 16(%r12), %xmm10, %xmm11");
    X86Assembler_vex3(jit, X86_PF2, false, OP2_DIV, false, 12, X86_r(13), 14);
    batchCapture(&batch, jit, "vex3/vdivsd_hi", "vdivsd %xmm13, %xmm12, %xmm14");
    X86Assembler_vex3(jit, X86_P66, false, OP2_PADDQ, true, 2, X86_r(11), 4);
    batchCapture(&batch, jit, "vex3/vpaddq_comm", "vpaddq %xmm2, %xmm11, %xmm4");

    for (int vex = 0; vex <= 1; vex++) {
        for (int isDouble = 0; isDouble <= 1; isDouble++) {
            for (uint32_t mode = 0; mode < 4; mode++) {
                X86Assembler_round(jit, vex, isDouble, mode, X86_r(10), 3);
                snprintf(label, sizeof label, "round/%s/%s/%u", vex ? "vex" : "sse", isDouble ? "sd" : "ss", mode);
                if (vex)
                    snprintf(exp, sizeof exp, "vround%s $%u, %%xmm10, %%xmm3, %%xmm3", isDouble ? "sd" : "ss", mode);
                else
                    snprintf(exp, sizeof exp, "round%s $%u, %%xmm10, %%xmm3", isDouble ? "sd" : "ss", mode);
                batchCapture(&batch, jit, label, exp);
            }
        }
    }

    for (int vex = 0; vex <= 1; vex++) {
        for (int is64 = 0; is64 <= 1; is64++) {
            for (int left = 0; left <= 1; left++) {
                X86Assembler_shiftVector(jit, vex, is64, left, 5, 2, 11);
                snprintf(label, sizeof label, "shiftVec/%s/%s/%s", vex ? "vex" : "sse", is64 ? "64" : "32", left ? "l" : "r");
                const char *op = is64 ? (left ? "psllq" : "psrlq") : (left ? "pslld" : "psrld");
                if (vex)
                    snprintf(exp, sizeof exp, "v%s $5, %%xmm2, %%xmm11", op);
                else
                    snprintf(exp, sizeof exp, "%s $5, %%xmm11", op);
                batchCapture(&batch, jit, label, exp);
            }
        }
    }

    X86Assembler_broadcast32(jit, false, false, 9);
    batchCapture(&batch, jit, "bcast32/sse", "shufps $0, %xmm9, %xmm9");
    X86Assembler_broadcast32(jit, true, false, 9);
    batchCapture(&batch, jit, "bcast32/vex", "vshufps $0, %xmm9, %xmm9, %xmm9");
    X86Assembler_broadcast32(jit, true, true, 9);
    batchCapture(&batch, jit, "bcast32/avx2", "vbroadcastss %xmm9, %xmm9");

    X86Assembler_vcvtph2ps_rr(jit, 10, 3);
    batchCapture(&batch, jit, "vcvtph2ps", "vcvtph2ps %xmm10, %xmm3");
    X86Assembler_vcvtps2ph_rr(jit, 3, 11);
    batchCapture(&batch, jit, "vcvtps2ph", "vcvtps2ph $0, %xmm3, %xmm11");
    X86Assembler_vpinsrw(jit, X86_r(X86_r9), 2, 12);
    batchCapture(&batch, jit, "vpinsrw/reg", "vpinsrw $0, %r9d, %xmm2, %xmm12");
    X86Assembler_vpinsrw(jit, X86_m(X86_r12, 4), 2, 12);
    batchCapture(&batch, jit, "vpinsrw/mem", "vpinsrw $0, 4(%r12), %xmm2, %xmm12");
    X86Assembler_vpextrw(jit, 13, X86_r(X86_r14));
    batchCapture(&batch, jit, "vpextrw/reg", "vpextrw $0, %xmm13, %r14d");
    X86Assembler_vpextrw(jit, 13, X86_m(X86_ebp, 6));
    batchCapture(&batch, jit, "vpextrw/mem", "vpextrw $0, %xmm13, 6(%rbp)");

    loadVector_mf(jit, (Address){ X86_r12, 16 }, firstFPRIndex + 9);
    batchCapture(&batch, jit, "vec/loadVector_mf", "vmovdqu 16(%r12), %xmm9");
    loadVector_xf(jit, (BaseIndex){ X86_edi, X86_r8, TimesOne, 0, 0 }, firstFPRIndex + 2);
    batchCapture(&batch, jit, "vec/loadVector_xf", "vmovdqu (%rdi,%r8,1), %xmm2");
    vectorAnd_fff(jit, firstFPRIndex + 1, firstFPRIndex + 9, firstFPRIndex + 3);
    batchCapture(&batch, jit, "vec/and", "vpand %xmm1, %xmm9, %xmm3");
    vectorOr_fff(jit, firstFPRIndex + 10, firstFPRIndex + 2, firstFPRIndex + 11);
    batchCapture(&batch, jit, "vec/or", "vpor %xmm2, %xmm10, %xmm11");
    vectorEqual8x16_fff(jit, firstFPRIndex + 4, firstFPRIndex + 12, firstFPRIndex + 5);
    batchCapture(&batch, jit, "vec/eq8x16", "vpcmpeqb %xmm4, %xmm12, %xmm5");
    vectorEqual32x4_fff(jit, firstFPRIndex + 6, firstFPRIndex + 13, firstFPRIndex + 7);
    batchCapture(&batch, jit, "vec/eq32x4", "vpcmpeqd %xmm6, %xmm13, %xmm7");
    vectorSwizzle_fff(jit, firstFPRIndex + 8, firstFPRIndex + 14, firstFPRIndex + 9);
    batchCapture(&batch, jit, "vec/swizzle", "vpshufb %xmm14, %xmm8, %xmm9");
    vectorUshr16x8_fif(jit, firstFPRIndex + 10, TrustedImm(3), firstFPRIndex + 11);
    batchCapture(&batch, jit, "vec/ushr16x8", "vpsrlw $3, %xmm10, %xmm11");
    vectorBitmask8x16_fr(jit, firstFPRIndex + 12, X86_r15);
    batchCapture(&batch, jit, "vec/bitmask", "vpmovmskb %xmm12, %r15d");
    branchTest128_cf(jit, Zero, firstFPRIndex + 13);
    batchCapture(&batch, jit, "vec/branchTest128_z", "vptest %xmm13, %xmm13\nje 0");
    branchTest128_cf(jit, NonZero, firstFPRIndex + 2);
    batchCapture(&batch, jit, "vec/branchTest128_nz", "vptest %xmm2, %xmm2\njne 0");
    move128ToVector_if(jit, (V128){ .u64x2 = { UINT64_C(0x0102030405060708), UINT64_C(0x0102030405060708) } }, firstFPRIndex + 4);
    const char *move = MacroAssembler_supportsVectorSearch() ? "vmovq" : "movq";
    char sequence[192];
    snprintf(sequence, sizeof sequence, "movabsq $0x0102030405060708, %%r11\n%s %%r11, %%xmm4\nvpunpcklqdq %%xmm4, %%xmm4, %%xmm4", move);
    batchCapture(&batch, jit, "vec/move128_splat", sequence);
    move128ToVector_if(jit, (V128){ .u64x2 = { UINT64_C(0x0102030405060708), UINT64_C(0x1112131415161718) } }, firstFPRIndex + 5);
    snprintf(sequence, sizeof sequence, "movabsq $0x0102030405060708, %%r11\n%s %%r11, %%xmm5\nmovabsq $0x1112131415161718, %%r11\nvpinsrq $1, %%r11, %%xmm5, %%xmm5", move);
    batchCapture(&batch, jit, "vec/move128_pair", sequence);

    verifyBatch(&batch);
    batchFree(&batch);
    Arena_end(&arena);
    releaseGuard();
}

static bool hasX64AirEmitter(AirOpcode op)
{
    if (AirOpcode_custom(op) != AirCustom_None || (airOpcodeAttributes[op] & AirAttribute_nocode))
        return false;
    if (op == Air_MoveVector)
        return false;
    if (op >= Air_VectorReplaceLaneInt64 && op != Air_VectorLoad32Zero && op != Air_VectorLoad64Zero && op != Air_Oops)
        return false;
    return true;
}

static Reg pickRegForAirForm(AirOpcode op, uint32_t argIdx, uint32_t numArgs, Bank bank, bool highRegs)
{
    AirRule rule = (AirRule)airOpcodeRules[op];
    if (bank == FP) {
        static const Reg loF[6] = { firstFPRIndex + 0, firstFPRIndex + 1, firstFPRIndex + 2, firstFPRIndex + 3, firstFPRIndex + 4, firstFPRIndex + 5 };
        static const Reg hiF[6] = { firstFPRIndex + 8, firstFPRIndex + 9, firstFPRIndex + 10, firstFPRIndex + 11, firstFPRIndex + 12, firstFPRIndex + 13 };
        return highRegs ? hiF[argIdx % 6] : loF[argIdx % 6];
    }
    if (rule == AirRule_Shift && argIdx == 0)
        return X86_ecx;
    if (rule == AirRule_X86Div) {
        if (numArgs == 2)
            return argIdx == 0 ? X86_eax : X86_edx;
        if (argIdx == 0)
            return X86_eax;
        if (argIdx == 1)
            return X86_edx;
        return highRegs ? X86_r9 : X86_esi;
    }
    if (rule == AirRule_X86MulHigh) {
        if (argIdx == 1)
            return X86_eax;
        if (argIdx == 2)
            return X86_edx;
        return highRegs ? X86_r10 : X86_edi;
    }
    if (rule == AirRule_AtomicStrongCAS && argIdx == (numArgs == 5 ? 1 : 0))
        return X86_eax;
    if (rule == AirRule_BranchAtomicStrongCAS && argIdx == 1)
        return X86_eax;
    static const Reg loG[6] = { X86_edi, X86_esi, X86_ebx, X86_edx, X86_ecx, X86_eax };
    static const Reg hiG[6] = { X86_r8, X86_r9, X86_r10, X86_r12, X86_r13, X86_r14 };
    return highRegs ? hiG[argIdx % 6] : loG[argIdx % 6];
}

static EmitArg buildAirEmitArg(AirOpcode op, AirArgKind kind, Bank bank, uint32_t argIdx, uint32_t numArgs, bool highRegs)
{
    switch (kind) {
    case AirArg_Tmp:
        return (EmitArg){ .kind = Arg_Reg, .reg = pickRegForAirForm(op, argIdx, numArgs, bank, highRegs) };
    case AirArg_Imm: case AirArg_FPImm32: case AirArg_FPImm64:
        return (EmitArg){ .kind = Arg_Imm, .value = 7 };
    case AirArg_BitImm:
        return (EmitArg){ .kind = Arg_Imm, .value = 13 };
    case AirArg_BitImm64:
        return (EmitArg){ .kind = Arg_Imm, .value = 41 };
    case AirArg_BigImm:
        return (EmitArg){ .kind = Arg_BigImm, .value = INT64_C(0x1122334455667788) };
    case AirArg_SimpleAddr:
        return (EmitArg){ .kind = Arg_Addr, .reg = highRegs ? X86_r12 : X86_edi, .offset = 0 };
    case AirArg_Addr: case AirArg_ExtendedOffsetAddr:
        return (EmitArg){ .kind = Arg_Addr, .reg = highRegs ? X86_r13 : X86_ebp, .offset = highRegs ? 256 : 16 };
    case AirArg_Index:
        return (EmitArg){ .kind = Arg_Index, .reg = highRegs ? X86_r12 : X86_edi, .index = highRegs ? X86_r9 : X86_esi, .scale = TimesFour, .offset = 24, .value = Extend_None };
    case AirArg_RelCond:
        return (EmitArg){ .kind = Arg_RelCond, .value = LessThan };
    case AirArg_ResCond:
        return (EmitArg){ .kind = Arg_ResCond, .value = NonZero };
    case AirArg_DoubleCond:
        return (EmitArg){ .kind = Arg_DoubleCond, .value = DoubleLessThanAndOrdered };
    case AirArg_StatusCond:
        return (EmitArg){ .kind = Arg_StatusCond, .value = Success };
    default:
        CHECK(false);
        return (EmitArg){ 0 };
    }
}

static const char *binaryAssembly(AirOpcode op, uint32_t count, const EmitArg *args, char text[128])
{
    static const char *const names[AirOpcode_count] = {
        [Air_Add32] = "addl", [Air_Add64] = "addq",
        [Air_Sub32] = "subl", [Air_Sub64] = "subq",
        [Air_And32] = "andl", [Air_And64] = "andq",
        [Air_Or32] = "orl", [Air_Or64] = "orq",
        [Air_Xor32] = "xorl", [Air_Xor64] = "xorq",
    };
    const char *name = names[op];
    if (count != 2 || !name)
        return NULL;
    if (op == Air_And64 && args[0].kind == Arg_Imm && args[1].kind == Arg_Reg && (uint64_t)args[0].value <= UINT32_MAX)
        name = "andl";
    char operands[2][48];
    for (unsigned i = 0; i < 2; i++) {
        const EmitArg *a = &args[i];
        char *out = operands[i];
        switch (a->kind) {
        case Arg_Imm:
            snprintf(out, 48, "$%lld", (long long)a->value);
            break;
        case Arg_Reg:
            snprintf(out, 48, "%s", name[strlen(name) - 1] == 'l' ? gpr32Names[a->reg] : gpr64Names[a->reg]);
            break;
        case Arg_Addr:
            snprintf(out, 48, "%d(%s)", a->offset, gpr64Names[a->reg]);
            break;
        case Arg_Index:
            snprintf(out, 48, "%d(%s,%s,%u)", a->offset, gpr64Names[a->reg], gpr64Names[a->index], 1u << a->scale);
            break;
        default:
            CHECK(false);
        }
    }
    snprintf(text, 128, "%s %s, %s", name, operands[0], operands[1]);
    return text;
}

static void testAirOpcodeFormSweep(void *a, void *b)
{
    (void)a, (void)b;
    lockWrite();

    uint32_t modes[2] = { 0, CPU_AVX };
    uint32_t modeCount = (CPUFeatures_supported() & CPU_AVX) ? 2 : 1;
    uint32_t totalFormsChecked = 0;

    for (uint32_t mi = 0; mi < modeCount; mi++) {
        CPUFeatures_mask = modes[mi];
        uint32_t features = CPUFeatures_supported();
        uint32_t before = totalFormsChecked;
        for (int high = 0; high <= 1; high++) {
            Arena arena;
            Arena_begin(&arena);
            MacroAssembler *jit = MacroAssembler_new(&arena);
            Batch batch;
            batchInit(&batch);

            for (uint32_t op = 0; op < AirOpcode_count; op++) {
                if (!hasX64AirEmitter((AirOpcode)op))
                    continue;
                for (uint32_t ov = airOpcodeOverloads[op]; ov < airOpcodeOverloads[op + 1]; ov++) {
                    const AirOverload *o = &airOverloads[ov];
                    const uint8_t *sig = &airSignatures[o->signature];
                    for (uint32_t fi = airOverloadForms[ov]; fi < airOverloadForms[ov + 1]; fi++) {
                        if ((airFormFlags[fi] & AirFormFlag_CPU_AVX) && !(features & CPU_AVX))
                            continue;
                        uint32_t form = airForms[fi];
                        EmitArg args[AirForm_maximumArgs];
                        for (uint32_t k = 0; k < o->numArgs; k++) {
                            AirArgKind kind = (AirArgKind)((form >> (k * AirForm_bitsOfKind)) & ((1u << AirForm_bitsOfKind) - 1));
                            Bank bank = (Bank)((sig[k] >> 4) & 1);
                            args[k] = buildAirEmitArg((AirOpcode)op, kind, bank, k, o->numArgs, high != 0);
                        }
                        jit->buffer.size = 0;
                        MacroAssembler_emit(jit, (AirOpcode)op, o->numArgs, args);
                        if (op == Air_LoadFence || op == Air_StoreFence) {
                            CHECK(!jit->buffer.size);
                            continue;
                        }
                        if (!jit->buffer.size) {
                            fprintf(stderr, "empty encoding for %s form %u\n", airOpcodeNames[op], fi);
                            CHECK(false);
                        }
                        {
                            char label[96];
                            snprintf(label, sizeof label, "air/%s/f%u/%s/%s",
                                airOpcodeNames[op], fi, high ? "hi" : "lo", modes[mi] ? "noavx" : "native");
                            char expected[128];
                            batchCapture(&batch, jit, label, binaryAssembly((AirOpcode)op, o->numArgs, args, expected));
                            totalFormsChecked++;
                        }
                    }
                }
            }
            verifyBatch(&batch);
            batchFree(&batch);
            Arena_end(&arena);
        }
        CHECK(totalFormsChecked - before >= 1000);
    }
    releaseGuard();
}

__attribute__((no_sanitize("function"))) static int64_t exec0(void *fn) { return ((int64_t (*)(void))fn)(); }
__attribute__((no_sanitize("function"))) static int64_t exec1(void *fn, int64_t a) { return ((int64_t (*)(int64_t))fn)(a); }
__attribute__((no_sanitize("function"))) static double execD2(void *fn, double a, double b) { return ((double (*)(double, double))fn)(a, b); }

static ExecutableMemoryHandle *finalizeCode(MacroAssembler *jit, const char *name)
{
    LinkBuffer *link = LinkBuffer_new(jit, NULL, Profile_FTL, JITCompilationMustSucceed);
    CHECK(link);
    ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, name);
    CHECK(h);
    return h;
}

static void testBlindingPatchingAndExecution(void *a, void *b)
{
    (void)a, (void)b;
    lockWrite();

    {
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        MacroAssembler_forcedBlinding = true;
        jit->random[0] = 1;
        jit->random[1] = 2;
        jit->randomIsInitialized = true;
        move32_ir(jit, ScriptImm(0x13572468), X86_eax);
        xor32_ir(jit, ScriptImm(0x01020304), X86_eax);
        add32_ir(jit, ScriptImm(0x00112233), X86_eax);
        ret(jit);

        Batch batch;
        batchInit(&batch);
        uint32_t plain[] = { 0x13572468, 0x01020304, 0x00112233 };
        for (size_t i = 0; i < sizeof plain / sizeof *plain; i++)
            CHECK(!memmem(jit->buffer.data, jit->buffer.size, &plain[i], sizeof plain[i]));
        batchPush(&batch, "blinding/32bit", NULL, jit->buffer.data, jit->buffer.size);
        verifyBatch(&batch);
        batchFree(&batch);

        ExecutableMemoryHandle *h = finalizeCode(jit, "blind32");
        int64_t got = exec0(h->start);
        CHECK((uint32_t)got == (uint32_t)((0x13572468u ^ 0x01020304u) + 0x00112233u));
        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);

        Arena_begin(&arena);
        jit = MacroAssembler_new(&arena);
        uint64_t literal = UINT64_C(0x1122334455667788);
        move_ir(jit, ScriptImm(literal), X86_eax);
        CHECK(!memmem(jit->buffer.data, jit->buffer.size, &literal, sizeof literal));
        ret(jit);
        batchInit(&batch);
        batchPush(&batch, "blinding/64bit", NULL, jit->buffer.data, jit->buffer.size);
        verifyBatch(&batch);
        batchFree(&batch);
        h = finalizeCode(jit, "blind64");
        CHECK(exec0(h->start) == INT64_C(0x1122334455667788));
        ExecutableMemoryHandle_deref(NULL, h);
        MacroAssembler_forcedBlinding = false;
        Arena_end(&arena);
    }

    uint32_t bcMasks[2] = { 0, CPU_LZCNT | CPU_BMI1 };
    for (int mi = 0; mi < 2; mi++) {
        CPUFeatures_mask = bcMasks[mi];
        bool hasPopcnt = (CPUFeatures_supported() & CPU_POPCNT) != 0;
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        countLeadingZeros64_rr(jit, argumentGPR0, X86_r8);
        countTrailingZeros64_rr(jit, argumentGPR0, X86_r9);
        if (hasPopcnt)
            countPopulation64_rr(jit, argumentGPR0, X86_r10);
        else
            move_ir(jit, TrustedImm(0), X86_r10);
        move_rr(jit, X86_r8, returnValueGPR);
        lshift64_ir(jit, TrustedImm(16), returnValueGPR);
        or64_rr(jit, X86_r9, returnValueGPR);
        lshift64_ir(jit, TrustedImm(16), returnValueGPR);
        or64_rr(jit, X86_r10, returnValueGPR);
        ret(jit);
        ExecutableMemoryHandle *h = finalizeCode(jit, "bitcounts");
        const uint64_t inputs[] = { 0, 1, UINT64_C(1) << 63, UINT64_C(0x00f000000000a000), UINT64_MAX };
        for (size_t i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
            uint64_t v = inputs[i];
            int64_t clz = v ? __builtin_clzll(v) : 64;
            int64_t ctz = v ? __builtin_ctzll(v) : 64;
            int64_t pop = hasPopcnt ? __builtin_popcountll(v) : 0;
            int64_t expected = (clz << 32) | (ctz << 16) | pop;
            CHECK(exec1(h->start, (int64_t)v) == expected);
        }
        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);
    }

    uint32_t fpMasks[2] = { 0, CPU_AVX };
    for (int mi = 0; mi < 2; mi++) {
        CPUFeatures_mask = fpMasks[mi];
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        FPRReg f0 = firstFPRIndex + 0, f1 = firstFPRIndex + 1, f8 = firstFPRIndex + 8, f9 = firstFPRIndex + 9;
        addDouble_fff(jit, f0, f1, f8);
        mulDouble_fff(jit, f8, f1, f9);
        subDouble_fff(jit, f9, f0, f8);
        bool round = CPUFeatures_supported() & CPU_SSE4_1;
        if (round)
            ceilDouble_ff(jit, f8, f0);
        else
            moveDouble_ff(jit, f8, f0);
        ret(jit);
        ExecutableMemoryHandle *h = finalizeCode(jit, "fp_exec");
        double got = execD2(h->start, 3.25, 2.5);
        double expected = (3.25 + 2.5) * 2.5 - 3.25;
        if (round)
            expected = ceil(expected);
        CHECK(got == expected);
        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);
    }

    {
        CPUFeatures_mask = 0;
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        DataLabelPtr ptrLabel = MacroAssembler_moveWithPatch(jit, UINT64_C(0x1111222233334444), returnValueGPR);
        Jump j = MacroAssembler_patchableJump(jit);
        Label targetA = MacroAssembler_label(jit);
        add64_ir(jit, TrustedImm(10), returnValueGPR);
        ret(jit);
        Label targetB = MacroAssembler_label(jit);
        add64_ir(jit, TrustedImm(200), returnValueGPR);
        ret(jit);
        Jump_linkTo(jit, j, targetA);

        LinkBuffer *link = LinkBuffer_new(jit, NULL, Profile_FTL, JITCompilationMustSucceed);
        CHECK(link);
        void *patchPtr = LinkBuffer_locationOf(link, ptrLabel);
        void *jumpEnd = LinkBuffer_locationOf(link, j.label);
        void *locB = LinkBuffer_locationOf(link, targetB);
        ExecutableMemoryHandle *h = LinkBuffer_finalizeCode(link, "repatch");
        CHECK(h);

        CHECK(X86Assembler_readPointer(patchPtr) == UINT64_C(0x1111222233334444));
        CHECK(exec0(h->start) == INT64_C(0x1111222233334444) + 10);

        X86Assembler_repatchPointer(patchPtr, UINT64_C(0x5555666677778888));
        X86Assembler_relinkJump(jumpEnd, locB);
        CHECK(X86Assembler_readPointer(patchPtr) == UINT64_C(0x5555666677778888));
        CHECK(exec0(h->start) == INT64_C(0x5555666677778888) + 200);

        uint8_t *jumpStart = (uint8_t *)jumpEnd - X86Assembler_patchableJumpSize();
        X86Assembler_replaceWithNops(jumpStart, X86Assembler_patchableJumpSize());
        CHECK(exec0(h->start) == INT64_C(0x5555666677778888) + 10);

        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);
    }

    CPUFeatures_mask = 0;
    if (MacroAssembler_supportsVectorSearch()) {
        Arena arena;
        Arena_begin(&arena);
        MacroAssembler *jit = MacroAssembler_new(&arena);
        FPRReg v0 = firstFPRIndex + 0, v1 = firstFPRIndex + 9, v2 = firstFPRIndex + 10;
        loadVector_mf(jit, (Address){ argumentGPR0, 0 }, v0);
        V128 needle = { .u64x2 = { UINT64_C(0x6161616161616161), UINT64_C(0x6161616161616161) } };
        move128ToVector_if(jit, needle, v1);
        vectorEqual8x16_fff(jit, v0, v1, v2);
        vectorBitmask8x16_fr(jit, v2, returnValueGPR);
        ret(jit);
        ExecutableMemoryHandle *h = finalizeCode(jit, "vec_exec");
        const char haystack[16] = "abacadaeafagahai";
        int64_t mask = exec1(h->start, (int64_t)(uintptr_t)haystack);
        CHECK(mask == 0x5555);
        ExecutableMemoryHandle_deref(NULL, h);
        Arena_end(&arena);
    }

    releaseGuard();
}
#endif

static void registerTests(void)
{
#if defined(__x86_64__) || defined(_M_X64)
    Test_add("x64/rex-modrm-sib", testRexModrmSib, NULL, NULL);
    Test_add("x64/moves-and-exchange", testMovesAndExchange, NULL, NULL);
    Test_add("x64/group1-alu", testGroup1Alu, NULL, NULL);
    Test_add("x64/group2-group3-bit-cond", testGroup2Group3BitCond, NULL, NULL);
    Test_add("x64/atomics-control-nops", testAtomicsControlAndNops, NULL, NULL);
    Test_add("x64/sse2-avx-vex-vectors", testSse2AvxVexAndVectors, NULL, NULL);
    Test_add("x64/air-opcode-form-sweep", testAirOpcodeFormSweep, NULL, NULL);
    Test_add("x64/blinding-patching-exec", testBlindingPatchingAndExecution, NULL, NULL);
#endif
}

int main(int argc, char **argv)
{
    return Test_main(argc, argv, registerTests);
}
