#include "VM.h"
#include "HeapInternals.h"
#include "JSStringJoiner.h"
#include "quickjs.h"
#include "cutils.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

struct JSContext { VM *rt; JSValue exception; };
typedef JSString JSAtomStruct;

#define __exception
#define JS_STRING_LEN_MAX JSString_MaxLength
#define JS_CLASS_ERROR 1
#undef JS_VALUE_GET_TAG
#define JS_VALUE_GET_TAG(v) (JSValue_isCell(v) ? (JSValue_asCell(v)->type == StringType ? JS_TAG_STRING : JSValue_asCell(v)->type == SymbolType ? JS_TAG_SYMBOL : JS_TAG_OBJECT) : js_value_tag(v))
#define JS_VALUE_GET_STRING(v) ((JSString *)JSValue_asCell(v))
#define js_int32(x) JSValue_fromInt32(x)
#define js_number(x) JSValue_fromDouble(x)

enum {
    JS_ATOM_TYPE_STRING = 1,
    JS_ATOM_TYPE_GLOBAL_SYMBOL = 2,
    JS_ATOM_TYPE_SYMBOL = 3,
    JS_ATOM_TYPE_PRIVATE = 4,
};
typedef enum {
    JS_ATOM_KIND_STRING = 0,
    JS_ATOM_KIND_SYMBOL = 1,
    JS_ATOM_KIND_PRIVATE = 2,
} JSAtomKindEnum;
enum {
    JS_ATOM_NONE,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END,
};

static uint64_t testCountedSteps;
static uint64_t testDupCalls;
static int failNextUninitialized;
static int failNextTerminated;
static int failNextCreate8;

StringImpl *__real_StringImpl_tryCreateUninitialized(uint32_t length, bool is8Bit, void **letters);
StringImpl *__wrap_StringImpl_tryCreateUninitialized(uint32_t length, bool is8Bit, void **letters)
{
    if (failNextUninitialized > 0) {
        failNextUninitialized--;
        return NULL;
    }
    return __real_StringImpl_tryCreateUninitialized(length, is8Bit, letters);
}

StringImpl *__real_StringImpl_tryCreateTerminated(uint32_t length, bool is8Bit, void **letters);
StringImpl *__wrap_StringImpl_tryCreateTerminated(uint32_t length, bool is8Bit, void **letters)
{
    if (failNextTerminated > 0) {
        failNextTerminated--;
        return NULL;
    }
    return __real_StringImpl_tryCreateTerminated(length, is8Bit, letters);
}

StringImpl *__real_StringImpl_create8(const Latin1Character *letters, uint32_t length);
StringImpl *__wrap_StringImpl_create8(const Latin1Character *letters, uint32_t length)
{
    if (failNextCreate8 > 0) {
        failNextCreate8--;
        return NULL;
    }
    return __real_StringImpl_create8(letters, length);
}
static const char builtin[JS_ATOM_END] = { 0 };
static bool is_builtin_name(const char *name) { return name >= builtin && name < builtin + JS_ATOM_END; }
static JSValue js_dup(JSValue v)
{
    testDupCalls++;
    if (JSValue_isCell(v))
        Heap_protectCell(HeapCell_vm(JSValue_asCell(v)), JSValue_asCell(v));
    return v;
}
void JS_FreeValue(JSContext *ctx, JSValue v)
{
    if (JSValue_isCell(v))
        Heap_unprotect(ctx->rt, v);
}
bool JS_HasException(JSContext *ctx) { return ctx->exception != ValueEmpty; }
static JSValue JS_ThrowStringTooLong(JSContext *ctx)
{
    ctx->exception = ValueNull;
    ctx->rt->fields.exception = (JSCell *)(uintptr_t)2;
    return JS_EXCEPTION;
}
JSClassID JS_GetClassID(JSValueConst v) { (void)v; return 0; }
JSValue JS_GetProperty(JSContext *ctx, JSValueConst v, JSAtom a) { (void)ctx; (void)v; (void)a; return JS_UNDEFINED; }
static no_inline int js_count_work(JSContext *ctx, uint64_t w) { (void)ctx; (void)w; return 0; }
static inline void js_count_quietly(JSContext *ctx, uint32_t w) { (void)ctx; (void)w; }
static uint64_t js_steps_of_letters(uint32_t n) { return n; }
static void js_count_steps(JSRuntime *rt, uint64_t w) { (void)rt; testCountedSteps += w; }
static JSValue JS_ToStringFree(JSContext *ctx, JSValue v) { (void)ctx; return v; }
static size_t u32toa(char *buf, uint32_t n) { return (size_t)snprintf(buf, 16, "%u", n); }
static size_t i64toa(char *buf, int64_t n) { return (size_t)snprintf(buf, 24, "%lld", (long long)n); }

const TypeInfo JSString_typeInfo = { 0 };
const TypeInfo Symbol_typeInfo = { 0 };
const ClassInfo JSString_info = { .className = "String", .methodTable = { .visitChildren = JSString_visitChildren, .destroy = JSString_destroy } };
const ClassInfo Symbol_info = { .className = "Symbol", .methodTable = { .visitChildren = Symbol_visitChildren, .destroy = Symbol_destroy } };

const ClassInfo *JSCell_classInfo(const JSCell *cell)
{
    return cell->type == SymbolType ? &Symbol_info : &JSString_info;
}

VM *JS_GetRuntime(JSGlobalObject *ctx) { return ((JSContext *)ctx)->rt; }

JSValue JS_ThrowOutOfMemory(JSGlobalObject *ctx)
{
    JSContext *c = (JSContext *)ctx;
    c->exception = ValueNull;
    c->rt->fields.exception = (JSCell *)(uintptr_t)1;
    return ValueException;
}

JSValue JS_ToString(JSGlobalObject *ctx, JSValue value)
{
    (void)ctx;
    return js_dup(value);
}

static StringImpl *testNumericStrings[32];
static size_t testNumericCount;

static StringImpl *storeNumeric(StringImpl *s)
{
    if (s) {
        assert(testNumericCount < sizeof testNumericStrings / sizeof *testNumericStrings);
        testNumericStrings[testNumericCount++] = s;
    }
    return s;
}

StringImpl *NumericStrings_addInt(VM *vm, NumericStrings *n, int32_t i)
{
    (void)vm;
    (void)n;
    char buf[32];
    int len = snprintf(buf, sizeof buf, "%d", i);
    return storeNumeric(StringImpl_create8((const Latin1Character *)buf, (uint32_t)len));
}

StringImpl *NumericStrings_addUnsigned(VM *vm, NumericStrings *n, uint32_t i)
{
    (void)vm;
    (void)n;
    char buf[32];
    int len = snprintf(buf, sizeof buf, "%u", i);
    return storeNumeric(StringImpl_create8((const Latin1Character *)buf, (uint32_t)len));
}

