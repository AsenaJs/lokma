/// `engine memory <module> <words>`: the programs of the trials T1 and T9 with as much of a host as they ask for (print, console.log, std.loadFile, std.gc, os.stat, os.readdir, os.setTimeout). `heapTable()`
/// says what lies in the heap: cells by class, storage, what the blocks hold beside them, native memory. Part of main.c.
#include <dirent.h>
#include <malloc.h>
#include <sys/stat.h>

static JSValue Memory_print(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);
        if (!text)
            return JS_EXCEPTION;
        printf(i ? " %s" : "%s", text);
        JS_FreeCString(ctx, text);
    }
    putchar('\n');
    return JS_UNDEFINED;
}
static char *Memory_read(const char *path, size_t *length)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    size_t room = 1 << 16, size = 0, got;
    char *text = malloc(room);
    while ((got = fread(text + size, 1, room - size - 1, f))) {
        size += got;
        if (room - size < 2)
            text = realloc(text, room *= 2);
    }
    fclose(f);
    text[*length = size] = 0;
    return text;
}
static JSValue Memory_loadFile(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *path = JS_ToCString(ctx, argc ? argv[0] : JS_UNDEFINED);
    if (!path)
        return JS_EXCEPTION;
    size_t length;
    char *text = Memory_read(path, &length);
    JS_FreeCString(ctx, path);
    if (!text)
        return JS_NULL;
    JSValue made = JS_NewStringLen(ctx, text, length);
    free(text);
    return made;
}
static JSValue Memory_gc(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Heap_collectNow(JS_GetRuntime(ctx), CollectionScope_Full);
    return JS_UNDEFINED;
}
static JSValue Memory_stat(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *path = JS_ToCString(ctx, argc ? argv[0] : JS_UNDEFINED);
    if (!path)
        return JS_EXCEPTION;
    struct stat found;
    int error = stat(path, &found) ? errno : 0;
    JS_FreeCString(ctx, path);
    JSValue pair = JS_NewArray(ctx), entry = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, entry, "mode", JS_NewInt32(ctx, error ? 0 : (int32_t)found.st_mode));
    JS_SetPropertyUint32(ctx, pair, 0, entry);
    JS_SetPropertyUint32(ctx, pair, 1, JS_NewInt32(ctx, error));
    return pair;
}
static JSValue Memory_readdir(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    const char *path = JS_ToCString(ctx, argc ? argv[0] : JS_UNDEFINED);
    if (!path)
        return JS_EXCEPTION;
    DIR *d = opendir(path);
    int error = d ? 0 : errno;
    JS_FreeCString(ctx, path);
    JSValue pair = JS_NewArray(ctx), names = JS_NewArray(ctx);
    uint32_t count = 0;
    while (d) {
        errno = 0;
        struct dirent *entry = readdir(d);
        if (!entry) {
            error = errno;
            break;
        }
        JS_SetPropertyUint32(ctx, names, count++, JS_NewString(ctx, entry->d_name));
    }
    if (d)
        closedir(d);
    JS_SetPropertyUint32(ctx, pair, 0, names);
    JS_SetPropertyUint32(ctx, pair, 1, JS_NewInt32(ctx, error));
    return pair;
}
typedef struct MemoryTimer {
    struct MemoryTimer *next;
    int64_t due;
    JSValue callback;
} MemoryTimer;
static MemoryTimer *timers;

static int64_t Memory_now(void)
{
    struct timespec now;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &now));
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static JSValue Memory_setTimeout(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    int32_t delay = 0;
    if (!argc || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "expected a callback");
    if (argc > 1 && JS_ToInt32(ctx, &delay, argv[1]))
        return JS_EXCEPTION;
    MemoryTimer *timer = malloc(sizeof *timer);
    CHECK(timer);
    timer->callback = JS_DupValue(ctx, argv[0]);
    timer->due = Memory_now() + (delay > 0 ? delay : 0);
    MemoryTimer **at = &timers;
    while (*at && (*at)->due <= timer->due)
        at = &(*at)->next;
    timer->next = *at;
    *at = timer;
    return JS_UNDEFINED;
}

static int Memory_drain(JSContext *ctx, JSContext **other)
{
    for (;;) {
        int left;
        while ((left = JS_ExecutePendingJob(JS_GetRuntime(ctx), other)) > 0)
            ;
        if (left < 0 || !timers)
            return left;
        MemoryTimer *timer = timers;
        timers = timer->next;
        int64_t wait;
        while ((wait = timer->due - Memory_now()) > 0)
            CHECK(poll(NULL, 0, (int)wait) >= 0 || errno == EINTR);
        JSValue value = JS_Call(ctx, timer->callback, JS_UNDEFINED, 0, NULL);
        JS_FreeValue(ctx, timer->callback);
        free(timer);
        if (JS_IsException(value)) {
            *other = ctx;
            return -1;
        }
        JS_FreeValue(ctx, value);
    }
}

