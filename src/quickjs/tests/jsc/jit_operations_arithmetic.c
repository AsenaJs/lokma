#include "../runtime/NumbersForCode.h"
#include "../runtime/JSBigInt.h"
#include "../runtime/JSString.h"
#include "code_block.h"
#include "operations.h"
#include "profile.h"
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            abort(); \
        } \
    } while (0)

typedef struct TestVM {
    VMFields fields;
    VMBigInts bigInts;
    JSCell typeError;
    JSCell rangeError;
    JSCell oomError;
    JSCell customError;
    JSCell throwingObj;
    JSCell symbolCell;
    JSString throwingRope;
    void **allocs;
    size_t allocCount;
    size_t allocCap;
    int toNumberStringCalls;
} TestVM;

typedef struct MathICCallRecord {
    VM *vm;
    CodeBlock *code;
    JITMathIC *ic;
    uint8_t kind;
    const void *replacement;
    ArithProfile observedBeforeIC;
    int calls;
} MathICCallRecord;

static MathICCallRecord gMathIC;

static TestVM *asTestVM(VM *vm) { return (TestVM *)(void *)vm; }
static TestVM *ctxVM(JSGlobalObject *ctx) { return (TestVM *)(void *)ctx; }
static JSGlobalObject *asCtx(TestVM *vm) { return (JSGlobalObject *)(void *)vm; }
static VM *asVM(TestVM *vm) { return (VM *)(void *)vm; }

VM *JS_GetRuntime(JSGlobalObject *ctx) { return (VM *)(void *)ctx; }
VMFields *VM_fields(VM *vm) { return &asTestVM(vm)->fields; }
VMBigInts *VM_bigInts(VM *vm) { return &asTestVM(vm)->bigInts; }

_Noreturn void Heap_crash(const char *file, int line, const char *what)
{
    fprintf(stderr, "Heap_crash %s:%d: %s\n", file, line, what);
    abort();
}

static void *trackAlloc(TestVM *vm, size_t size)
{
    size_t aligned = (size + 15) & ~(size_t)15;
    if (!aligned)
        aligned = 16;
    void *ptr = aligned_alloc(16, aligned);
    CHECK(ptr != NULL);
    memset(ptr, 0, aligned);
    if (vm->allocCount == vm->allocCap) {
        size_t next = vm->allocCap ? vm->allocCap * 2 : 64;
        void **grown = realloc(vm->allocs, next * sizeof(void *));
        CHECK(grown != NULL);
        vm->allocs = grown;
        vm->allocCap = next;
    }
    vm->allocs[vm->allocCount++] = ptr;
    return ptr;
}

void *Heap_allocate(VM *vm, size_t size, CellAttributes attributes, AllocationFailureMode mode)
{
    (void)attributes;
    (void)mode;
    return trackAlloc(asTestVM(vm), size);
}

static JSValue throwCell(JSGlobalObject *ctx, JSCell *exc)
{
    ctxVM(ctx)->fields.exception = exc;
    return ValueException;
}

JSValue JS_ThrowOutOfMemory(JSGlobalObject *ctx) { return throwCell(ctx, &ctxVM(ctx)->oomError); }

JSValue JS_ThrowRangeError(JSGlobalObject *ctx, const char *fmt, ...)
{
    (void)fmt;
    return throwCell(ctx, &ctxVM(ctx)->rangeError);
}

static JSValue throwTypeError(JSGlobalObject *ctx) { return throwCell(ctx, &ctxVM(ctx)->typeError); }
static JSValue throwCustomError(JSGlobalObject *ctx) { return throwCell(ctx, &ctxVM(ctx)->customError); }

static void clearException(TestVM *vm) { vm->fields.exception = NULL; }

static bool isThrowingObj(TestVM *vm, JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v) == &vm->throwingObj; }
static bool isSymbolVal(TestVM *vm, JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v) == &vm->symbolCell; }
static bool isBigIntVal(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == HeapBigIntType; }
static bool isStringVal(JSValue v) { return JSValue_isCell(v) && JSValue_asCell(v)->type == StringType; }
static JSBigInt *asBigIntVal(JSValue v) { return (JSBigInt *)(void *)JSValue_asCell(v); }
static JSString *asStringVal(JSValue v) { return (JSString *)(void *)JSValue_asCell(v); }

static JSString *makeString8(TestVM *vm, const char *text)
{
    size_t len = strlen(text);
    char *buf = trackAlloc(vm, len + 1);
    memcpy(buf, text, len + 1);
    StringImpl *impl = trackAlloc(vm, sizeof(StringImpl));
    impl->refCount = StringImpl_refCountFlagIsStatic;
    impl->length = (uint32_t)len;
    impl->data = buf;
    impl->hashAndFlags = StringImpl_flagIs8Bit;
    JSString *str = trackAlloc(vm, sizeof(JSString));
    str->cell.structureID = 0x200;
    str->cell.type = StringType;
    str->cell.cellState = DefinitelyWhite;
    str->fiber = (uintptr_t)impl;
    return str;
}

static JSString *makeString16(TestVM *vm, const uint16_t *chars, uint32_t len)
{
    uint16_t *buf = trackAlloc(vm, (size_t)(len + 1) * sizeof(uint16_t));
    if (len)
        memcpy(buf, chars, (size_t)len * sizeof(uint16_t));
    StringImpl *impl = trackAlloc(vm, sizeof(StringImpl));
    impl->refCount = StringImpl_refCountFlagIsStatic;
    impl->length = len;
    impl->data = buf;
    impl->hashAndFlags = 0;
    JSString *str = trackAlloc(vm, sizeof(JSString));
    str->cell.structureID = 0x200;
    str->cell.type = StringType;
    str->cell.cellState = DefinitelyWhite;
    str->fiber = (uintptr_t)impl;
    return str;
}

StringImpl *JSString_value(JSGlobalObject *ctx, JSString *s)
{
    TestVM *vm = ctxVM(ctx);
    if (s == &vm->throwingRope) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    return (StringImpl *)s->fiber;
}

int StringView_compare(StringView a, StringView b)
{
    uint32_t n = a.length < b.length ? a.length : b.length;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t ca = StringView_at(a, i);
        uint16_t cb = StringView_at(b, i);
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (a.length == b.length)
        return 0;
    return a.length < b.length ? -1 : 1;
}

static double numberValue(JSValue v)
{
    return JSValue_isInt32(v) ? (double)JSValue_asInt32(v) : JSValue_asDouble(v);
}

static bool stringViewToDouble(StringView v, double *out)
{
    char buf[128];
    if (v.length >= sizeof(buf))
        return false;
    for (uint32_t i = 0; i < v.length; i++) {
        uint16_t ch = StringView_at(v, i);
        if (ch > 0x7f)
            return false;
        buf[i] = (char)ch;
    }
    buf[v.length] = '\0';
    const char *p = buf;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (*p == '\0') {
        *out = 0.0;
        return true;
    }
    if (strcmp(p, "Infinity") == 0 || strcmp(p, "+Infinity") == 0) {
        *out = INFINITY;
        return true;
    }
    if (strcmp(p, "-Infinity") == 0) {
        *out = -INFINITY;
        return true;
    }
    char *end = NULL;
    double val = strtod(p, &end);
    while (end && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r'))
        end++;
    if (!end || *end != '\0') {
        *out = NAN;
        return true;
    }
    *out = val;
    return true;
}

static JSValue unnormalizedDouble(double d) { return JSValue_fromDouble(purifyNaN(d)); }

double JSValue_toNumberAsDouble(JSGlobalObject *ctx, JSValue v)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, v)) {
        throwCustomError(ctx);
        return NAN;
    }
    if (isSymbolVal(vm, v) || isBigIntVal(v)) {
        throwTypeError(ctx);
        return NAN;
    }
    if (JSValue_isNumber(v))
        return numberValue(v);
    if (v == ValueUndefined)
        return NAN;
    if (v == ValueNull || v == ValueFalse)
        return 0.0;
    if (v == ValueTrue)
        return 1.0;
    if (isStringVal(v)) {
        vm->toNumberStringCalls++;
        StringImpl *impl = JSString_value(ctx, asStringVal(v));
        if (!impl)
            return NAN;
        double d = NAN;
        stringViewToDouble(StringImpl_view(impl), &d);
        return d;
    }
    return NAN;
}

JSValue JSValue_toNumber(JSGlobalObject *ctx, JSValue v)
{
    double d = JSValue_toNumberAsDouble(ctx, v);
    if (ctxVM(ctx)->fields.exception)
        return ValueException;
    return unnormalizedDouble(d);
}

JSValue JSValue_toNumeric(JSGlobalObject *ctx, JSValue v)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, v))
        return throwCustomError(ctx);
    if (isSymbolVal(vm, v))
        return throwTypeError(ctx);
    if (isBigIntVal(v))
        return v;
    return JSValue_toNumber(ctx, v);
}

static uint32_t doubleToUint32(double d)
{
    if (!isfinite(d) || d == 0.0)
        return 0;
    double t = trunc(d);
    double m = fmod(t, 4294967296.0);
    if (m < 0.0)
        m += 4294967296.0;
    return (uint32_t)m;
}

uint32_t JSValue_toUInt32(JSGlobalObject *ctx, JSValue v)
{
    double d = JSValue_toNumberAsDouble(ctx, v);
    if (ctxVM(ctx)->fields.exception)
        return 0;
    return doubleToUint32(d);
}

static int32_t doubleToInt32(double d) { return (int32_t)doubleToUint32(d); }

static bool isBothBigIntOrThrowMismatch(JSGlobalObject *ctx, JSValue a, JSValue b, bool *areBigInts)
{
    bool ab = isBigIntVal(a);
    bool bb = isBigIntVal(b);
    if (ab != bb) {
        throwTypeError(ctx);
        return false;
    }
    *areBigInts = ab;
    return true;
}

JSValue jsAdd(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, left) || isThrowingObj(vm, right))
        return throwCustomError(ctx);
    if (isStringVal(left) && isStringVal(right)) {
        StringImpl *la = JSString_value(ctx, asStringVal(left));
        if (!la)
            return ValueException;
        StringImpl *rb = JSString_value(ctx, asStringVal(right));
        if (!rb)
            return ValueException;
        char buf[128];
        CHECK(la->length + rb->length < sizeof(buf));
        memcpy(buf, la->data, la->length);
        memcpy(buf + la->length, rb->data, rb->length);
        buf[la->length + rb->length] = '\0';
        return JSValue_fromCell(makeString8(vm, buf));
    }
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_add(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) + numberValue(b));
}