StringImpl *NumericStrings_addDouble(VM *vm, NumericStrings *n, double d)
{
    (void)vm;
    (void)n;
    char buf[64];
    int len = snprintf(buf, sizeof buf, "%.17g", d);
    return storeNumeric(StringImpl_create8((const Latin1Character *)buf, (uint32_t)len));
}

JSString *NumericStrings_addJSStringInt(VM *vm, NumericStrings *n, int32_t i)
{
    StringImpl *impl = NumericStrings_addInt(vm, n, i);
    return impl ? jsStringFromImpl(vm, StringImpl_ref(impl)) : NULL;
}

JSString *NumericStrings_addJSStringDouble(VM *vm, NumericStrings *n, double d)
{
    StringImpl *impl = NumericStrings_addDouble(vm, n, d);
    return impl ? jsStringFromImpl(vm, StringImpl_ref(impl)) : NULL;
}

void NumericStrings_initializeSmallIntCache(VM *vm, NumericStrings *n)
{
    (void)vm;
    (void)n;
}

void NumericStrings_visitAggregate(const NumericStrings *n, SlotVisitor *v)
{
    (void)n;
    (void)v;
}

void NumericStrings_clearOnGarbageCollection(NumericStrings *n)
{
    (void)n;
}

void NumericStrings_end(VM *vm, NumericStrings *n)
{
    (void)n;
    while (testNumericCount)
        StringImpl_deref(vm, testNumericStrings[--testNumericCount]);
}

#include "jsc/core/texts_make.c"
#include "jsc/core/names.c"
#include "jsc/core/texts.c"

static StringView view(const char *s)
{
    return (StringView){ s, (uint32_t)strlen(s), true };
}

static JSString *make8(VM *vm, const char *s)
{
    return jsStringFromImpl(vm, StringImpl_create8((const Latin1Character *)s, (uint32_t)strlen(s)));
}

static JSString *make16(VM *vm, const uint16_t *s, uint32_t len)
{
    return jsStringFromImpl(vm, StringImpl_create16(s, len));
}

static void checkNames(VM *vm)
{
    AtomStringTable *t = VM_atomStringTable(vm);
    AtomStringTable_freeAtomsOfBefore(t);
    assert(AtomStringTable_initialize(t));
    assert(!JSAtom_string(vm, 0));
    StringImpl *builtinImpl = JSAtom_string(vm, t->propertyNames.toPrimitiveSymbol);
    assert(builtinImpl && StringImpl_isStatic(builtinImpl) && !builtinImpl->atom);
    StringImpl *local = AtomStringImpl_addImpl(vm, t, builtinImpl);
    assert(local && local != builtinImpl && !builtinImpl->atom && !StringImpl_isAtom(builtinImpl));
    assert(JSAtom_impl(vm, local->atom) == local);
    StringImpl_deref(vm, local);
    assert(StringView_toAtom(vm, view("2147483647")) == UINT32_MAX);
    JSAtom large = StringView_toAtom(vm, view("2147483648"));
    assert(large && !JSAtom_isInt(large));
    JS_FreeAtomRT(vm, large);
    JSAtom padded = StringView_toAtom(vm, view("01"));
    assert(padded && !JSAtom_isInt(padded));
    JS_FreeAtomRT(vm, padded);
    uint16_t wide[] = { 'a', 0, 0xe9 };
    Latin1Character narrow[3];
    StringView_getCharacters8((StringView){ wide, 3, false }, narrow);
    assert(!memcmp(narrow, "a\0\xe9", 3));
    StringView key = { "a\0\xe9", 3, true };
    StringImpl *a = AtomStringImpl_add(t, key);
    assert(a && (a->hashAndFlags >> StringImpl_flagCount) == StringView_hash(key));
    StringImpl *b = AtomStringImpl_add(t, (StringView){ wide, 3, false });
    assert(a && a == b && JSAtom_impl(vm, a->atom) == a);
    StringImpl *sym = SymbolRegistry_symbolForKey(vm, t, a);
    StringImpl *same = SymbolRegistry_symbolForKey(vm, t, b);
    assert(sym && sym == same && JSAtom_isSymbol(vm, sym->atom));
    StringImpl *description = JSAtom_string(vm, sym->atom);
    assert(description == a);
    StringImpl_deref(vm, description);
    StringImpl_deref(vm, same);
    StringImpl_deref(vm, sym);
    assert(!t->registryCount);
    StringImpl_deref(vm, a);
    StringImpl_deref(vm, b);
    assert(!AtomStringImpl_lookUp(t, key));

    StringImpl *keys[9], *syms[9];
    char symName[32];
    for (int i = 0; i < 8; ++i) {
        snprintf(symName, sizeof symName, "reg-key-%d", i);
        keys[i] = StringImpl_create8((const Latin1Character *)symName, (uint32_t)strlen(symName));
        assert(!(keys[i]->hashAndFlags >> StringImpl_flagCount));
        syms[i] = SymbolRegistry_symbolForKey(vm, t, keys[i]);
        assert(syms[i] && (keys[i]->hashAndFlags >> StringImpl_flagCount) == StringView_hash(StringImpl_view(keys[i])));
    }
    uint32_t maskAtHalf = t->registryMask;
    assert(maskAtHalf == 15);
    for (int i = 0; i < 8; ++i) {
        StringImpl *hit = SymbolRegistry_symbolForKey(vm, t, keys[i]);
        assert(hit == syms[i] && t->registryMask == maskAtHalf);
        StringImpl_deref(vm, hit);
    }
    keys[8] = StringImpl_create8((const Latin1Character *)"reg-key-8", 9);
    syms[8] = SymbolRegistry_symbolForKey(vm, t, keys[8]);
    assert(syms[8] && t->registryMask == 31);
    for (int i = 0; i < 9; ++i) {
        StringImpl_deref(vm, syms[i]);
        StringImpl_deref(vm, keys[i]);
    }
    assert(!t->registryCount);

    enum { count = 2048 };
    JSAtom atoms[count];
    char name[32];
    uint32_t before = t->atomCount;
    for (int i = 0; i < count; ++i) {
        snprintf(name, sizeof name, "test-name-%d", i);
        atoms[i] = StringView_toAtom(vm, view(name));
        assert(atoms[i]);
    }
    AtomStringTable_freeAtomsOfBefore(t);
    for (int i = 0; i < count; i += 2)
        JS_FreeAtomRT(vm, atoms[i]);
    for (int i = 1; i < count; i += 2) {
        snprintf(name, sizeof name, "test-name-%d", i);
        assert(AtomStringImpl_lookUp(t, view(name)) == JSAtom_impl(vm, atoms[i]));
        JS_FreeAtomRT(vm, atoms[i]);
    }
    assert(t->atomCount == before);
    AtomStringTable_end(t);
}