/// What the texts hold beside their cells, by field; `unused`: the texts that no CodeBlock was made for, all fields together.
static struct { size_t texts, unused, bytesOfUnused, bytes[16]; } memoryOfTexts;
static void Memory_countText(const UnlinkedCodeBlock *u)
{
    const size_t profiles = u->numParameters + (u->metadata ? u->metadata->numValueProfiles : 0);
    const size_t sizes[16] = {
        u->instructionsSize, u->constantRegisterCount * sizeof(JSValue), u->constantsSourceCodeRepresentation ? u->constantRegisterCount : 0, u->identifierCount * sizeof(JSAtom),
        (u->functionDeclCount + u->functionExprCount) * sizeof(void *), u->exceptionHandlerCount * sizeof *u->exceptionHandlers, u->outOfLineJumpTargetCount * sizeof *u->outOfLineJumpTargets,
        u->loopHintCount * sizeof *u->loopHints, u->declarationCount * sizeof *u->declarations, u->binaryArithProfileCount * sizeof(ArithProfile), u->unaryArithProfileCount * sizeof(ArithProfile),
        u->arrayProfileCount * sizeof *u->arrayProfiles, u->valueProfiles ? profiles * sizeof *u->valueProfiles : 0, u->metadata ? sizeof *u->metadata + UnlinkedMetadataTable_sizeInBytesForGC(u->metadata) : 0,
        u->expressionInfo ? malloc_usable_size(u->expressionInfo) : 0, sizeof *u,
    };
    const bool isUnused = u->metadata && u->metadata->hasMetadata && !u->metadata->hasRecords;
    memoryOfTexts.texts++, memoryOfTexts.unused += isUnused;
    for (int i = 0; i < 16; i++)
        memoryOfTexts.bytes[i] += sizes[i], memoryOfTexts.bytesOfUnused += isUnused ? sizes[i] : 0;
}

typedef struct MemoryRow { const char *name; size_t count, bytes; } MemoryRow;
static MemoryRow memoryRows[256];
static bool Memory_count(void *opaque, void *cell, uint8_t kind)
{
    const char *name = kind == HeapCell_Auxiliary ? "(storage)" : JSCell_classInfo((JSCell *)cell)->className;
    if (kind != HeapCell_Auxiliary && strstr(name, "Unlinked") && strstr(name, "CodeBlock"))
        Memory_countText((const UnlinkedCodeBlock *)cell);
    MemoryRow *r = memoryRows;
    while (r->name && strcmp(r->name, name))
        r++;
    r->name = name, r->count++, r->bytes += HeapCell_cellSize(cell);
    *(size_t *)opaque += HeapCell_cellSize(cell);
    return false;
}
static int Memory_larger(const void *a, const void *b) { return ((const MemoryRow *)a)->bytes < ((const MemoryRow *)b)->bytes ? 1 : -1; }
static JSValue Memory_table(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    Heap *h = VM_heap(JS_GetRuntime(ctx));
    size_t all = 0;
    memset(memoryRows, 0, sizeof memoryRows);
    memset(&memoryOfTexts, 0, sizeof memoryOfTexts);
    MarkedSpace_willStartIterating(&h->objectSpace);
    MarkedSpace_forEachLiveCell(&h->objectSpace, Memory_count, &all);
    MarkedSpace_didFinishIterating(&h->objectSpace);
    qsort(memoryRows, sizeof memoryRows / sizeof *memoryRows, sizeof *memoryRows, Memory_larger);
    struct mallinfo2 native = mallinfo2();
    printf("HEAP living %.2f MB, blocks and large cells %.2f MB, extra memory %.2f MB, malloc used %.2f MB of %.2f MB, limit of the next collection %.2f MB, %llu full and %llu young collections\n",
        all / 1e6, h->objectSpace.capacity / 1e6, h->extraMemorySize / 1e6, (native.uordblks + native.hblkhd) / 1e6, (native.arena + native.hblkhd) / 1e6, h->maxHeapSize / 1e6,
        (unsigned long long)h->fullCollections, (unsigned long long)h->edenCollections);
    for (int i = 0; i < 24 && memoryRows[i].name; i++)
        printf("  %8.2f MB %8zu  %s\n", memoryRows[i].bytes / 1e6, memoryRows[i].count, memoryRows[i].name);
    static const char *const fields[16] = { "instructions", "constants", "representation", "identifiers", "functions", "handlers", "jumps", "loopHints", "declarations", "binaryProfiles", "unaryProfiles", "arrayProfiles",
        "valueProfiles", "metadata", "expressionInfo", "cells" };
    printf("TEXTS %zu, %zu of them never ran and hold %.2f MB:", memoryOfTexts.texts, memoryOfTexts.unused, memoryOfTexts.bytesOfUnused / 1e6);
    for (int i = 0; i < 16; i++)
        printf(" %s %.2f", fields[i], memoryOfTexts.bytes[i] / 1e6);
    putchar('\n');
    return JS_UNDEFINED;
}