JSValue jsSub(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_sub(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) - numberValue(b));
}

JSValue jsMul(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_multiply(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) * numberValue(b));
}

JSValue jsDiv(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_divide(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) / numberValue(b));
}

JSValue jsRemainder(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_remainder(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(fmod(numberValue(a), numberValue(b)));
}

double Math_pow(double base, double exponent)
{
    if (isnan(exponent))
        return NAN;
    if (exponent == 0.0)
        return 1.0;
    if (isnan(base))
        return NAN;
    if (fabs(base) == 1.0 && isinf(exponent))
        return NAN;
    return pow(base, exponent);
}

JSValue jsPow(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_exponentiate(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(Math_pow(numberValue(a), numberValue(b)));
}

JSValue jsBitwiseAnd(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_bitwiseAnd(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return JSValue_fromInt32(doubleToInt32(numberValue(a)) & doubleToInt32(numberValue(b)));
}

JSValue jsBitwiseOr(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_bitwiseOr(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return JSValue_fromInt32(doubleToInt32(numberValue(a)) | doubleToInt32(numberValue(b)));
}

JSValue jsBitwiseXor(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_bitwiseXor(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return JSValue_fromInt32(doubleToInt32(numberValue(a)) ^ doubleToInt32(numberValue(b)));
}

JSValue jsLShift(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_leftShift(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    uint32_t lhs = doubleToUint32(numberValue(a));
    uint32_t shift = doubleToUint32(numberValue(b)) & 31u;
    return JSValue_fromInt32((int32_t)(lhs << shift));
}

JSValue jsRShift(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    bool areBigInts = false;
    if (!isBothBigIntOrThrowMismatch(ctx, a, b, &areBigInts))
        return ValueException;
    if (areBigInts) {
        JSBigInt *r = JSBigInt_signedRightShift(ctx, asBigIntVal(a), asBigIntVal(b));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    int32_t lhs = doubleToInt32(numberValue(a));
    uint32_t shift = doubleToUint32(numberValue(b)) & 31u;
    return JSValue_fromInt32(lhs >> shift);
}

JSValue jsURShift(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return ValueException;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return ValueException;
    if (isBigIntVal(a) || isBigIntVal(b))
        return throwTypeError(ctx);
    uint32_t lhs = doubleToUint32(numberValue(a));
    uint32_t shift = doubleToUint32(numberValue(b)) & 31u;
    return JSValue_fromInt32((int32_t)(lhs >> shift));
}

JSValue jsBitwiseNot(JSGlobalObject *ctx, JSValue value)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, value);
    if (vm->fields.exception)
        return ValueException;
    if (isBigIntVal(a)) {
        JSBigInt *r = JSBigInt_bitwiseNot(ctx, asBigIntVal(a));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return JSValue_fromInt32(~doubleToInt32(numberValue(a)));
}

JSValue jsInc(JSGlobalObject *ctx, JSValue value)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, value);
    if (vm->fields.exception)
        return ValueException;
    if (isBigIntVal(a)) {
        JSBigInt *r = JSBigInt_inc(ctx, asBigIntVal(a));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) + 1.0);
}

JSValue jsDec(JSGlobalObject *ctx, JSValue value)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, value);
    if (vm->fields.exception)
        return ValueException;
    if (isBigIntVal(a)) {
        JSBigInt *r = JSBigInt_dec(ctx, asBigIntVal(a));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(numberValue(a) - 1.0);
}

JSValue jsNegate(JSGlobalObject *ctx, JSValue value)
{
    TestVM *vm = ctxVM(ctx);
    JSValue a = JSValue_toNumeric(ctx, value);
    if (vm->fields.exception)
        return ValueException;
    if (isBigIntVal(a)) {
        JSBigInt *r = JSBigInt_unaryMinus(ctx, asBigIntVal(a));
        return r ? JSValue_fromCell(r) : ValueException;
    }
    return unnormalizedDouble(-numberValue(a));
}

static int compareOrdered(JSGlobalObject *ctx, JSValue left, JSValue right, bool less, bool orEq)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, left) || isThrowingObj(vm, right)) {
        throwCustomError(ctx);
        return -1;
    }
    if (isStringVal(left) && isStringVal(right)) {
        StringImpl *la = JSString_value(ctx, asStringVal(left));
        if (!la)
            return -1;
        StringImpl *rb = JSString_value(ctx, asStringVal(right));
        if (!rb)
            return -1;
        int c = StringView_compare(StringImpl_view(la), StringImpl_view(rb));
        return less ? (orEq ? c <= 0 : c < 0) : (orEq ? c >= 0 : c > 0);
    }
    JSValue a = JSValue_toNumeric(ctx, left);
    if (vm->fields.exception)
        return -1;
    JSValue b = JSValue_toNumeric(ctx, right);
    if (vm->fields.exception)
        return -1;
    if (isBigIntVal(a) && isBigIntVal(b)) {
        JSBigIntComparisonResult r = JSBigInt_compare(asBigIntVal(a), asBigIntVal(b));
        if (less)
            return orEq ? (r == JSBigInt_LessThan || r == JSBigInt_Equal) : (r == JSBigInt_LessThan);
        return orEq ? (r == JSBigInt_GreaterThan || r == JSBigInt_Equal) : (r == JSBigInt_GreaterThan);
    }
    if (isBigIntVal(a) && JSValue_isNumber(b)) {
        JSBigIntComparisonResult r = JSBigInt_compareToDouble(asBigIntVal(a), numberValue(b));
        if (r == JSBigInt_Undefined)
            return 0;
        if (less)
            return orEq ? (r == JSBigInt_LessThan || r == JSBigInt_Equal) : (r == JSBigInt_LessThan);
        return orEq ? (r == JSBigInt_GreaterThan || r == JSBigInt_Equal) : (r == JSBigInt_GreaterThan);
    }
    if (JSValue_isNumber(a) && isBigIntVal(b)) {
        JSBigIntComparisonResult r = JSBigInt_compareToDouble(asBigIntVal(b), numberValue(a));
        if (r == JSBigInt_Undefined)
            return 0;
        if (less)
            return orEq ? (r == JSBigInt_GreaterThan || r == JSBigInt_Equal) : (r == JSBigInt_GreaterThan);
        return orEq ? (r == JSBigInt_LessThan || r == JSBigInt_Equal) : (r == JSBigInt_LessThan);
    }
    double da = numberValue(a), db = numberValue(b);
    if (isnan(da) || isnan(db))
        return 0;
    return less ? (orEq ? da <= db : da < db) : (orEq ? da >= db : da > db);
}

int jsLess(JSGlobalObject *ctx, JSValue left, JSValue right) { return compareOrdered(ctx, left, right, true, false); }
int jsLessEq(JSGlobalObject *ctx, JSValue left, JSValue right) { return compareOrdered(ctx, left, right, true, true); }
int jsGreater(JSGlobalObject *ctx, JSValue left, JSValue right) { return compareOrdered(ctx, left, right, false, false); }
int jsGreaterEq(JSGlobalObject *ctx, JSValue left, JSValue right) { return compareOrdered(ctx, left, right, false, true); }

int JSValue_strictEqual(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    if (JSValue_isNumber(left) && JSValue_isNumber(right))
        return numberValue(left) == numberValue(right);
    if (isStringVal(left) && isStringVal(right)) {
        StringImpl *la = JSString_value(ctx, asStringVal(left));
        if (!la)
            return -1;
        StringImpl *rb = JSString_value(ctx, asStringVal(right));
        if (!rb)
            return -1;
        return StringView_compare(StringImpl_view(la), StringImpl_view(rb)) == 0;
    }
    if (isBigIntVal(left) && isBigIntVal(right))
        return JSBigInt_equals(asBigIntVal(left), asBigIntVal(right));
    return left == right;
}

int JSValue_equal(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, left) || isThrowingObj(vm, right)) {
        throwCustomError(ctx);
        return -1;
    }
    if ((left == ValueNull && right == ValueUndefined) || (left == ValueUndefined && right == ValueNull))
        return 1;
    if (isBigIntVal(left) && JSValue_isNumber(right))
        return JSBigInt_compareToDouble(asBigIntVal(left), numberValue(right)) == JSBigInt_Equal;
    if (JSValue_isNumber(left) && isBigIntVal(right))
        return JSBigInt_compareToDouble(asBigIntVal(right), numberValue(left)) == JSBigInt_Equal;
    if (JSValue_isNumber(left) || JSValue_isNumber(right) || JSValue_isBoolean(left) || JSValue_isBoolean(right)) {
        double da = JSValue_toNumberAsDouble(ctx, left);
        if (vm->fields.exception)
            return -1;
        double db = JSValue_toNumberAsDouble(ctx, right);
        if (vm->fields.exception)
            return -1;
        return da == db;
    }
    return JSValue_strictEqual(ctx, left, right);
}

bool JSValue_sameValue(JSGlobalObject *ctx, JSValue left, JSValue right)
{
    if (JSValue_isNumber(left) && JSValue_isNumber(right)) {
        double da = numberValue(left), db = numberValue(right);
        if (isnan(da) && isnan(db))
            return true;
        if (da == 0.0 && db == 0.0)
            return !!__builtin_signbit(da) == !!__builtin_signbit(db);
        return da == db;
    }
    return JSValue_strictEqual(ctx, left, right) > 0;
}

double Math_sin(double v) { return sin(v); }
double Math_sinh(double v) { return sinh(v); }
double Math_cos(double v) { return cos(v); }
double Math_cosh(double v) { return cosh(v); }
double Math_tan(double v) { return tan(v); }
double Math_tanh(double v) { return tanh(v); }
double Math_asin(double v) { return asin(v); }
double Math_asinh(double v) { return asinh(v); }
double Math_acos(double v) { return acos(v); }
double Math_acosh(double v) { return acosh(v); }
double Math_atan(double v) { return atan(v); }
double Math_atanh(double v) { return atanh(v); }
double Math_log(double v) { return log(v); }
double Math_log10(double v) { return log10(v); }
double Math_log1p(double v) { return log1p(v); }
double Math_log2(double v) { return log2(v); }
double Math_cbrt(double v) { return cbrt(v); }
double Math_exp(double v) { return exp(v); }
double Math_expm1(double v) { return expm1(v); }
double Math_fabs(double v) { return fabs(v); }
double Math_sign(double v) { return isnan(v) || v == 0.0 ? v : (v > 0.0 ? 1.0 : -1.0); }
double Math_fround(double v) { return (double)(float)v; }
double Math_f16round(double v) { return (double)(_Float16)v; }
double Math_sqrt(double v) { return sqrt(v); }
double Math_round(double v)
{
    double integer = ceil(v);
    return integer - (integer - 0.5 > v);
}
double Math_floor(double v) { return floor(v); }
double Math_ceil(double v) { return ceil(v); }
double Math_trunc(double v) { return trunc(v); }