static void checkHeapTexts(void)
{
    static VM vm;
    memset(&vm, 0, sizeof vm);
    vm.fields.softStackLimit = (uint8_t *)__builtin_frame_address(0) - 256 * 1024;
    vm.heap = Heap_create(&vm, HeapType_Large);
    assert(vm.heap);
    assert(VMTexts_initialize(&vm, &vm.texts, NULL, NULL));
    JSContext ctx = { .rt = &vm, .exception = ValueEmpty };

    JSString *left = make8(&vm, "hello-");
    JSString *right = make8(&vm, "world");
    JSString *rope = jsString2(&ctx, left, right);
    assert(rope && JSString_isNonSubstringRope(rope));
    assert(JSCell_sameText(&rope->cell, &rope->cell));
    assert(js_string_eq(rope, rope));
    assert(js_string_compare(rope, rope) == 0);
    assert(string_get(rope, 6) == 'w');
    assert(jsSubstring(&ctx, rope, 6, 1) == vm.texts.smallStrings.singleCharacterStrings['w']);
    assert(JSString_isNonSubstringRope(rope));

    testCountedSteps = 0;
    uint32_t streamRopeHash = js_rope_hash_stream(&vm, rope);
    assert(JSString_isNonSubstringRope(rope));
    assert(testCountedSteps == 11);

    testCountedSteps = 0;
    uint32_t ropeHash = js_string_hash(&vm, rope);
    assert(ropeHash == streamRopeHash && !JSString_isRope(rope));
    assert(testCountedSteps == 11);
    testCountedSteps = 0;
    assert(js_string_hash(&vm, rope) == ropeHash);
    assert(testCountedSteps == 0);

    JSString *flatHelloWorld = make8(&vm, "hello-world");
    testCountedSteps = 0;
    assert(js_string_hash(&vm, flatHelloWorld) == ropeHash);
    assert(testCountedSteps == 11);
    testCountedSteps = 0;
    assert(js_string_hash(&vm, flatHelloWorld) == ropeHash);
    assert(testCountedSteps == 0);

    const uint16_t wideLatin[] = { 'w', 'o', 'r', 'l', 'd' };
    JSString *wideLatinRope = jsString2(&ctx, left, make16(&vm, wideLatin, 5));
    assert(wideLatinRope && JSString_isNonSubstringRope(wideLatinRope) && !JSString_is8Bit(wideLatinRope));
    assert(js_rope_hash_stream(&vm, wideLatinRope) == ropeHash);
    assert(JSString_isNonSubstringRope(wideLatinRope));
    assert(js_string_hash(&vm, wideLatinRope) == ropeHash);
    assert(!JSString_isRope(wideLatinRope));
    testCountedSteps = 0;
    assert(js_string_hash(&vm, wideLatinRope) == ropeHash);
    assert(testCountedSteps == 0);

    const uint16_t wideTail[] = { 0x03b1, 0x03b2 };
    const uint16_t mixedExpected[] = { 'h', 'e', 'l', 'l', 'o', '-', 0x03b1, 0x03b2 };
    uint32_t mixedHash = StringView_hash((StringView){ mixedExpected, 8, false });
    JSString *mixedRope = jsString2(&ctx, left, make16(&vm, wideTail, 2));
    assert(mixedRope && JSString_isNonSubstringRope(mixedRope));
    assert(js_rope_hash_stream(&vm, mixedRope) == mixedHash);
    assert(JSString_isNonSubstringRope(mixedRope));
    assert(js_string_hash(&vm, mixedRope) == mixedHash);
    assert(!JSString_isRope(mixedRope));
    testCountedSteps = 0;
    assert(js_string_hash(&vm, mixedRope) == mixedHash);
    assert(testCountedSteps == 0);

    JSString *sub = jsSubstring(&ctx, flatHelloWorld, 6, 5);
    assert(sub && JSString_isSubstring(sub));
    assert(js_rope_hash_stream(&vm, sub) == StringView_hash(view("world")));
    assert(JSString_isSubstring(sub));
    testCountedSteps = 0;
    assert(js_string_hash(&vm, sub) == StringView_hash(view("world")));
    assert(testCountedSteps == 5 && !JSString_isRope(sub));
    testCountedSteps = 0;
    assert(js_string_hash(&vm, sub) == StringView_hash(view("world")));
    assert(testCountedSteps == 0);

    StringBuffer emptySb;
    assert(!string_buffer_init(&ctx, &emptySb, 0));
    assert(!emptySb.letters && !emptySb.size);
    assert(!string_buffer_write8(&emptySb, (const uint8_t *)"", 0));
    assert(!string_buffer_write16(&emptySb, wideTail, 0));
    assert(!emptySb.letters);
    JSValue emptySbOut = string_buffer_end(&emptySb);
    assert(!JS_IsException(emptySbOut) && JS_VALUE_GET_STRING(emptySbOut) == vm.texts.smallStrings.emptyString);
    JS_FreeValue(&ctx, emptySbOut);

    StringBuffer growSb;
    assert(!string_buffer_init(&ctx, &growSb, 0));
    assert(!growSb.letters);
    assert(!string_buffer_puts8(&growSb, "ab"));
    assert(!string_buffer_putc16(&growSb, 0x03b1));
    JSValue growSbOut = string_buffer_end(&growSb);
    const uint16_t growExpected[] = { 'a', 'b', 0x03b1 };
    assert(!JS_IsException(growSbOut));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(growSbOut)), (StringView){ growExpected, 3, false }));
    JS_FreeValue(&ctx, growSbOut);

    StringBuffer sb;
    assert(!string_buffer_init(&ctx, &sb, 16));
    uint64_t dupsBefore = testDupCalls;
    assert(!string_buffer_concat_value(&sb, JSValue_fromCell(left)));
    assert(!string_buffer_concat_value(&sb, JSValue_fromCell(right)));
    assert(testDupCalls == dupsBefore);
    JSValue sbOut = string_buffer_end(&sb);
    assert(!JS_IsException(sbOut));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(sbOut)), view("hello-world")));
    JS_FreeValue(&ctx, sbOut);

    char baseChars[360];
    memset(baseChars, 'q', sizeof baseChars);
    baseChars[0] = 'P';
    baseChars[359] = 'S';
    StringImpl *sliceBase = StringImpl_create8((const Latin1Character *)baseChars, sizeof baseChars);
    assert(sliceBase);
    StringImpl *sliceImplA = StringImpl_createSubstringSharingImpl(sliceBase, 8, 320);
    StringImpl *sliceImplB = StringImpl_createSubstringSharingImpl(sliceBase, 8, 320);
    StringImpl_deref(&vm, sliceBase);
    assert(sliceImplA && sliceImplB);
    JSString *sliceCellA = JSString_create(&vm, sliceImplA);
    JSString *sliceCellB = JSString_create(&vm, sliceImplB);
    assert(sliceCellA && sliceCellB);
    size_t extraBefore = vm.heap->bytesAllocatedThisCycle;
    StringImpl *sliceAtomA = JSString_tryResolveToAtom(&vm, sliceCellA);
    assert(sliceAtomA && sliceAtomA != sliceImplA && StringImpl_isAtom(sliceAtomA));
    assert(StringImpl_cost(sliceAtomA) == 0);
    assert(vm.heap->bytesAllocatedThisCycle >= extraBefore + 320);
    size_t extraAfterA = vm.heap->bytesAllocatedThisCycle;
    StringImpl *sliceAtomB = JSString_tryResolveToAtom(&vm, sliceCellB);
    assert(sliceAtomB == sliceAtomA);
    assert(vm.heap->bytesAllocatedThisCycle == extraAfterA);

    AtomStringTable *t = VM_atomStringTable(&vm);
    StringImpl *fooAtom = AtomStringImpl_add(t, view("foobar"));
    StringImpl *barAtom = AtomStringImpl_add(t, view("bazqux"));
    assert(fooAtom && barAtom);
    JSString *fooA = JSString_create(&vm, StringImpl_ref(fooAtom));
    JSString *fooB = JSString_create(&vm, StringImpl_ref(fooAtom));
    JSString *barA = JSString_create(&vm, StringImpl_ref(barAtom));
    assert(fooA != fooB);
    assert(JSString_isDefinitelyAtom(fooA) && JSString_isDefinitelyAtom(fooB) && JSString_isDefinitelyAtom(barA));
    assert(JSCell_sameText(&fooA->cell, &fooB->cell));
    assert(!JSCell_sameText(&fooA->cell, &barA->cell));

    JSString *cachedA = jsStringFromImpl(&vm, StringImpl_ref(fooAtom));
    JSString *cachedB = jsStringFromImpl(&vm, StringImpl_ref(fooAtom));
    assert(cachedA && cachedA == cachedB);
    assert(JSAtom_toJSString(&ctx, fooAtom->atom) == cachedA);
    assert(js_name_letters(&ctx, fooAtom->atom) == cachedA);
    assert(js_name_cell(&vm, fooAtom->atom) == cachedA);
    StringImpl_deref(&vm, fooAtom);
    StringImpl_deref(&vm, barAtom);

    Symbol *symNone = Symbol_create(&ctx, NULL);
    assert(symNone);
    assert(!JSCell_sameText(&symNone->cell, &left->cell));
    JSString *descNone = Symbol_descriptiveString(&ctx, symNone);
    assert(descNone && !JSString_isRope(descNone) && JSString_is8Bit(descNone));
    assert(StringView_equal(StringImpl_view(JSString_valueInternal(descNone)), view("Symbol()")));
    assert(!symNone->description);
    assert(Symbol_descriptiveString(&ctx, symNone) == descNone);

    Symbol *symEmpty = Symbol_create(&ctx, jsEmptyString(&vm));
    assert(symEmpty);
    JSString *descEmpty = Symbol_descriptiveString(&ctx, symEmpty);
    assert(descEmpty && !JSString_isRope(descEmpty) && JSString_is8Bit(descEmpty));
    assert(StringView_equal(StringImpl_view(JSString_valueInternal(descEmpty)), view("Symbol()")));
    assert(!symEmpty->description);

    Symbol *symAscii = Symbol_create(&ctx, make8(&vm, "tag"));
    assert(symAscii);
    JSString *descAscii = Symbol_descriptiveString(&ctx, symAscii);
    assert(descAscii && !JSString_isRope(descAscii) && JSString_is8Bit(descAscii));
    assert(StringView_equal(StringImpl_view(JSString_valueInternal(descAscii)), view("Symbol(tag)")));
    assert(!symAscii->description);
    assert(Symbol_descriptiveString(&ctx, symAscii) == descAscii);

    const uint16_t wideTag[] = { 0x03b1, 0x03b2 };
    const uint16_t wideExpected[] = { 'S', 'y', 'm', 'b', 'o', 'l', '(', 0x03b1, 0x03b2, ')' };
    Symbol *symWide = Symbol_create(&ctx, make16(&vm, wideTag, 2));
    assert(symWide);
    JSString *descWide = Symbol_descriptiveString(&ctx, symWide);
    assert(descWide && !JSString_isRope(descWide) && !JSString_is8Bit(descWide));
    assert(StringView_equal(StringImpl_view(JSString_valueInternal(descWide)), (StringView){ wideExpected, 10, false }));
    assert(!symWide->description);
    assert(Symbol_descriptiveString(&ctx, symWide) == descWide);

    JSValue regSym = JS_NewSymbol(&ctx, "regKey", true);
    assert(!JS_IsException(regSym));
    JSAtom regAtom = js_get_atom_index(&vm, JS_VALUE_GET_PTR(regSym));
    assert(js_name_letters(&ctx, regAtom) == NULL);
    JSValue wrappedSym = js_wrap_text(&ctx, "Symbol(", JS_VALUE_GET_PTR(regSym), ")");
    assert(!JS_IsException(wrappedSym) && !js_text_is_wide(JS_VALUE_GET_STRING(wrappedSym)));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(wrappedSym)), view("Symbol(regKey)")));
    JS_FreeValue(&ctx, wrappedSym);
    JSValue bracketedSym = js_wrap_text(&ctx, "[", js_atom_string(&vm, regAtom), "]");
    assert(!JS_IsException(bracketedSym));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(bracketedSym)), view("[regKey]")));
    JS_FreeValue(&ctx, bracketedSym);
    JSValue keyForText = js_symbol_text(&ctx, JS_VALUE_GET_PTR(regSym));
    assert(!JS_IsException(keyForText));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(keyForText)), view("regKey")));
    JS_FreeValue(&ctx, keyForText);
    JS_FreeValue(&ctx, regSym);

    JSValue bareSym = JS_NewSymbol(&ctx, NULL, false);
    JSValue wrappedBare = js_wrap_text(&ctx, "Symbol(", JS_VALUE_GET_PTR(bareSym), ")");
    assert(!JS_IsException(wrappedBare) && !js_text_is_wide(JS_VALUE_GET_STRING(wrappedBare)));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(wrappedBare)), view("Symbol()")));
    JS_FreeValue(&ctx, wrappedBare);
    JS_FreeValue(&ctx, bareSym);

    JSValue wrappedWide = js_wrap_text(&ctx, "Symbol(", (JSString *)(void *)symWide, ")");
    assert(!JS_IsException(wrappedWide) && js_text_is_wide(JS_VALUE_GET_STRING(wrappedWide)));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(wrappedWide)), (StringView){ wideExpected, 10, false }));
    JS_FreeValue(&ctx, wrappedWide);

    JSValue concat3 = JS_ConcatString3(&ctx, "<", JS_ConcatString(&ctx, JS_NewStringLen(&ctx, "ab", 2), JS_NewStringLen(&ctx, "cd", 2)), ">");
    assert(!JS_IsException(concat3));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(concat3)), view("<abcd>")));
    JS_FreeValue(&ctx, concat3);

    JSString *joinRope = jsString2(&ctx, left, right);
    assert(joinRope && JSString_isNonSubstringRope(joinRope));
    assert(!vm.heap->protectedValues.size);
    JSStringJoiner singleJoiner;
    JSStringJoiner_begin(&singleJoiner, &vm, view(","));
    assert(JSStringJoiner_append(&ctx, &singleJoiner, JSValue_fromCell(joinRope)));
    assert(JSString_isNonSubstringRope(joinRope));
    assert(vm.heap->protectedValues.size == 1);
    JSString *singleOut = JSStringJoiner_join(&ctx, &singleJoiner);
    assert(singleOut == joinRope);
    assert(JSString_isNonSubstringRope(joinRope));
    JSStringJoiner_end(&singleJoiner);
    assert(!vm.heap->protectedValues.size);

    JSStringJoiner mixedJoiner;
    JSStringJoiner_begin(&mixedJoiner, &vm, view("|"));
    assert(JSStringJoiner_append(&ctx, &mixedJoiner, JSValue_fromCell(joinRope)));
    assert(JSStringJoiner_append(&ctx, &mixedJoiner, JSValue_fromCell(joinRope)));
    assert(vm.heap->protectedValues.size == 1);
    JSStringJoiner_appendDouble(&mixedJoiner, 1.5);
    assert(JSString_isNonSubstringRope(joinRope));
    JSString *mixedOut = JSStringJoiner_join(&ctx, &mixedJoiner);
    assert(mixedOut && JSString_isNonSubstringRope(joinRope));
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, mixedOut)), view("hello-world|hello-world|1.5")));
    JSStringJoiner_end(&mixedJoiner);
    assert(!vm.heap->protectedValues.size);

    const uint16_t wideA[] = { 0x03b1 }, wideB[] = { 0x03b2 };
    JSString *wideRope = jsString2(&ctx, make16(&vm, wideA, 1), make16(&vm, wideB, 1));
    assert(wideRope && JSString_isNonSubstringRope(wideRope));
    JSStringJoiner wideJoiner;
    JSStringJoiner_begin(&wideJoiner, &vm, view(":"));
    assert(JSStringJoiner_append(&ctx, &wideJoiner, JSValue_fromCell(joinRope)));
    assert(JSStringJoiner_append(&ctx, &wideJoiner, JSValue_fromCell(wideRope)));
    assert(vm.heap->protectedValues.size == 2);
    JSString *wideOut = JSStringJoiner_join(&ctx, &wideJoiner);
    assert(wideOut && !JSString_is8Bit(wideOut));
    assert(JSString_isNonSubstringRope(joinRope) && JSString_isNonSubstringRope(wideRope));
    const uint16_t wideJoinExpected[] = { 'h', 'e', 'l', 'l', 'o', '-', 'w', 'o', 'r', 'l', 'd', ':', 0x03b1, 0x03b2 };
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, wideOut)), (StringView){ wideJoinExpected, 14, false }));
    JSStringJoiner_end(&wideJoiner);
    assert(!vm.heap->protectedValues.size);

    JSStringJoiner emptySepJoiner;
    JSStringJoiner_begin(&emptySepJoiner, &vm, view(""));
    for (int i = 0; i < 5; ++i)
        JSStringJoiner_appendEmptyString(&emptySepJoiner);
    assert(emptySepJoiner.size == 1 && emptySepJoiner.stringsCount == 5 && emptySepJoiner.strings[0].additional == 4);
    assert(JSStringJoiner_join(&ctx, &emptySepJoiner) == vm.texts.smallStrings.emptyString);
    JSStringJoiner_end(&emptySepJoiner);

    JSStringJoiner commaEmptyJoiner;
    JSStringJoiner_begin(&commaEmptyJoiner, &vm, view(","));
    assert(JSStringJoiner_append(&ctx, &commaEmptyJoiner, JSValue_fromCell(vm.texts.smallStrings.emptyString)));
    assert(JSStringJoiner_append(&ctx, &commaEmptyJoiner, ValueNull));
    assert(JSStringJoiner_append(&ctx, &commaEmptyJoiner, ValueUndefined));
    assert(commaEmptyJoiner.size == 1 && commaEmptyJoiner.stringsCount == 3 && commaEmptyJoiner.strings[0].additional == 2);
    JSString *commaEmptyOut = JSStringJoiner_join(&ctx, &commaEmptyJoiner);
    assert(commaEmptyOut && StringView_equal(StringImpl_view(JSString_value(&ctx, commaEmptyOut)), view(",,")));
    JSStringJoiner_end(&commaEmptyJoiner);

    JSStringJoiner manyRopes;
    JSStringJoiner_begin(&manyRopes, &vm, view(","));
    JSString *ropeItems[20];
    char expectedMany[256];
    size_t expectedLen = 0;
    for (int i = 0; i < 20; ++i) {
        char head[8], tail[8];
        snprintf(head, sizeof head, "L%02d", i);
        snprintf(tail, sizeof tail, "R%02d", i);
        ropeItems[i] = jsString2(&ctx, make8(&vm, head), make8(&vm, tail));
        assert(ropeItems[i] && JSString_isNonSubstringRope(ropeItems[i]));
        assert(JSStringJoiner_append(&ctx, &manyRopes, JSValue_fromCell(ropeItems[i])));
        if (i)
            expectedMany[expectedLen++] = ',';
        int written = snprintf(expectedMany + expectedLen, sizeof expectedMany - expectedLen, "L%02dR%02d", i, i);
        assert(written == 6);
        expectedLen += (size_t)written;
    }
    expectedMany[expectedLen] = 0;
    assert(manyRopes.size == 20 && vm.heap->protectedValues.size == 20);
    JSString *manyOut = JSStringJoiner_join(&ctx, &manyRopes);
    assert(manyOut && StringView_equal(StringImpl_view(JSString_value(&ctx, manyOut)), (StringView){ expectedMany, (uint32_t)expectedLen, true }));
    for (int i = 0; i < 20; ++i)
        assert(JSString_isNonSubstringRope(ropeItems[i]));
    JSStringJoiner_end(&manyRopes);
    assert(!vm.heap->protectedValues.size);

    JSString *p0 = make8(&vm, "aa"), *p1 = make8(&vm, "bb"), *p2 = make8(&vm, "cc"), *p3 = make8(&vm, "dd"), *p4 = make8(&vm, "ee");
    JSString *pieces3[] = { p0, p1, p2 };
    JSString *three = jsStringFromPieces(&ctx, pieces3, 3);
    assert(three && JSString_isNonSubstringRope(three));
    assert(JSRopeString_fiber0((const JSRopeString *)three) == p0);
    assert(JSRopeString_fiber1((const JSRopeString *)three) == p1);
    assert(JSRopeString_fiber2((const JSRopeString *)three) == p2);
    assert(JSString_tryGetCharAt(three, 0) == 'a' && JSString_tryGetCharAt(three, 2) == 'b' && JSString_tryGetCharAt(three, 4) == 'c');
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, three)), view("aabbcc")));
    JSString *pieces5[] = { jsEmptyString(&vm), p0, p1, p2, p3, p4 };
    JSString *five = jsStringFromPieces(&ctx, pieces5, 6);
    assert(five && StringView_equal(StringImpl_view(JSString_value(&ctx, five)), view("aabbccddee")));
    JSString *piecesEmpty[] = { jsEmptyString(&vm), jsEmptyString(&vm) };
    assert(jsStringFromPieces(&ctx, piecesEmpty, 2) == jsEmptyString(&vm));
    assert(jsStringFromPieces(&ctx, pieces3, 1) == p0);

    uint32_t tableCountBefore = t->count, atomCountBefore = t->atomCount;
    JSValue idxFlatVal = JS_NewStringLen(&ctx, "12345", 5);
    assert(!JS_IsException(idxFlatVal));
    JSAtom idxFlatAtom = JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(idxFlatVal));
    assert(idxFlatAtom == (JSAtom_tagInt | 12345));
    assert(t->count == tableCountBefore && t->atomCount == atomCountBefore);
    assert(!AtomStringImpl_lookUp(t, view("12345")));

    JSValue idxRopeVal = JS_ConcatString(&ctx, JS_NewStringLen(&ctx, "12", 2), JS_NewStringLen(&ctx, "345", 3));
    assert(!JS_IsException(idxRopeVal) && JSString_isNonSubstringRope(JS_VALUE_GET_STRING(idxRopeVal)));
    JSAtom idxRopeAtom = JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(idxRopeVal));
    assert(idxRopeAtom == (JSAtom_tagInt | 12345));
    assert(t->count == tableCountBefore && t->atomCount == atomCountBefore);
    assert(!AtomStringImpl_lookUp(t, view("12345")));

    JSValue zeroVal = JS_NewStringLen(&ctx, "0", 1);
    assert(JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(zeroVal)) == JSAtom_tagInt);
    JSValue maxIdxVal = JS_NewStringLen(&ctx, "2147483647", 10);
    assert(JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(maxIdxVal)) == UINT32_MAX);
    assert(t->count == tableCountBefore && t->atomCount == atomCountBefore);

    JSValue leadingZeroVal = JS_NewStringLen(&ctx, "01", 2);
    JSAtom leadingZeroAtom = JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(leadingZeroVal));
    assert(leadingZeroAtom && !JSAtom_isInt(leadingZeroAtom));
    assert(AtomStringImpl_lookUp(t, view("01")) == JSAtom_impl(&vm, leadingZeroAtom));
    JS_FreeAtom(&ctx, leadingZeroAtom);
    JSValue overMaxVal = JS_NewStringLen(&ctx, "2147483648", 10);
    JSAtom overMaxAtom = JS_NewAtomStr(&ctx, JS_VALUE_GET_STRING(overMaxVal));
    assert(overMaxAtom && !JSAtom_isInt(overMaxAtom));
    assert(AtomStringImpl_lookUp(t, view("2147483648")) == JSAtom_impl(&vm, overMaxAtom));
    JS_FreeAtom(&ctx, overMaxAtom);

    JSValue asciiVal = JS_NewStringLen(&ctx, "hello-ascii", 11);
    assert(!JS_IsException(asciiVal));
    StringImpl *asciiImpl = JSString_valueInternal(JS_VALUE_GET_STRING(asciiVal));
    uint32_t asciiRefsBefore = asciiImpl->refCount;
    const char *rawAscii = (const char *)str8(JS_VALUE_GET_STRING(asciiVal));
    size_t cLen = 0;
    const char *cStr = JS_ToCStringLen2(&ctx, &cLen, asciiVal, false);
    assert(cStr == rawAscii && cLen == 11 && cStr[11] == '\0' && !memcmp(cStr, "hello-ascii", 11));
    assert(asciiImpl->refCount == asciiRefsBefore + StringImpl_refCountIncrement);
    JS_FreeCString(&ctx, cStr);
    assert(asciiImpl->refCount == asciiRefsBefore);
    JS_FreeValue(&ctx, asciiVal);

    JSValue asciiRopeVal = JS_ConcatString(&ctx, JS_NewStringLen(&ctx, "rope-", 5), JS_NewStringLen(&ctx, "ascii", 5));
    assert(!JS_IsException(asciiRopeVal) && JSString_isNonSubstringRope(JS_VALUE_GET_STRING(asciiRopeVal)));
    const char *cRope1 = JS_ToCStringLen2(&ctx, &cLen, asciiRopeVal, false);
    assert(cRope1 && cLen == 10 && cRope1[10] == '\0' && !memcmp(cRope1, "rope-ascii", 10));
    StringImpl *ropeResolvedImpl = JSString_valueInternal(JS_VALUE_GET_STRING(asciiRopeVal));
    assert(cRope1 == (const char *)ropeResolvedImpl->data);
    uint32_t ropeRefsAfter1 = ropeResolvedImpl->refCount;
    const char *cRope2 = JS_ToCStringLen2(&ctx, &cLen, asciiRopeVal, false);
    assert(cRope2 == cRope1 && ropeResolvedImpl->refCount == ropeRefsAfter1 + StringImpl_refCountIncrement);
    JS_FreeCString(&ctx, cRope2);
    JS_FreeCString(&ctx, cRope1);
    JS_FreeValue(&ctx, asciiRopeVal);

    JSString *sbRope = jsString2(&ctx, make8(&vm, "buf-"), make8(&vm, "rope"));
    StringBuffer ropeSb;
    assert(!string_buffer_init(&ctx, &ropeSb, 0));
    assert(!string_buffer_concat_value(&ropeSb, JSValue_fromCell(sbRope)));
    assert(JSString_isNonSubstringRope(sbRope));
    JSValue ropeSbOut = string_buffer_end(&ropeSb);
    assert(!JS_IsException(ropeSbOut) && StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(ropeSbOut)), view("buf-rope")));
    JS_FreeValue(&ctx, ropeSbOut);

    JSString *nonTerm = make8(&vm, "not-terminated");
    JSValue nonTermVal = js_text_value(&ctx, nonTerm);
    const char *rawNonTerm = (const char *)JSString_valueInternal(nonTerm)->data;
    const char *cNonTerm = JS_ToCStringLen2(&ctx, &cLen, nonTermVal, false);
    assert(cNonTerm && cNonTerm != rawNonTerm && cLen == 14 && cNonTerm[14] == '\0' && !memcmp(cNonTerm, "not-terminated", 14));
    JS_FreeCString(&ctx, cNonTerm);
    JS_FreeValue(&ctx, nonTermVal);

    JSValue latinVal = JS_NewStringLen(&ctx, "caf\xc3\xa9", 5);
    assert(!JS_IsException(latinVal));
    const char *rawLatin = (const char *)str8(JS_VALUE_GET_STRING(latinVal));
    const char *cLatin = JS_ToCStringLen2(&ctx, &cLen, latinVal, false);
    assert(cLatin && cLatin != rawLatin && cLen == 5 && cLatin[5] == '\0' && !memcmp(cLatin, "caf\xc3\xa9", 5));
    JS_FreeCString(&ctx, cLatin);
    JS_FreeValue(&ctx, latinVal);

    JSString *deepA = make8(&vm, "x"), *deepB = make8(&vm, "x");
    char deepExpected[81];
    deepExpected[0] = 'x';
    for (int i = 1; i <= 80; ++i) {
        char ch[2] = { (char)('a' + (i % 26)), 0 };
        deepExpected[i] = ch[0];
        deepA = jsString2(&ctx, deepA, make8(&vm, ch));
        deepB = jsString2(&ctx, deepB, make8(&vm, ch));
    }
    assert(js_rope_hash_stream(&vm, deepA) == StringView_hash((StringView){ deepExpected, 81, true }));
    assert(!js_rope_has_wide_from(deepA, 0));

    failNextTerminated = 1;
    assert(js_string_hash(&vm, deepA) == StringView_hash((StringView){ deepExpected, 81, true }));
    assert(!failNextTerminated && JSString_isNonSubstringRope(deepA));

    failNextTerminated = 2;
    assert(JSCell_sameText(&deepA->cell, &deepB->cell));
    assert(JSString_isNonSubstringRope(deepA) && JSString_isNonSubstringRope(deepB));
    failNextTerminated = 0;

    JSString *diffRopeA = jsString2(&ctx, make8(&vm, "ab"), make8(&vm, "cd"));
    JSString *diffRopeB = jsString2(&ctx, make8(&vm, "ab"), make8(&vm, "ce"));
    JSString *eqRopeA = jsString2(&ctx, make8(&vm, "a"), make8(&vm, "bcd"));
    failNextTerminated = 2;
    assert(JSCell_sameText(&diffRopeA->cell, &eqRopeA->cell));
    assert(JSString_isNonSubstringRope(diffRopeA) && JSString_isNonSubstringRope(eqRopeA));
    failNextTerminated = 2;
    assert(!JSCell_sameText(&diffRopeA->cell, &diffRopeB->cell));
    assert(JSString_isNonSubstringRope(diffRopeA) && JSString_isNonSubstringRope(diffRopeB));
    failNextTerminated = 2;
    assert(js_string_memcmp(diffRopeA, eqRopeA, 4) == 0);
    failNextTerminated = 2;
    assert(js_string_memcmp(diffRopeA, diffRopeB, 4) < 0);
    failNextTerminated = 2;
    assert(js_string_compare(diffRopeA, diffRopeB) < 0);
    failNextTerminated = 2;
    assert(js_string_compare(diffRopeB, diffRopeA) > 0);
    failNextTerminated = 2;
    assert(js_string_compare(diffRopeA, eqRopeA) == 0);
    assert(JSString_isNonSubstringRope(diffRopeA) && JSString_isNonSubstringRope(diffRopeB) && JSString_isNonSubstringRope(eqRopeA));
    failNextTerminated = 0;

    JSString *nestedParent = jsString2(&ctx, diffRopeA, make8(&vm, "TAIL"));
    assert(jsSubstring(&ctx, nestedParent, 0, 4) == diffRopeA);
    assert(JSString_isNonSubstringRope(nestedParent) && JSString_isNonSubstringRope(diffRopeA));

    JSString *nestedPrefix = jsString2(&ctx, jsString2(&ctx, make8(&vm, "abcd"), make8(&vm, "LARGE-BODY")), make8(&vm, "SUFFIX"));
    JSString *nestedSlice3 = jsSubstring(&ctx, nestedPrefix, 0, 3);
    assert(nestedSlice3 && JSString_isNonSubstringRope(nestedPrefix));
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, nestedSlice3)), view("abc")));

    failNextUninitialized = 1;
    assert(repeatCharacter(&ctx, 'z', 0) == vm.texts.smallStrings.emptyString);
    assert(repeatCharacter(&ctx, 'z', 1) == vm.texts.smallStrings.singleCharacterStrings['z']);
    assert(failNextUninitialized == 1);
    failNextUninitialized = 0;

    JSValue wrapRopeIn = JS_ConcatString(&ctx, JS_NewStringLen(&ctx, "tag-", 4), JS_NewStringLen(&ctx, "rope", 4));
    assert(!JS_IsException(wrapRopeIn) && JSString_isNonSubstringRope(JS_VALUE_GET_STRING(wrapRopeIn)));
    JSValue wrapRopeOut = js_wrap_text(&ctx, "[object ", JS_VALUE_GET_STRING(wrapRopeIn), "]");
    assert(!JS_IsException(wrapRopeOut) && JSString_isNonSubstringRope(JS_VALUE_GET_STRING(wrapRopeIn)));
    assert(StringView_equal(js_view_of_text(JS_VALUE_GET_STRING(wrapRopeOut)), view("[object tag-rope]")));
    JS_FreeValue(&ctx, wrapRopeOut);
    JS_FreeValue(&ctx, wrapRopeIn);

    const uint16_t hiSurr[] = { 0xd83d }, loSurr[] = { 0xde00 };
    JSString *surrRope = jsString2(&ctx, make16(&vm, hiSurr, 1), make16(&vm, loSurr, 1));
    int surrIdx = 0;
    failNextUninitialized = 1;
    failNextTerminated = 1;
    assert(string_getc(surrRope, &surrIdx) == 0x1f600 && surrIdx == 2 && JSString_isNonSubstringRope(surrRope));
    failNextUninitialized = 0;
    failNextTerminated = 0;

    JSString *nestedSurrRope = jsString2(&ctx, jsString2(&ctx, make8(&vm, "A"), make16(&vm, hiSurr, 1)), make16(&vm, loSurr, 1));
    int nestedSurrIdx = 1;
    failNextUninitialized = 2;
    assert(string_getc(nestedSurrRope, &nestedSurrIdx) == 0x1f600 && nestedSurrIdx == 3 && JSString_isNonSubstringRope(nestedSurrRope));
    failNextUninitialized = 0;
    nestedSurrIdx = 1;
    assert(string_getc(nestedSurrRope, &nestedSurrIdx) == 0x1f600 && nestedSurrIdx == 3 && !JSString_isRope(nestedSurrRope));

    JSString *prefix2 = make8(&vm, "xy");
    JSString *payload = make8(&vm, "0123456789abcdef");
    JSString *prefixPayload = jsString2(&ctx, prefix2, payload);
    assert(jsSubstring(&ctx, prefixPayload, 0, 2) == prefix2);
    assert(JSString_isNonSubstringRope(prefixPayload));
    JSString *inner2 = jsSubstring(&ctx, prefixPayload, 4, 2);
    assert(inner2 && JSString_isNonSubstringRope(prefixPayload));
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, inner2)), view("23")));
    JSString *tailSlice = jsSubstring(&ctx, prefixPayload, 2, 16);
    assert(tailSlice == payload && JSString_isNonSubstringRope(prefixPayload));

    JSString *tri = jsString3(&ctx, make8(&vm, "ab"), make8(&vm, "cd"), make8(&vm, "ef"));
    assert(tri && JSString_isNonSubstringRope(tri));
    JSString *triTail = jsSubstring(&ctx, tri, 4, 2);
    assert(triTail && JSString_isNonSubstringRope(tri));
    assert(StringView_equal(StringImpl_view(JSString_value(&ctx, triTail)), view("ef")));
    JSString *triCross = jsSubstring(&ctx, tri, 3, 2);
    assert(triCross && StringView_equal(StringImpl_view(JSString_value(&ctx, triCross)), view("de")));

    assert(JSString_isNonSubstringRope(deepA));
    JSString *deepFirst = jsSubstring(&ctx, deepA, 0, 1);
    assert(deepFirst == vm.texts.smallStrings.singleCharacterStrings['x'] && !JSString_isRope(deepA));

    void *wideRoom = NULL;
    JSString *wideEmpty = js_text_begin(&ctx, 4, true, &wideRoom);
    assert(wideEmpty);
    wideEmpty = js_text_finish(&ctx, wideEmpty, 0);
    Symbol *symWideEmpty = Symbol_create(&ctx, wideEmpty);
    js_free_string(&vm, wideEmpty);
    assert(symWideEmpty && js_text_length((JSString *)(void *)symWideEmpty) == 0 && !js_text_is_wide((JSString *)(void *)symWideEmpty));
    assert(js_text_length((JSString *)(void *)symNone) == 0 && js_text_is_wide((JSString *)(void *)symNone));

    JSValue narrowRopeForU16 = JS_ConcatString(&ctx, JS_NewStringLen(&ctx, "ab", 2), JS_NewStringLen(&ctx, "cd", 2));
    assert(!JS_IsException(narrowRopeForU16) && JSString_isNonSubstringRope(JS_VALUE_GET_STRING(narrowRopeForU16)));
    size_t u16Len = 0;
    const uint16_t *u16Ptr = JS_ToCStringLenUTF16(&ctx, &u16Len, narrowRopeForU16);
    const uint16_t u16Expected[] = { 'a', 'b', 'c', 'd' };
    assert(u16Ptr && u16Len == 4 && !memcmp(u16Ptr, u16Expected, sizeof u16Expected));
    assert(JSString_isNonSubstringRope(JS_VALUE_GET_STRING(narrowRopeForU16)));
    JS_FreeCStringUTF16(&ctx, u16Ptr);
    JS_FreeValue(&ctx, narrowRopeForU16);

    JSStringJoiner emptyRunWithText;
    JSStringJoiner_begin(&emptyRunWithText, &vm, view(""));
    assert(JSStringJoiner_append(&ctx, &emptyRunWithText, JSValue_fromCell(make8(&vm, "pre"))));
    for (int i = 0; i < 1000; ++i)
        JSStringJoiner_appendEmptyString(&emptyRunWithText);
    assert(JSStringJoiner_append(&ctx, &emptyRunWithText, JSValue_fromCell(make8(&vm, "post"))));
    assert(emptyRunWithText.size == 3 && emptyRunWithText.strings[1].additional == 999);
    JSString *emptyRunOut = JSStringJoiner_join(&ctx, &emptyRunWithText);
    assert(emptyRunOut && StringView_equal(StringImpl_view(JSString_value(&ctx, emptyRunOut)), view("prepost")));
    JSStringJoiner_end(&emptyRunWithText);

    assert(!vm.fields.exception && ctx.exception == ValueEmpty);
    Heap_destroy(vm.heap);
    vm.heap = NULL;
    VMTexts_end(&vm, &vm.texts);

    static VM failVm;
    memset(&failVm, 0, sizeof failVm);
    failVm.fields.softStackLimit = (uint8_t *)__builtin_frame_address(0) - 256 * 1024;
    failVm.heap = Heap_create(&failVm, HeapType_Large);
    assert(failVm.heap);
    failNextCreate8 = 1;
    assert(!VMTexts_initialize(&failVm, &failVm.texts, NULL, NULL));
    assert(!failNextCreate8 && !failVm.heap->deferralDepth && !failVm.texts.smallStrings.emptyString);
    Heap_destroy(failVm.heap);
    failVm.heap = NULL;
    VMTexts_end(&failVm, &failVm.texts);
}