static JSModuleDef *Memory_load(JSContext *ctx, const char *path, void *opaque, JSValueConst attributes)
{
    size_t length;
    char *text = Memory_read(path, &length);
    if (!text) {
        JS_ThrowReferenceError(ctx, "no module %s", path);
        return NULL;
    }
    JSValue made = JS_Eval(ctx, text, length, path, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    free(text);
    return JS_IsException(made) ? NULL : JS_VALUE_GET_PTR(made);
}
static int Memory_run(JSContext *ctx, int argc, char **argv)
{
    static const struct { const char *of, *name; JSCFunction *f; } functions[] = {
        { NULL, "print", Memory_print }, { NULL, "heapTable", Memory_table }, { "console", "log", Memory_print }, { "std", "loadFile", Memory_loadFile }, { "std", "gc", Memory_gc },
        { "os", "stat", Memory_stat }, { "os", "readdir", Memory_readdir }, { "os", "setTimeout", Memory_setTimeout },
    };
    JSValue global = JS_GetGlobalObject(ctx), words = JS_NewArray(ctx);
    for (int i = 0; i < argc; i++)
        JS_SetPropertyUint32(ctx, words, (uint32_t)i, JS_NewString(ctx, argv[i]));
    JS_SetPropertyStr(ctx, global, "scriptArgs", words);
    for (size_t i = 0; i < sizeof functions / sizeof *functions; i++) {
        JSValue f = JS_NewCFunction(ctx, functions[i].f, functions[i].name, 1);
        if (!functions[i].of) {
            JS_SetPropertyStr(ctx, global, functions[i].name, f);
            continue;
        }
        JSValue of = JS_GetPropertyStr(ctx, global, functions[i].of);
        if (JS_IsUndefined(of)) {
            of = JS_NewObject(ctx);
            JS_SetPropertyStr(ctx, global, functions[i].of, JS_DupValue(ctx, of));
        }
        JS_SetPropertyStr(ctx, of, functions[i].name, f);
        JS_FreeValue(ctx, of);
    }
    JSValue os = JS_GetPropertyStr(ctx, global, "os");
    JS_SetPropertyStr(ctx, os, "S_IFMT", JS_NewInt32(ctx, S_IFMT));
    JS_SetPropertyStr(ctx, os, "S_IFDIR", JS_NewInt32(ctx, S_IFDIR));
    JS_SetPropertyStr(ctx, os, "S_IFREG", JS_NewInt32(ctx, S_IFREG));
    JS_FreeValue(ctx, os);
    JS_FreeValue(ctx, global);
    JS_SetModuleLoaderFunc2(JS_GetRuntime(ctx), NULL, Memory_load, NULL, NULL);
    size_t length;
    char *front = Memory_read("front.js", &length);
    CHECK(front);
    JSValue bootstrap = JS_Eval(ctx, front, length, "front.js", JS_EVAL_TYPE_GLOBAL);
    free(front);
    CHECK(!JS_IsException(bootstrap));
    JS_FreeValue(ctx, bootstrap);
    char *text = Memory_read(argv[0], &length);
    CHECK(text);
    JSValue done = JS_Eval(ctx, text, length, argv[0], JS_EVAL_TYPE_MODULE);
    free(text);
    JSContext *other = NULL;
    bool isThrown = JS_IsException(done) || Memory_drain(ctx, &other) < 0;
    JSValue reason = isThrown ? JS_GetException(other ? other : ctx) : JS_UNDEFINED;
    if (!isThrown && JS_IsObject(done) && JS_PromiseState(ctx, done) == JS_PROMISE_REJECTED)
        isThrown = true, reason = JS_PromiseResult(ctx, done);
    if (isThrown) {
        const char *said = JS_ToCString(ctx, reason);
        fprintf(stderr, "uncaught %s\n", said ? said : "?");
    }
    fflush(NULL);
    return isThrown;
}