double Math_jsMinDouble(double a, double b)
{
    if (isnan(a) || isnan(b))
        return NAN;
    if (a == 0.0 && b == 0.0)
        return (__builtin_signbit(a) || __builtin_signbit(b)) ? -0.0 : 0.0;
    return a < b ? a : b;
}

double Math_jsMaxDouble(double a, double b)
{
    if (isnan(a) || isnan(b))
        return NAN;
    if (a == 0.0 && b == 0.0)
        return (!__builtin_signbit(a) || !__builtin_signbit(b)) ? 0.0 : -0.0;
    return a > b ? a : b;
}

uint32_t jsMapHash(JSGlobalObject *ctx, JSValue normalizedKey)
{
    (void)ctx;
    CHECK(isBigIntVal(normalizedKey));
    const JSBigInt *b = asBigIntVal(normalizedKey);
    uint64_t h = JSBigInt_sign(b) ? UINT64_C(0x9e3779b97f4a7c15) : UINT64_C(0x517cc1b727220a95);
    h ^= b->length;
    for (uint32_t i = 0; i < b->length; i++)
        h = (h * UINT64_C(0xbf58476d1ce4e5b9)) ^ b->data[i];
    return (uint32_t)(h ^ (h >> 32));
}

JSValue JSValue_numberToString(JSGlobalObject *ctx, JSValue number, int32_t radix)
{
    TestVM *vm = ctxVM(ctx);
    if (radix < 2 || radix > 36)
        return JS_ThrowRangeError(ctx, "radix");
    double d = numberValue(number);
    char buf[128];
    if (isnan(d)) {
        strcpy(buf, "NaN");
    } else if (isinf(d)) {
        strcpy(buf, d < 0 ? "-Infinity" : "Infinity");
    } else if (d == 0.0) {
        strcpy(buf, "0");
    } else if (radix == 10 && trunc(d) == d && fabs(d) <= 9007199254740991.0) {
        snprintf(buf, sizeof(buf), "%.0f", d);
    } else if (trunc(d) == d && fabs(d) <= 9007199254740991.0) {
        static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
        bool neg = d < 0.0;
        uint64_t u = (uint64_t)(neg ? -d : d);
        char tmp[80];
        size_t pos = sizeof(tmp);
        tmp[--pos] = '\0';
        while (u) {
            tmp[--pos] = digits[u % (uint64_t)radix];
            u /= (uint64_t)radix;
        }
        if (neg)
            tmp[--pos] = '-';
        strcpy(buf, tmp + pos);
    } else {
        snprintf(buf, sizeof(buf), "%.15g", d);
    }
    return JSValue_fromCell(makeString8(vm, buf));
}

JSValue JSValue_parseInt(JSGlobalObject *ctx, JSValue value, int32_t radix)
{
    TestVM *vm = ctxVM(ctx);
    if (isThrowingObj(vm, value))
        return throwCustomError(ctx);
    char buf[128];
    if (JSValue_isNumber(value)) {
        double d = numberValue(value);
        if (isnan(d))
            strcpy(buf, "NaN");
        else if (isinf(d))
            strcpy(buf, d < 0 ? "-Infinity" : "Infinity");
        else if (d == 0.0)
            strcpy(buf, "0");
        else if (fabs(d) >= 1e21 || fabs(d) < 1e-6)
            snprintf(buf, sizeof(buf), "%.15e", d);
        else if (fabs(d) < 1.0)
            snprintf(buf, sizeof(buf), "%.12f", d);
        else if (fabs(d) >= 1e15)
            snprintf(buf, sizeof(buf), "%.0f", d);
        else
            snprintf(buf, sizeof(buf), "%.15g", d);
    } else if (isStringVal(value)) {
        StringImpl *impl = JSString_value(ctx, asStringVal(value));
        if (!impl)
            return ValueException;
        StringView v = StringImpl_view(impl);
        CHECK(v.length < sizeof(buf));
        for (uint32_t i = 0; i < v.length; i++)
            buf[i] = (char)StringView_at(v, i);
        buf[v.length] = '\0';
    } else if (value == ValueUndefined) {
        strcpy(buf, "undefined");
    } else if (value == ValueNull) {
        strcpy(buf, "null");
    } else {
        return throwTypeError(ctx);
    }
    const char *p = buf;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    int sign = 1;
    if (*p == '-') {
        sign = -1;
        p++;
    } else if (*p == '+') {
        p++;
    }
    int r = radix;
    bool stripPrefix = true;
    if (r != 0) {
        if (r < 2 || r > 36)
            return unnormalizedDouble(NAN);
        if (r != 16)
            stripPrefix = false;
    } else {
        r = 10;
    }
    if (stripPrefix && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
        r = 16;
    }
    double acc = 0.0;
    bool any = false;
    while (*p) {
        int digit = -1;
        if (*p >= '0' && *p <= '9')
            digit = *p - '0';
        else if (*p >= 'a' && *p <= 'z')
            digit = 10 + (*p - 'a');
        else if (*p >= 'A' && *p <= 'Z')
            digit = 10 + (*p - 'A');
        if (digit < 0 || digit >= r)
            break;
        acc = acc * (double)r + (double)digit;
        any = true;
        p++;
    }
    if (!any)
        return unnormalizedDouble(NAN);
    return unnormalizedDouble(sign < 0 ? -acc : acc);
}

void JITMathIC_generateOutOfLine(VM *vm, CodeBlock *code, JITMathIC *ic, const void *callReplacement)
{
    gMathIC.vm = vm;
    gMathIC.code = code;
    gMathIC.ic = ic;
    gMathIC.kind = ic->kind;
    gMathIC.replacement = callReplacement;
    gMathIC.observedBeforeIC = ic->arithProfile ? *ic->arithProfile : 0;
    gMathIC.calls++;
}

static uint64_t doubleBits(double d)
{
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    return bits;
}

static void checkInt32Result(ExceptionOperationResult r, int32_t expected)
{
    CHECK(r.exception == NULL);
    CHECK(JSValue_isInt32(r.value));
    CHECK(JSValue_asInt32(r.value) == expected);
}

static void checkDoubleResult(ExceptionOperationResult r, double expected)
{
    CHECK(r.exception == NULL);
    CHECK(JSValue_isDouble(r.value));
    double actual = JSValue_asDouble(r.value);
    if (isnan(expected)) {
        CHECK(isnan(actual));
        CHECK(doubleBits(actual) == PNaN_BITS);
    } else {
        CHECK(doubleBits(actual) == doubleBits(expected));
    }
}

static void checkExceptionResult(TestVM *vm, ExceptionOperationResult r, JSCell *expectedExc)
{
    CHECK(r.exception == expectedExc);
    CHECK(vm->fields.exception == expectedExc);
    CHECK(r.value == ValueEmpty);
    clearException(vm);
}

static void checkWordExceptionResult(TestVM *vm, ExceptionOperationResult r, JSCell *expectedExc)
{
    CHECK(r.exception == expectedExc);
    CHECK(vm->fields.exception == expectedExc);
    CHECK(r.value == 0);
    clearException(vm);
}

static void checkDoubleExceptionResult(TestVM *vm, ExceptionOperationDoubleResult r, JSCell *expectedExc)
{
#if defined(__x86_64__) || defined(_M_X64)
    CHECK(r.exception == expectedExc);
#endif
    CHECK(vm->fields.exception == expectedExc);
    CHECK(doubleBits(r.value) == PNaN_BITS);
    clearException(vm);
}

static void checkStringResult(TestVM *vm, ExceptionOperationResult r, const char *expected)
{
    CHECK(r.exception == NULL);
    CHECK(isStringVal(r.value));
    StringImpl *impl = JSString_value(asCtx(vm), asStringVal(r.value));
    CHECK(impl != NULL);
    CHECK(impl->length == strlen(expected));
    CHECK(memcmp(impl->data, expected, impl->length) == 0);
}

static void checkBigIntInt64(ExceptionOperationResult r, int64_t expected)
{
    CHECK(r.exception == NULL);
    CHECK(isBigIntVal(r.value));
    const JSBigInt *b = asBigIntVal(r.value);
    CHECK(b->length <= 1);
    CHECK((int64_t)JSBigInt_toBigUInt64(b) == expected);
    if (expected == 0)
        CHECK(JSBigInt_isZero(b) && !JSBigInt_sign(b));
    else
        CHECK(JSBigInt_sign(b) == (expected < 0));
}

#if defined(__x86_64__) || defined(_M_X64)
typedef ExceptionOperationResult (*BinaryICOp)(JSGlobalObject *, EncodedJSValue, EncodedJSValue, JITMathIC *);
typedef ExceptionOperationResult (*UnaryICOp)(JSGlobalObject *, EncodedJSValue, JITMathIC *);

__attribute__((noinline, used)) ExceptionOperationResult callBinaryICWithFrame(
    BinaryICOp op, JSGlobalObject *ctx, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic, uintptr_t pad, CodeBlock *cb);
__attribute__((noinline, used)) ExceptionOperationResult callBinaryICWithFrame(
    BinaryICOp op, JSGlobalObject *ctx, EncodedJSValue left, EncodedJSValue right, JITMathIC *ic, uintptr_t pad, CodeBlock *cb)
{
    (void)pad;
    ExceptionOperationResult r = op(ctx, left, right, ic);
    __asm__ volatile("" : "+r"(r.value) : "r"(cb));
    return r;
}

__attribute__((noinline, used)) ExceptionOperationResult callUnaryICWithFrame(
    UnaryICOp op, JSGlobalObject *ctx, EncodedJSValue operand, JITMathIC *ic, uintptr_t p1, uintptr_t p2, CodeBlock *cb);
__attribute__((noinline, used)) ExceptionOperationResult callUnaryICWithFrame(
    UnaryICOp op, JSGlobalObject *ctx, EncodedJSValue operand, JITMathIC *ic, uintptr_t p1, uintptr_t p2, CodeBlock *cb)
{
    (void)p1;
    (void)p2;
    ExceptionOperationResult r = op(ctx, operand, ic);
    __asm__ volatile("" : "+r"(r.value) : "r"(cb));
    return r;
}
#endif