int main(void)
{
    static VM vm;
    checkNames(&vm);
    uint16_t wide[] = { 0x100, 'x', 0 };
    StringImpl *s = StringImpl_create8BitIfPossible(wide, 3);
    assert(s && !StringImpl_is8Bit(s));
    assert(StringImpl_cost(s) == 6 && !StringImpl_cost(s));
    assert(StringImpl_hash(s) == StringView_hash(StringImpl_view(s)));
    StringImpl_ref(s);
    assert(StringImpl_costDuringGC(s) == 3);
    StringImpl_deref(&vm, s);
    JSString cell = { .fiber = (uintptr_t)s };
    JSString_destroy(&vm, &cell.cell);
    JSStringJoiner joiner;
    JSStringJoiner_begin(&joiner, &vm, view(","));
    for (int i = 0; i < 70000; ++i)
        JSStringJoiner_appendEmptyString(&joiner);
    assert(joiner.size == 2 && joiner.stringsCount == 70000 && !joiner.hasOverflowed);
    assert(joiner.strings == joiner.inlineStrings);
    assert(joiner.strings[0].additional == UINT16_MAX && joiner.strings[1].additional == 70000 - (UINT16_MAX + 1) - 1);
    JSStringJoiner_end(&joiner);
    checkHeapTexts();
    return 0;
}