static void testArithmeticAndOverflow(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue i0 = JSValue_fromInt32(0);
    JSValue i1 = JSValue_fromInt32(1);
    JSValue im1 = JSValue_fromInt32(-1);
    JSValue imax = JSValue_fromInt32(INT32_MAX);
    JSValue imin = JSValue_fromInt32(INT32_MIN);
    JSValue negZero = JSValue_fromDouble(-0.0);
    JSValue nanVal = JSValue_fromDouble(purifyNaN(NAN));
    JSValue bi10 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 10));
    JSValue bi3 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 3));

    checkInt32Result(operationValueAdd(ctx, JSValue_fromInt32(20), JSValue_fromInt32(22)), 42);
    checkInt32Result(operationValueAdd(ctx, JSValue_fromDouble(1.5), JSValue_fromDouble(2.5)), 4);
    checkDoubleResult(operationValueAdd(ctx, imax, i1), 2147483648.0);
    checkDoubleResult(operationValueAdd(ctx, imin, im1), -2147483649.0);
    checkInt32Result(operationValueAdd(ctx, i0, negZero), 0);
    checkDoubleResult(operationValueAdd(ctx, negZero, negZero), -0.0);
    checkDoubleResult(operationValueAdd(ctx, nanVal, i1), NAN);
    checkBigIntInt64(operationValueAdd(ctx, bi10, bi3), 13);
    checkExceptionResult(vm, operationValueAdd(ctx, bi10, i1), &vm->typeError);
    checkExceptionResult(vm, operationValueAdd(ctx, i1, bi10), &vm->typeError);

    checkStringResult(vm, operationValueAddNotNumber(ctx, JSValue_fromCell(makeString8(vm, "ab")), JSValue_fromCell(makeString8(vm, "cd"))), "abcd");
    checkBigIntInt64(operationValueAddNotNumber(ctx, bi10, bi3), 13);
    checkExceptionResult(vm, operationValueAddNotNumber(ctx, bi10, i1), &vm->typeError);

    checkInt32Result(operationValueSub(ctx, JSValue_fromInt32(50), JSValue_fromInt32(8)), 42);
    checkDoubleResult(operationValueSub(ctx, imin, i1), -2147483649.0);
    checkDoubleResult(operationValueSub(ctx, imax, im1), 2147483648.0);
    checkDoubleResult(operationValueSub(ctx, negZero, i0), -0.0);
    checkInt32Result(operationValueSub(ctx, negZero, negZero), 0);
    checkBigIntInt64(operationValueSub(ctx, bi10, bi3), 7);
    checkExceptionResult(vm, operationValueSub(ctx, bi10, i1), &vm->typeError);

    checkInt32Result(operationValueMul(ctx, JSValue_fromInt32(6), JSValue_fromInt32(7)), 42);
    checkDoubleResult(operationValueMul(ctx, imin, im1), 2147483648.0);
    checkDoubleResult(operationValueMul(ctx, im1, i0), -0.0);
    checkDoubleResult(operationValueMul(ctx, i0, im1), -0.0);
    checkDoubleResult(operationValueMul(ctx, JSValue_fromDouble(INFINITY), i0), NAN);
    checkBigIntInt64(operationValueMul(ctx, bi10, bi3), 30);
    checkExceptionResult(vm, operationValueMul(ctx, i1, bi3), &vm->typeError);

    checkInt32Result(operationArithNegate(ctx, JSValue_fromInt32(42)), -42);
    checkDoubleResult(operationArithNegate(ctx, i0), -0.0);
    checkInt32Result(operationArithNegate(ctx, negZero), 0);
    checkDoubleResult(operationArithNegate(ctx, imin), 2147483648.0);
    checkDoubleResult(operationArithNegate(ctx, nanVal), NAN);
    checkBigIntInt64(operationArithNegate(ctx, bi10), -10);
    checkExceptionResult(vm, operationArithNegate(ctx, JSValue_fromCell(&vm->throwingObj)), &vm->customError);

    checkInt32Result(operationValueDiv(ctx, JSValue_fromInt32(84), JSValue_fromInt32(2)), 42);
    checkDoubleResult(operationValueDiv(ctx, i0, im1), -0.0);
    checkDoubleResult(operationValueDiv(ctx, i0, i0), NAN);
    checkDoubleResult(operationValueDiv(ctx, i1, i0), INFINITY);
    checkDoubleResult(operationValueDiv(ctx, i1, negZero), -INFINITY);
    checkBigIntInt64(operationValueDiv(ctx, bi10, bi3), 3);
    checkExceptionResult(vm, operationValueDiv(ctx, bi10, JSValue_fromCell(JSBigInt_createZero(asVM(vm)))), &vm->rangeError);
    checkExceptionResult(vm, operationValueDiv(ctx, bi10, i1), &vm->typeError);

    checkInt32Result(operationValueMod(ctx, JSValue_fromInt32(10), JSValue_fromInt32(3)), 1);
    checkDoubleResult(operationValueMod(ctx, JSValue_fromInt32(-4), JSValue_fromInt32(2)), -0.0);
    checkDoubleResult(operationValueMod(ctx, JSValue_fromInt32(5), i0), NAN);
    checkBigIntInt64(operationValueMod(ctx, bi10, bi3), 1);
    checkExceptionResult(vm, operationValueMod(ctx, bi10, i1), &vm->typeError);

    checkInt32Result(operationValuePow(ctx, JSValue_fromInt32(2), JSValue_fromInt32(10)), 1024);
    checkDoubleResult(operationValuePow(ctx, i1, nanVal), NAN);
    checkDoubleResult(operationValuePow(ctx, im1, JSValue_fromDouble(INFINITY)), NAN);
    checkBigIntInt64(operationValuePow(ctx, bi3, JSValue_fromCell(JSBigInt_createFromInt64(ctx, 4))), 81);
    checkExceptionResult(vm, operationValuePow(ctx, bi3, JSValue_fromCell(JSBigInt_createFromInt64(ctx, -1))), &vm->rangeError);
    checkExceptionResult(vm, operationValuePow(ctx, bi3, i1), &vm->typeError);

    checkInt32Result(operationInc(ctx, JSValue_fromInt32(41)), 42);
    checkDoubleResult(operationInc(ctx, imax), 2147483648.0);
    checkBigIntInt64(operationInc(ctx, bi10), 11);
    checkInt32Result(operationDec(ctx, JSValue_fromInt32(43)), 42);
    checkDoubleResult(operationDec(ctx, imin), -2147483649.0);
    checkBigIntInt64(operationDec(ctx, bi10), 9);

    checkInt32Result(operationToNumber(ctx, ValueTrue), 1);
    checkDoubleResult(operationToNumber(ctx, ValueUndefined), NAN);
    checkExceptionResult(vm, operationToNumber(ctx, bi10), &vm->typeError);
    checkExceptionResult(vm, operationToNumber(ctx, JSValue_fromCell(&vm->symbolCell)), &vm->typeError);
    checkBigIntInt64(operationToNumeric(ctx, bi10), 10);
    checkInt32Result(operationToNumeric(ctx, ValueTrue), 1);
    checkExceptionResult(vm, operationToNumeric(ctx, JSValue_fromCell(&vm->symbolCell)), &vm->typeError);
}

static void testBitwiseAndShifts(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue biF = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 0x0f));
    JSValue bi6 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 0x06));
    JSValue bi2 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 2));

    checkInt32Result(operationValueBitAnd(ctx, JSValue_fromInt32(0x3c), JSValue_fromInt32(0x0f)), 0x0c);
    checkInt32Result(operationValueBitOr(ctx, JSValue_fromInt32(0x30), JSValue_fromInt32(0x0c)), 0x3c);
    checkInt32Result(operationValueBitXor(ctx, JSValue_fromInt32(0x3c), JSValue_fromInt32(0x0f)), 0x33);
    checkInt32Result(operationValueBitNot(ctx, JSValue_fromInt32(0)), -1);
    checkInt32Result(operationValueBitNot(ctx, JSValue_fromInt32(-1)), 0);
    checkInt32Result(operationValueBitLShift(ctx, JSValue_fromInt32(1), JSValue_fromInt32(31)), INT32_MIN);
    checkInt32Result(operationValueBitRShift(ctx, JSValue_fromInt32(INT32_MIN), JSValue_fromInt32(31)), -1);
    checkInt32Result(operationValueBitURShift(ctx, JSValue_fromInt32(-1), JSValue_fromInt32(0)), -1);
    checkInt32Result(operationValueBitURShift(ctx, JSValue_fromInt32(-1), JSValue_fromInt32(1)), INT32_MAX);

    checkBigIntInt64(operationValueBitAnd(ctx, biF, bi6), 0x06);
    checkBigIntInt64(operationValueBitOr(ctx, biF, bi6), 0x0f);
    checkBigIntInt64(operationValueBitXor(ctx, biF, bi6), 0x09);
    checkBigIntInt64(operationValueBitNot(ctx, biF), ~0x0f);
    checkBigIntInt64(operationValueBitLShift(ctx, biF, bi2), 0x3c);
    checkBigIntInt64(operationValueBitRShift(ctx, biF, bi2), 0x03);

    checkExceptionResult(vm, operationValueBitURShift(ctx, biF, bi2), &vm->typeError);
    checkExceptionResult(vm, operationValueBitAnd(ctx, biF, JSValue_fromInt32(1)), &vm->typeError);
    checkExceptionResult(vm, operationValueBitOr(ctx, JSValue_fromInt32(1), biF), &vm->typeError);
    checkExceptionResult(vm, operationValueBitXor(ctx, biF, JSValue_fromInt32(1)), &vm->typeError);
    checkExceptionResult(vm, operationValueBitLShift(ctx, biF, JSValue_fromInt32(1)), &vm->typeError);
    checkExceptionResult(vm, operationValueBitRShift(ctx, biF, JSValue_fromInt32(1)), &vm->typeError);
}

static void testComparisonsAndStrings(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue i1 = JSValue_fromInt32(1);
    JSValue i2 = JSValue_fromInt32(2);
    JSValue i0 = JSValue_fromInt32(0);
    JSValue negZero = JSValue_fromDouble(-0.0);
    JSValue nanVal = JSValue_fromDouble(purifyNaN(NAN));
    JSValue bi1 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 1));
    JSValue throwObj = JSValue_fromCell(&vm->throwingObj);

    ExceptionOperationResult r = operationCompareLess(ctx, i1, i2);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareLess(ctx, i2, i1);
    CHECK(r.exception == NULL && r.value == 0);
    r = operationCompareLess(ctx, nanVal, i1);
    CHECK(r.exception == NULL && r.value == 0);
    checkWordExceptionResult(vm, operationCompareLess(ctx, throwObj, i1), &vm->customError);

    r = operationCompareLessEq(ctx, i1, i1);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareLessEq(ctx, negZero, i0);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareLessEq(ctx, nanVal, nanVal);
    CHECK(r.exception == NULL && r.value == 0);
    checkWordExceptionResult(vm, operationCompareLessEq(ctx, i1, throwObj), &vm->customError);

    r = operationCompareGreater(ctx, i2, bi1);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareGreater(ctx, nanVal, i0);
    CHECK(r.exception == NULL && r.value == 0);
    r = operationCompareGreaterEq(ctx, bi1, i1);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareGreaterEq(ctx, bi1, nanVal);
    CHECK(r.exception == NULL && r.value == 0);

    r = operationCompareEq(ctx, ValueNull, ValueUndefined);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareEq(ctx, bi1, i1);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareEq(ctx, negZero, i0);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareEq(ctx, nanVal, nanVal);
    CHECK(r.exception == NULL && r.value == 0);
    checkWordExceptionResult(vm, operationCompareEq(ctx, throwObj, i1), &vm->customError);

    r = operationCompareStrictEq(ctx, ValueNull, ValueUndefined);
    CHECK(r.exception == NULL && r.value == 0);
    r = operationCompareStrictEq(ctx, bi1, i1);
    CHECK(r.exception == NULL && r.value == 0);
    r = operationCompareStrictEq(ctx, negZero, i0);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareStrictEq(ctx, nanVal, nanVal);
    CHECK(r.exception == NULL && r.value == 0);

    r = operationSameValue(ctx, nanVal, nanVal);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationSameValue(ctx, negZero, i0);
    CHECK(r.exception == NULL && r.value == 0);
    r = operationSameValue(ctx, negZero, negZero);
    CHECK(r.exception == NULL && r.value == 1);

    JSString *sApple = makeString8(vm, "apple");
    checkWordExceptionResult(vm, operationSameValue(ctx, JSValue_fromCell(&vm->throwingRope), JSValue_fromCell(sApple)), &vm->oomError);
    JSString *sApple2 = makeString8(vm, "apple");
    JSString *sBanana = makeString8(vm, "banana");
    uint16_t u16[5] = { 'a', 'p', 'p', 'l', 0x0100 };
    JSString *sWide = makeString16(vm, u16, 5);

    CHECK(operationCompareStrictEqCell(ctx, (JSCell *)sApple, (JSCell *)sApple2) == 1);
    CHECK(operationCompareStrictEqCell(ctx, (JSCell *)sApple, (JSCell *)sBanana) == 0);
    CHECK(operationCompareStrictEqCell(ctx, (JSCell *)&vm->throwingRope, (JSCell *)sApple) == 0);
    CHECK(vm->fields.exception == &vm->oomError);
    clearException(vm);

    r = operationCompareStringEq(ctx, (JSCell *)sApple, (JSCell *)sApple2);
    CHECK(r.exception == NULL && r.value == ValueTrue);
    r = operationCompareStringEq(ctx, (JSCell *)sApple, (JSCell *)sBanana);
    CHECK(r.exception == NULL && r.value == ValueFalse);
    checkExceptionResult(vm, operationCompareStringEq(ctx, (JSCell *)&vm->throwingRope, (JSCell *)sApple), &vm->oomError);

    StringImpl *implA = JSString_value(ctx, sApple);
    StringImpl *implB = JSString_value(ctx, sBanana);
    StringImpl *implW = JSString_value(ctx, sWide);
    CHECK(operationCompareStringImplLess(implA, implB) == 1);
    CHECK(operationCompareStringImplLess(implA, implA) == 0);
    CHECK(operationCompareStringImplLessEq(implA, implA) == 1);
    CHECK(operationCompareStringImplLessEq(implB, implA) == 0);
    CHECK(operationCompareStringImplGreater(implB, implA) == 1);
    CHECK(operationCompareStringImplGreater(implW, implA) == 1);
    CHECK(operationCompareStringImplGreaterEq(implA, implA) == 1);
    CHECK(operationCompareStringImplGreaterEq(implA, implB) == 0);

    r = operationCompareStringLess(ctx, sApple, sBanana);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareStringLessEq(ctx, sApple, sApple2);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareStringGreater(ctx, sWide, sApple);
    CHECK(r.exception == NULL && r.value == 1);
    r = operationCompareStringGreaterEq(ctx, sBanana, sApple);
    CHECK(r.exception == NULL && r.value == 1);
    checkWordExceptionResult(vm, operationCompareStringLess(ctx, &vm->throwingRope, sApple), &vm->oomError);
    checkWordExceptionResult(vm, operationCompareStringLessEq(ctx, sApple, &vm->throwingRope), &vm->oomError);
    checkWordExceptionResult(vm, operationCompareStringGreater(ctx, &vm->throwingRope, sApple), &vm->oomError);
    checkWordExceptionResult(vm, operationCompareStringGreaterEq(ctx, sApple, &vm->throwingRope), &vm->oomError);
}

static void testArithProfilesAndMathIC(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue i1 = JSValue_fromInt32(1);
    JSValue i2 = JSValue_fromInt32(2);
    JSValue i3 = JSValue_fromInt32(3);
    JSValue imax = JSValue_fromInt32(INT32_MAX);
    JSValue imin = JSValue_fromInt32(INT32_MIN);
    JSValue dHalf = JSValue_fromDouble(0.5);
    JSValue bi1 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 1));
    JSValue bi2 = JSValue_fromCell(JSBigInt_createFromInt64(ctx, 2));

    BinaryArithProfile addP = 0;
    checkInt32Result(operationValueAddProfiled(ctx, i1, i2, &addP), 3);
    CHECK(ArithProfile_lhsObservedType(&addP) == ObservedType_TypeInt32);
    CHECK(ArithProfile_rhsObservedType(&addP) == ObservedType_TypeInt32);
    CHECK(!ArithProfile_didObserveNonInt32(&addP));

    checkDoubleResult(operationValueAddProfiled(ctx, imax, i1, &addP), 2147483648.0);
    CHECK(ArithProfile_didObserve(&addP, ObservedResults_Int32Overflow));
    CHECK(ArithProfile_didObserveDouble(&addP));

    BinaryArithProfile addExcP = 0;
    checkExceptionResult(vm, operationValueAddProfiled(ctx, bi1, i1, &addExcP), &vm->typeError);
    CHECK(ArithProfile_didObserve(&addExcP, ObservedResults_NonNumeric));

    BinaryArithProfile subExcP = 0;
    checkExceptionResult(vm, operationValueSubProfiled(ctx, bi1, i1, &subExcP), &vm->typeError);
    CHECK(!ArithProfile_didObserve(&subExcP, ObservedResults_NonNumeric));

    BinaryArithProfile mulExcP = 0;
    checkExceptionResult(vm, operationValueMulProfiled(ctx, bi1, i1, &mulExcP), &vm->typeError);
    CHECK(!ArithProfile_didObserve(&mulExcP, ObservedResults_NonNumeric));

    BinaryArithProfile biProfile = 0;
    checkBigIntInt64(operationValueSubProfiled(ctx, bi2, bi1, &biProfile), 1);
    CHECK(ArithProfile_didObserve(&biProfile, ObservedResults_HeapBigInt));

    BinaryArithProfile mulP = 0;
    checkDoubleResult(operationValueMulProfiled(ctx, JSValue_fromDouble(0x1p51), i2, &mulP), 0x1p52);
    CHECK(ArithProfile_didObserve(&mulP, ObservedResults_Int52Overflow));

    UnaryArithProfile negP = 0;
    checkDoubleResult(operationArithNegateProfiled(ctx, imin, &negP), 2147483648.0);
    CHECK(ArithProfile_argObservedType(&negP) == ObservedType_TypeInt32);
    CHECK(ArithProfile_didObserve(&negP, ObservedResults_Int32Overflow));

    UnaryArithProfile negExcP = 0;
    checkExceptionResult(vm, operationArithNegateProfiled(ctx, JSValue_fromCell(&vm->throwingObj), &negExcP), &vm->customError);
    CHECK(ArithProfile_argObservedType(&negExcP) == ObservedType_TypeNonNumber);
    CHECK(!ArithProfile_didObserve(&negExcP, ObservedResults_NonNumeric));

    BinaryArithProfile noOptP = 0;
    JITMathIC ic = { 0 };
    ic.kind = MathIC_Add;
    ic.arithProfile = &noOptP;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkDoubleResult(operationValueAddProfiledNoOptimize(ctx, i1, dHalf, &ic), 1.5);
    CHECK(gMathIC.calls == 0);
    CHECK(ArithProfile_didObserveDouble(&noOptP));
    checkInt32Result(operationValueAddNoOptimize(ctx, i1, i2, &ic), 3);
    ic.kind = MathIC_Sub;
    checkInt32Result(operationValueSubProfiledNoOptimize(ctx, i3, i1, &ic), 2);
    checkInt32Result(operationValueSubNoOptimize(ctx, i3, i1, &ic), 2);
    ic.kind = MathIC_Mul;
    checkInt32Result(operationValueMulProfiledNoOptimize(ctx, i2, i3, &ic), 6);
    checkInt32Result(operationValueMulNoOptimize(ctx, i2, i3, &ic), 6);
    CHECK(gMathIC.calls == 0);

#if defined(__x86_64__) || defined(_M_X64)
    CodeBlock *fakeCB = (CodeBlock *)(uintptr_t)0x123456780ULL;
    BinaryArithProfile optP = 0;
    ic.kind = MathIC_Add;
    ic.arithProfile = &optP;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkDoubleResult(callBinaryICWithFrame(operationValueAddProfiledOptimize, ctx, imax, i1, &ic, 0, fakeCB), 2147483648.0);
    CHECK(gMathIC.calls == 1 && gMathIC.code == fakeCB && gMathIC.ic == &ic && gMathIC.kind == MathIC_Add);
    CHECK(gMathIC.replacement == (const void *)operationValueAddProfiledNoOptimize);
    CHECK((gMathIC.observedBeforeIC >> ArithProfile_lhsObservedTypeShift & 7) == ObservedType_TypeInt32);
    CHECK(ArithProfile_didObserve(&optP, ObservedResults_Int32Overflow));

    optP = 0;
    ic.kind = MathIC_Add;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callBinaryICWithFrame(operationValueAddOptimize, ctx, i1, i2, &ic, 0, fakeCB), 3);
    CHECK(gMathIC.calls == 1 && gMathIC.code == fakeCB && gMathIC.kind == MathIC_Add);
    CHECK(gMathIC.replacement == (const void *)operationValueAddNoOptimize);
    CHECK(ArithProfile_lhsObservedType(&optP) == ObservedType_TypeInt32);

    ic.kind = MathIC_Sub;
    ic.arithProfile = NULL;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callBinaryICWithFrame(operationValueSubOptimize, ctx, i3, i1, &ic, 0, fakeCB), 2);
    CHECK(gMathIC.calls == 1 && gMathIC.kind == MathIC_Sub && gMathIC.replacement == (const void *)operationValueSubNoOptimize);

    optP = 0;
    ic.kind = MathIC_Sub;
    ic.arithProfile = &optP;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callBinaryICWithFrame(operationValueSubProfiledOptimize, ctx, i3, i1, &ic, 0, fakeCB), 2);
    CHECK(gMathIC.calls == 1 && gMathIC.kind == MathIC_Sub && gMathIC.replacement == (const void *)operationValueSubProfiledNoOptimize);

    optP = 0;
    ic.kind = MathIC_Mul;
    ic.arithProfile = &optP;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callBinaryICWithFrame(operationValueMulProfiledOptimize, ctx, i2, i3, &ic, 0, fakeCB), 6);
    CHECK(gMathIC.calls == 1 && gMathIC.kind == MathIC_Mul && gMathIC.replacement == (const void *)operationValueMulProfiledNoOptimize);

    ic.kind = MathIC_Mul;
    ic.arithProfile = NULL;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callBinaryICWithFrame(operationValueMulOptimize, ctx, i2, i3, &ic, 0, fakeCB), 6);
    CHECK(gMathIC.calls == 1 && gMathIC.kind == MathIC_Mul && gMathIC.replacement == (const void *)operationValueMulNoOptimize);

    UnaryArithProfile negOptP = 0;
    ic.kind = MathIC_Negate;
    ic.generateFastPathOnRepatch = true;
    ic.arithProfile = &negOptP;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkDoubleResult(callUnaryICWithFrame(operationArithNegateProfiledOptimize, ctx, imin, &ic, 0, 0, fakeCB), 2147483648.0);
    CHECK(gMathIC.calls == 1 && gMathIC.code == fakeCB && gMathIC.kind == MathIC_Negate);
    CHECK(gMathIC.replacement == (const void *)operationArithNegateProfiledNoOptimize);
    CHECK((gMathIC.observedBeforeIC >> ArithProfile_argObservedTypeShift & 7) == ObservedType_TypeInt32);
    CHECK(ArithProfile_didObserve(&negOptP, ObservedResults_Int32Overflow));
    negOptP = 0;
    checkDoubleResult(operationArithNegateProfiledNoOptimize(ctx, JSValue_fromDouble(0.0), &ic), -0.0);
    CHECK(ic.kind == MathIC_Negate && ic.generateFastPathOnRepatch == true);
    CHECK(ArithProfile_argObservedType(&negOptP) == ObservedType_TypeNumber);
    CHECK(ArithProfile_didObserve(&negOptP, ObservedResults_NegZeroDouble));
    negOptP = 0;
    checkExceptionResult(vm, operationArithNegateProfiledNoOptimize(ctx, JSValue_fromCell(&vm->throwingObj), &ic), &vm->customError);
    CHECK(ic.kind == MathIC_Negate && ic.generateFastPathOnRepatch == true);
    CHECK(ArithProfile_argObservedType(&negOptP) == ObservedType_TypeNonNumber);
    CHECK(!ArithProfile_didObserve(&negOptP, ObservedResults_NonNumeric));

    ic.kind = MathIC_Negate;
    ic.arithProfile = NULL;
    memset(&gMathIC, 0, sizeof gMathIC);
    checkInt32Result(callUnaryICWithFrame(operationArithNegateOptimize, ctx, i2, &ic, 0, 0, fakeCB), -2);
    CHECK(gMathIC.calls == 1 && gMathIC.code == fakeCB && gMathIC.kind == MathIC_Negate);
    CHECK(gMathIC.replacement == (const void *)operationArithNegate);
#endif
}

static void testHeapBigIntOperations(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);

    ExceptionOperationResult rZero = operationInt64ToBigInt(ctx, 0);
    checkBigIntInt64(rZero, 0);
    ExceptionOperationResult rMin = operationInt64ToBigInt(ctx, INT64_MIN);
    checkBigIntInt64(rMin, INT64_MIN);
    ExceptionOperationResult rMax = operationInt64ToBigInt(ctx, INT64_MAX);
    checkBigIntInt64(rMax, INT64_MAX);
    ExceptionOperationResult rUMax = operationUInt64ToBigInt(ctx, UINT64_MAX);
    CHECK(rUMax.exception == NULL && isBigIntVal(rUMax.value));
    CHECK(JSBigInt_toBigUInt64(asBigIntVal(rUMax.value)) == UINT64_MAX && !JSBigInt_sign(asBigIntVal(rUMax.value)));

    JSCell *bZero = JSValue_asCell(rZero.value);
    JSCell *bMax = JSValue_asCell(rMax.value);
    JSCell *bMin = JSValue_asCell(rMin.value);
    JSCell *bUMax = JSValue_asCell(rUMax.value);
    JSCell *b1 = (JSCell *)JSBigInt_createFromInt64(ctx, 1);
    JSCell *b2 = (JSCell *)JSBigInt_createFromInt64(ctx, 2);
    JSCell *bNeg1 = (JSCell *)JSBigInt_createFromInt64(ctx, -1);
    JSCell *b10 = (JSCell *)JSBigInt_createFromInt64(ctx, 10);
    JSCell *b3 = (JSCell *)JSBigInt_createFromInt64(ctx, 3);
    JSCell *b64 = (JSCell *)JSBigInt_createFromInt64(ctx, 64);

    ExceptionOperationResult two64 = operationAddHeapBigInt(ctx, bUMax, b1);
    CHECK(two64.exception == NULL && isBigIntVal(two64.value));
    const JSBigInt *bTwo64 = asBigIntVal(two64.value);
    CHECK(bTwo64->length == 2 && bTwo64->data[0] == 0 && bTwo64->data[1] == 1 && !JSBigInt_sign(bTwo64));

    ExceptionOperationResult shifted = operationBitLShiftHeapBigInt(ctx, b1, b64);
    CHECK(shifted.exception == NULL && operationCompareHeapBigIntEq(JSValue_asCell(two64.value), JSValue_asCell(shifted.value)) == 1);

    ExceptionOperationResult rSub = operationSubHeapBigInt(ctx, JSValue_asCell(two64.value), b1);
    CHECK(rSub.exception == NULL && operationCompareHeapBigIntEq(JSValue_asCell(rSub.value), bUMax) == 1);

    ExceptionOperationResult rMul = operationMulHeapBigInt(ctx, JSValue_asCell(two64.value), b2);
    CHECK(rMul.exception == NULL && isBigIntVal(rMul.value));
    const JSBigInt *bMul = asBigIntVal(rMul.value);
    CHECK(!JSBigInt_sign(bMul) && bMul->length == 2 && bMul->data[0] == 0 && bMul->data[1] == 2);

    checkBigIntInt64(operationDivHeapBigInt(ctx, b10, b3), 3);
    checkBigIntInt64(operationModHeapBigInt(ctx, b10, b3), 1);
    checkExceptionResult(vm, operationDivHeapBigInt(ctx, b10, bZero), &vm->rangeError);
    checkExceptionResult(vm, operationModHeapBigInt(ctx, b10, bZero), &vm->rangeError);

    ExceptionOperationResult rPow = operationPowHeapBigInt(ctx, b2, b64);
    CHECK(rPow.exception == NULL && operationCompareHeapBigIntEq(JSValue_asCell(rPow.value), JSValue_asCell(two64.value)) == 1);
    checkExceptionResult(vm, operationPowHeapBigInt(ctx, b2, bNeg1), &vm->rangeError);

    checkBigIntInt64(operationBitAndHeapBigInt(ctx, b10, b3), 2);
    checkBigIntInt64(operationBitOrHeapBigInt(ctx, b10, b3), 11);
    checkBigIntInt64(operationBitXorHeapBigInt(ctx, b10, b3), 9);
    checkBigIntInt64(operationBitRShiftHeapBigInt(ctx, JSValue_asCell(two64.value), b64), 1);
    checkBigIntInt64(operationBitNotHeapBigInt(ctx, bZero), -1);
    checkBigIntInt64(operationBitNotHeapBigInt(ctx, bNeg1), 0);

    CHECK(operationCompareHeapBigIntLess(bMin, bMax) == 1);
    CHECK(operationCompareHeapBigIntLess(bMax, bMax) == 0);
    CHECK(operationCompareHeapBigIntLessEq(bMax, bMax) == 1);
    CHECK(operationCompareHeapBigIntLessEq(bMax, bMin) == 0);
    CHECK(operationCompareHeapBigIntGreater(JSValue_asCell(two64.value), bUMax) == 1);
    CHECK(operationCompareHeapBigIntGreater(bZero, bZero) == 0);
    CHECK(operationCompareHeapBigIntGreaterEq(bZero, bZero) == 1);
    CHECK(operationCompareHeapBigIntGreaterEq(bMin, bZero) == 0);
    CHECK(operationCompareHeapBigIntEq(b10, b3) == 0);

    vm->fields.topCallFrame = NULL;
    ExceptionOperationResult norm = operationNormalizeMapKeyHeapBigInt(asVM(vm), (JSBigInt *)(void *)b10);
    CHECK(norm.exception == NULL && norm.value == JSValue_fromCell(b10));
    CHECK(vm->fields.topCallFrame != NULL);

    vm->fields.topCallFrame = NULL;
    JSBigInt *b10Copy = JSBigInt_createFromInt64(ctx, 10);
    uint32_t expected10 = jsMapHash(NULL, JSValue_fromCell(b10));
    uint32_t expected3 = jsMapHash(NULL, JSValue_fromCell(b3));
    uint64_t h1 = operationMapHashHeapBigInt(asVM(vm), (JSBigInt *)(void *)b10);
    CHECK(vm->fields.topCallFrame != NULL);
    uint64_t h2 = operationMapHashHeapBigInt(asVM(vm), b10Copy);
    uint64_t h3 = operationMapHashHeapBigInt(asVM(vm), (JSBigInt *)(void *)b3);
    CHECK(h1 == expected10 && h2 == expected10 && h1 == h2);
    CHECK(h3 == expected3 && h3 != h1);
}

static void checkDoubleOpApprox(TestVM *vm, ExceptionOperationDoubleResult r, double expected, double eps)
{
    CHECK(vm->fields.exception == NULL);
#if defined(__x86_64__) || defined(_M_X64)
    CHECK(r.exception == NULL);
#endif
    CHECK(fabs(r.value - expected) <= eps);
}

static void testMathAndToInt32(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue i0 = JSValue_fromInt32(0);
    JSValue i1 = JSValue_fromInt32(1);
    JSValue dHalf = JSValue_fromDouble(0.5);
    JSValue dOne = JSValue_fromDouble(1.0);
    JSValue dTwo = JSValue_fromDouble(2.0);
    JSValue throwObj = JSValue_fromCell(&vm->throwingObj);

    checkDoubleOpApprox(vm, operationArithSin(ctx, dHalf), sin(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithCos(ctx, dHalf), cos(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithSinh(ctx, dHalf), sinh(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithCosh(ctx, dHalf), cosh(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithTan(ctx, dHalf), tan(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithTanh(ctx, dHalf), tanh(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithASin(ctx, dHalf), asin(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithASinh(ctx, dHalf), asinh(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithACos(ctx, dHalf), acos(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithACosh(ctx, dTwo), acosh(2.0), 1e-12);
    checkDoubleOpApprox(vm, operationArithATan(ctx, dHalf), atan(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithATanh(ctx, dHalf), atanh(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithLog(ctx, dTwo), log(2.0), 1e-12);
    checkDoubleOpApprox(vm, operationArithLog10(ctx, JSValue_fromInt32(100)), 2.0, 1e-12);
    checkDoubleOpApprox(vm, operationArithLog1p(ctx, dHalf), log1p(0.5), 1e-12);
    checkDoubleOpApprox(vm, operationArithLog2(ctx, JSValue_fromInt32(8)), 3.0, 1e-12);
    checkDoubleOpApprox(vm, operationArithCbrt(ctx, JSValue_fromInt32(27)), 3.0, 1e-12);
    checkDoubleOpApprox(vm, operationArithExp(ctx, dOne), exp(1.0), 1e-12);
    checkDoubleOpApprox(vm, operationArithExpm1(ctx, dOne), expm1(1.0), 1e-12);

    ExceptionOperationDoubleResult d = operationArithAbs(ctx, JSValue_fromDouble(-0.0));
    CHECK(doubleBits(d.value) == doubleBits(0.0));
    d = operationArithSign(ctx, JSValue_fromDouble(-0.0));
    CHECK(doubleBits(d.value) == doubleBits(-0.0));
    d = operationArithSign(ctx, JSValue_fromInt32(-7));
    CHECK(doubleBits(d.value) == doubleBits(-1.0));
    d = operationArithFRound(ctx, JSValue_fromDouble(1.337));
    CHECK(doubleBits(d.value) == doubleBits((double)(float)1.337));
    d = operationArithF16Round(ctx, JSValue_fromDouble(1.337));
    CHECK(doubleBits(d.value) == doubleBits((double)(_Float16)1.337));
    d = operationArithSqrt(ctx, JSValue_fromInt32(9));
    CHECK(doubleBits(d.value) == doubleBits(3.0));

    checkDoubleExceptionResult(vm, operationArithSin(ctx, throwObj), &vm->customError);
    checkDoubleExceptionResult(vm, operationArithAbs(ctx, JSValue_fromCell(JSBigInt_createFromInt64(ctx, 1))), &vm->typeError);

    checkDoubleResult(operationArithRound(ctx, JSValue_fromDouble(-0.5)), -0.0);
    checkInt32Result(operationArithRound(ctx, JSValue_fromDouble(0.49999999999999994)), 0);
    checkInt32Result(operationArithRound(ctx, JSValue_fromDouble(0.5)), 1);
    checkInt32Result(operationArithFloor(ctx, JSValue_fromDouble(-1.2)), -2);
    checkDoubleResult(operationArithCeil(ctx, JSValue_fromDouble(-0.1)), -0.0);
    checkDoubleResult(operationArithTrunc(ctx, JSValue_fromDouble(-0.5)), -0.0);
    checkExceptionResult(vm, operationArithRound(ctx, throwObj), &vm->customError);
    checkExceptionResult(vm, operationArithFloor(ctx, throwObj), &vm->customError);
    checkExceptionResult(vm, operationArithCeil(ctx, throwObj), &vm->customError);
    checkExceptionResult(vm, operationArithTrunc(ctx, throwObj), &vm->customError);

    ExceptionOperationResult clz = operationArithClz32(ctx, i0);
    CHECK(clz.exception == NULL && clz.value == 32);
    clz = operationArithClz32(ctx, i1);
    CHECK(clz.exception == NULL && clz.value == 31);
    clz = operationArithClz32(ctx, JSValue_fromInt32(-1));
    CHECK(clz.exception == NULL && clz.value == 0);
    clz = operationArithClz32(ctx, JSValue_fromDouble(NAN));
    CHECK(clz.exception == NULL && clz.value == 32);
    checkWordExceptionResult(vm, operationArithClz32(ctx, throwObj), &vm->customError);

    double minBuf[3] = { 0.0, -0.0, 2.0 };
    CHECK(doubleBits(operationArithMinMultipleDouble(minBuf, 3)) == doubleBits(-0.0));
    double maxBuf[3] = { -1.0, 2.0, 0.5 };
    CHECK(doubleBits(operationArithMaxMultipleDouble(maxBuf, 3)) == doubleBits(2.0));
    double zeroBuf[2] = { -0.0, 0.0 };
    CHECK(doubleBits(operationArithMaxMultipleDouble(zeroBuf, 2)) == doubleBits(0.0));
    double zeroBufRev[2] = { 0.0, -0.0 };
    CHECK(doubleBits(operationArithMaxMultipleDouble(zeroBufRev, 2)) == doubleBits(0.0));
    double nanLastBuf[2] = { 1.0, NAN };
    double nanFirstBuf[2] = { NAN, 1.0 };
    CHECK(isnan(operationArithMinMultipleDouble(nanLastBuf, 2)));
    CHECK(isnan(operationArithMinMultipleDouble(nanFirstBuf, 2)));
    CHECK(isnan(operationArithMaxMultipleDouble(nanLastBuf, 2)));
    CHECK(isnan(operationArithMaxMultipleDouble(nanFirstBuf, 2)));

    CHECK(isnan(operationMathPow(1.0, NAN)));
    CHECK(isnan(operationMathPow(-1.0, INFINITY)));
    CHECK(doubleBits(operationStdPowDouble(2.0, 3.0)) == doubleBits(8.0));
    CHECK(doubleBits(operationFModDouble(-5.5, 2.0)) == doubleBits(-1.5));
    CHECK(doubleBits(operationFModOnInts(INT32_MIN, -1)) == doubleBits(-0.0));
    CHECK(isnan(operationFModOnInts(5, 0)));
    CHECK(doubleBits(operationJSRound(-0.5)) == doubleBits(-0.0));
    CHECK(doubleBits(operationRoundDouble(0.49999999999999994)) == doubleBits(0.0));
    CHECK(doubleBits(operationTruncDouble(-3.9)) == doubleBits(-3.0));
    CHECK(operationTruncFloat(-3.9f) == -3.0f);
    CHECK(doubleBits(operationCeilDouble(-0.2)) == doubleBits(-0.0));
    CHECK(operationCeilFloat(1.2f) == 2.0f);
    CHECK(doubleBits(operationFloorDouble(-1.2)) == doubleBits(-2.0));
    CHECK(operationFloorFloat(-1.2f) == -2.0f);
    CHECK(doubleBits(operationSqrtDouble(16.0)) == doubleBits(4.0));
    CHECK(operationSqrtFloat(16.0f) == 4.0f);

    const struct { double in; uint64_t out; } toInt32Cases[] = {
        { 0.0, 0 },
        { -0.0, 0 },
        { NAN, 0 },
        { INFINITY, 0 },
        { -INFINITY, 0 },
        { 0.999999, 0 },
        { -0.999999, 0 },
        { 1.0, 1 },
        { -1.0, 0xffffffffu },
        { 2147483647.9, 0x7fffffffu },
        { 2147483648.0, 0x80000000u },
        { -2147483648.0, 0x80000000u },
        { 4294967296.0, 0 },
        { 4294967297.0, 1 },
        { -4294967297.0, 0xffffffffu },
        { 0x1p52, 0 },
        { 0x1p53 + 2.0, 2 },
        { 0x1p83 + 0x1p31, 0x80000000u },
        { -(0x1p83 + 0x1p31), 0x80000000u },
        { 0x1p84, 0 },
        { -0x1p84, 0 },
        { 1e300, 0 },
    };
    for (size_t i = 0; i < sizeof(toInt32Cases) / sizeof(toInt32Cases[0]); i++) {
        CHECK(operationToInt32(toInt32Cases[i].in) == toInt32Cases[i].out);
        CHECK(operationToInt32SensibleSlow(toInt32Cases[i].in) == toInt32Cases[i].out);
    }
}

static void testConversionsAndParseInt(TestVM *vm)
{
    JSGlobalObject *ctx = asCtx(vm);
    JSValue throwObj = JSValue_fromCell(&vm->throwingObj);

    checkInt32Result(operationToNumberString(ctx, makeString8(vm, "0")), 0);
    checkInt32Result(operationToNumberString(ctx, makeString8(vm, "9")), 9);
    checkInt32Result(operationToNumberString(ctx, makeString8(vm, " ")), 0);
    uint16_t nbsp[1] = { 0x00a0 };
    uint16_t bom[1] = { 0xfeff };
    uint16_t nel[1] = { 0x0085 };
    uint16_t mvs[1] = { 0x180e };
    checkInt32Result(operationToNumberString(ctx, makeString16(vm, nbsp, 1)), 0);
    checkInt32Result(operationToNumberString(ctx, makeString16(vm, bom, 1)), 0);
    checkDoubleResult(operationToNumberString(ctx, makeString16(vm, nel, 1)), NAN);
    checkDoubleResult(operationToNumberString(ctx, makeString16(vm, mvs, 1)), NAN);
    checkDoubleResult(operationToNumberString(ctx, makeString8(vm, "x")), NAN);
    checkDoubleResult(operationToNumberString(ctx, makeString8(vm, "-0")), -0.0);
    checkInt32Result(operationToNumberString(ctx, makeString8(vm, "-7")), -7);
    checkDoubleResult(operationToNumberString(ctx, makeString8(vm, "-a")), NAN);
    checkDoubleResult(operationToNumberString(ctx, makeString8(vm, "- ")), NAN);
    checkDoubleResult(operationToNumberString(ctx, makeString8(vm, "42.5")), 42.5);
    checkInt32Result(operationToNumberString(ctx, makeString8(vm, "")), 0);
    checkExceptionResult(vm, operationToNumberString(ctx, &vm->throwingRope), &vm->oomError);

    vm->toNumberStringCalls = 0;
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.5"), 2, 12), 12.5);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12."), 2, 12), 12);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.00"), 2, 12), 12);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12   "), 2, 12), 12);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.5 \xa0"), 2, 12), 12.5);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, ".5"), 0, 0), 0.5);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "1234567890123"), 9, 123456789), 1234567890123.0);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "9007199254740991"), 9, 900719925), 9007199254740991.0);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "0.0000000000000000000001"), 1, 0), 1e-22);
    CHECK(vm->toNumberStringCalls == 0);

    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "."), 0, 0), NAN);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, ""), 0, 0), 0);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "-0"), 0, 0), -0.0);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.5e2"), 2, 12), 1250);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.5abc"), 2, 12), NAN);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "12.3.4"), 2, 12), NAN);
    checkInt32Result(operationToNumberStringAfterInteger(ctx, makeString8(vm, "0x10"), 1, 0), 16);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "9007199254740992"), 9, 900719925), 9007199254740992.0);
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString8(vm, "0.00000000000000000000001"), 1, 0), 1e-23);
    uint16_t wide12_5[4] = { '1', '2', '.', '5' };
    checkDoubleResult(operationToNumberStringAfterInteger(ctx, makeString16(vm, wide12_5, 4), 2, 12), 12.5);
    CHECK(vm->toNumberStringCalls == 10);
    checkExceptionResult(vm, operationToNumberStringAfterInteger(ctx, &vm->throwingRope, 0, 0), &vm->oomError);

    checkInt32Result(operationCallNumberConstructor(ctx, JSValue_fromCell(JSBigInt_createFromInt64(ctx, 42))), 42);
    checkDoubleResult(operationCallNumberConstructor(ctx, JSValue_fromCell(JSBigInt_createFromInt64(ctx, INT64_MAX))), (double)INT64_MAX);
    checkInt32Result(operationCallNumberConstructor(ctx, JSValue_fromDouble(7.0)), 7);
    checkExceptionResult(vm, operationCallNumberConstructor(ctx, JSValue_fromCell(&vm->symbolCell)), &vm->typeError);
    checkExceptionResult(vm, operationCallNumberConstructor(ctx, throwObj), &vm->customError);

    ExceptionOperationResult r = operationNumberIsInteger(ctx, JSValue_fromInt32(5));
    CHECK(r.exception == NULL && r.value == 1);
    r = operationNumberIsInteger(ctx, JSValue_fromDouble(-0.0));
    CHECK(r.exception == NULL && r.value == 1);
    r = operationNumberIsInteger(ctx, JSValue_fromDouble(9007199254740992.0));
    CHECK(r.exception == NULL && r.value == 1);
    r = operationNumberIsInteger(ctx, JSValue_fromDouble(1.5));
    CHECK(r.exception == NULL && r.value == 0);
    r = operationNumberIsInteger(ctx, JSValue_fromDouble(INFINITY));
    CHECK(r.exception == NULL && r.value == 0);
    r = operationNumberIsInteger(ctx, ValueTrue);
    CHECK(r.exception == NULL && r.value == 0);

    CHECK(operationNumberIsSafeInteger(JSValue_fromInt32(-10)) == 1);
    CHECK(operationNumberIsSafeInteger(JSValue_fromDouble(-0.0)) == 1);
    CHECK(operationNumberIsSafeInteger(JSValue_fromDouble(9007199254740991.0)) == 1);
    CHECK(operationNumberIsSafeInteger(JSValue_fromDouble(9007199254740992.0)) == 0);
    CHECK(operationNumberIsSafeInteger(ValueUndefined) == 0);
    CHECK(operationNumberIsSafeIntegerDouble(-9007199254740991.0) == 1);
    CHECK(operationNumberIsSafeIntegerDouble(-9007199254740992.0) == 0);
    CHECK(operationNumberIsSafeIntegerDouble(NAN) == 0);

    r = operationIsFinite(ctx, JSValue_fromDouble(123.5));
    CHECK(r.exception == NULL && r.value == 1);
    r = operationIsFinite(ctx, JSValue_fromDouble(INFINITY));
    CHECK(r.exception == NULL && r.value == 0);
    checkWordExceptionResult(vm, operationIsFinite(ctx, throwObj), &vm->customError);

    r = operationIsNaN(ctx, JSValue_fromDouble(NAN));
    CHECK(r.exception == NULL && r.value == 1);
    r = operationIsNaN(ctx, JSValue_fromInt32(0));
    CHECK(r.exception == NULL && r.value == 0);
    checkWordExceptionResult(vm, operationIsNaN(ctx, JSValue_fromCell(JSBigInt_createFromInt64(ctx, 1))), &vm->typeError);

    CHECK(operationToIntegerOrInfinityDouble(NAN) == JSValue_fromInt32(0));
    CHECK(operationToIntegerOrInfinityDouble(-0.0) == JSValue_fromInt32(0));
    CHECK(operationToIntegerOrInfinityDouble(-0.9) == JSValue_fromInt32(0));
    CHECK(operationToIntegerOrInfinityDouble(-5.9) == JSValue_fromInt32(-5));
    CHECK(doubleBits(JSValue_asDouble(operationToIntegerOrInfinityDouble(INFINITY))) == doubleBits(INFINITY));
    CHECK(operationToLengthDouble(NAN) == JSValue_fromInt32(0));
    CHECK(operationToLengthDouble(-5.0) == JSValue_fromInt32(0));
    CHECK(doubleBits(JSValue_asDouble(operationToLengthDouble(INFINITY))) == doubleBits(9007199254740991.0));
    checkInt32Result(operationToIntegerOrInfinityUntyped(ctx, JSValue_fromDouble(-3.9)), -3);
    checkExceptionResult(vm, operationToIntegerOrInfinityUntyped(ctx, throwObj), &vm->customError);
    checkInt32Result(operationToLengthUntyped(ctx, JSValue_fromDouble(-3.9)), 0);
    checkExceptionResult(vm, operationToLengthUntyped(ctx, throwObj), &vm->customError);

    checkStringResult(vm, operationInt32ToString(ctx, 255, 16), "ff");
    checkStringResult(vm, operationInt32ToStringWithValidRadix(ctx, -42, 10), "-42");
    checkExceptionResult(vm, operationInt32ToString(ctx, 10, 1), &vm->rangeError);
    checkStringResult(vm, operationInt52ToString(ctx, 9007199254740991LL, 10), "9007199254740991");
    checkStringResult(vm, operationInt52ToStringWithValidRadix(ctx, 255, 16), "ff");
    checkExceptionResult(vm, operationInt52ToString(ctx, 10, 37), &vm->rangeError);
    checkStringResult(vm, operationDoubleToString(ctx, -0.0, 10), "0");
    checkStringResult(vm, operationDoubleToStringWithValidRadix(ctx, 1.5, 10), "1.5");
    checkExceptionResult(vm, operationDoubleToString(ctx, 1.5, 0), &vm->rangeError);

    checkInt32Result(operationParseIntDoubleNoRadix(ctx, -0.0), 0);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, 42.9), 42);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, -42.9), -42);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, 0.000001), 0);
    checkDoubleResult(operationParseIntDoubleNoRadix(ctx, -0.5), -0.0);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, 1e-7), 1);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, -1e-7), -1);
    checkInt32Result(operationParseIntDoubleNoRadix(ctx, 1e21), 1);
    checkDoubleResult(operationParseIntDoubleNoRadix(ctx, NAN), NAN);

    checkInt32Result(operationParseIntStringNoRadix(ctx, makeString8(vm, "0x10")), 16);
    checkExceptionResult(vm, operationParseIntStringNoRadix(ctx, &vm->throwingRope), &vm->oomError);
    checkInt32Result(operationParseIntGenericNoRadix(ctx, JSValue_fromDouble(99.9)), 99);
    checkExceptionResult(vm, operationParseIntGenericNoRadix(ctx, throwObj), &vm->customError);

    checkInt32Result(operationParseIntInt32(ctx, INT32_MIN, 10), INT32_MIN);
    checkInt32Result(operationParseIntInt32(ctx, 16, 16), 22);
    checkDoubleResult(operationParseIntInt32(ctx, 16, 1), NAN);
    checkInt32Result(operationParseIntDouble(ctx, 25.9, 10), 25);
    checkDoubleResult(operationParseIntDouble(ctx, -0.5, 10), -0.0);
    checkInt32Result(operationParseIntString(ctx, makeString8(vm, "1010"), 2), 10);
    checkInt32Result(operationParseIntGeneric(ctx, JSValue_fromCell(makeString8(vm, "ff")), 16), 255);
    checkExceptionResult(vm, operationParseIntGeneric(ctx, throwObj, 10), &vm->customError);
}

int main(void)
{
    TestVM vm = { 0 };
    vm.throwingObj.type = FinalObjectType;
    vm.symbolCell.type = SymbolType;
    vm.throwingRope.cell.type = StringType;
    VMBigInts_initialize(asVM(&vm), NULL);

    testArithmeticAndOverflow(&vm);
    testBitwiseAndShifts(&vm);
    testComparisonsAndStrings(&vm);
    testArithProfilesAndMathIC(&vm);
    testHeapBigIntOperations(&vm);
    testMathAndToInt32(&vm);
    testConversionsAndParseInt(&vm);

    for (size_t i = 0; i < vm.allocCount; i++)
        free(vm.allocs[i]);
    free(vm.allocs);
    return 0;
}
