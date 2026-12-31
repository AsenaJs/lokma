/// After runtime/JSBigInt.h (BSD): the cell of a BigInt, sign and size. The sign is TypeInfoPerCellBit of the head, the digits have 64 bits, the lowest first, none of them is a zero at the top.
/// Zero has no digits and no sign. There is no short form.
///
/// A function that takes a JSGlobalObject gives NULL after it has thrown. Its operands are borrowed, and it may give one of them back instead of a new cell, as JavaScriptCore does. Scratch
/// memory is never a cell and never larger than a few times the largest BigInt; when the system refuses it the process ends, as with a Vector of JavaScriptCore.
#ifndef LOKMA_JSBIGINT_H
#define LOKMA_JSBIGINT_H
#include "heap.h"
#include "layout.h"
#include "MarkedSpace.h"

VM *JS_GetRuntime(JSGlobalObject *ctx);
JSValue JS_ThrowOutOfMemory(JSGlobalObject *ctx), JS_ThrowRangeError(JSGlobalObject *ctx, const char *fmt, ...);

typedef uint64_t Digit;
enum { JSBigInt_digitBits = 64, JSBigInt_maxLengthBits = 1024 * 1024, JSBigInt_maxLength = JSBigInt_maxLengthBits / JSBigInt_digitBits };

/// What the VM keeps for BigInts: the head of a new one, out of its Structure, and VM::heapBigIntConstantZero.
typedef struct VMBigInts { JSCell head; Structure *structure; JSBigInt *zero; } VMBigInts;
VMBigInts *VM_bigInts(VM *vm);
/// Behind the structures and the heap. `structure` may be NULL in a test that has a heap alone.
void VMBigInts_initialize(VM *vm, Structure *structure);
/// For the constraint of the VM that names its own cells.
void VMBigInts_visit(VM *vm, SlotVisitor *v);
Structure *JSBigInt_createStructure(VM *vm);

static inline bool JSBigInt_sign(const JSBigInt *x) { return x->cell.flags & TypeInfoPerCellBit; }
static inline bool JSBigInt_isZero(const JSBigInt *x) { return !x->length; }
static inline void JSBigInt_setSign(JSBigInt *x, bool sign) { x->cell.flags = (x->cell.flags & ~TypeInfoPerCellBit) | (sign && x->length ? TypeInfoPerCellBit : 0); }

JSBigInt *JSBigInt_createZero(VM *vm);
/// The digits are not written yet: nothing may allocate before they are. The caller sees to it that none at the top is zero (JSBigInt_rightTrim).
JSBigInt *JSBigInt_createWithLength(JSGlobalObject *ctx, uint32_t length);
JSBigInt *JSBigInt_createFromInt64(JSGlobalObject *ctx, int64_t value), *JSBigInt_createFromUInt64(JSGlobalObject *ctx, uint64_t value);
/// `value` is an integer.
JSBigInt *JSBigInt_createFromDouble(JSGlobalObject *ctx, double value);
/// Zeros at the top are allowed here.
JSBigInt *JSBigInt_tryCreateFrom(JSGlobalObject *ctx, bool sign, const Digit *digits, size_t length);
/// `length` letters that are all digits of the radix. No sign, no prefix, no separators.
JSBigInt *JSBigInt_parseInt(JSGlobalObject *ctx, const char *letters, size_t length, unsigned radix, bool sign);
/// So many letters are always enough.
size_t JSBigInt_maximumCharactersRequired(const JSBigInt *x, unsigned radix);
/// Writes the text at the end of `out`, which has room for `size` letters, and gives the place where it begins.
size_t JSBigInt_toString(const JSBigInt *x, unsigned radix, char *out, size_t size);

JSBigInt *JSBigInt_add(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_sub(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y);
JSBigInt *JSBigInt_multiply(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_exponentiate(JSGlobalObject *ctx, JSBigInt *base, JSBigInt *exponent);
JSBigInt *JSBigInt_divide(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_remainder(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y);
JSBigInt *JSBigInt_unaryMinus(JSGlobalObject *ctx, JSBigInt *x), *JSBigInt_inc(JSGlobalObject *ctx, JSBigInt *x), *JSBigInt_dec(JSGlobalObject *ctx, JSBigInt *x);
JSBigInt *JSBigInt_bitwiseAnd(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_bitwiseOr(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y);
JSBigInt *JSBigInt_bitwiseXor(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_bitwiseNot(JSGlobalObject *ctx, JSBigInt *x);
JSBigInt *JSBigInt_leftShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y), *JSBigInt_signedRightShift(JSGlobalObject *ctx, JSBigInt *x, JSBigInt *y);
JSBigInt *JSBigInt_leftShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift), *JSBigInt_rightShiftByAbsolute(JSGlobalObject *ctx, JSBigInt *x, uint64_t shift);
JSBigInt *JSBigInt_asIntN(JSGlobalObject *ctx, uint64_t n, JSBigInt *x), *JSBigInt_asUintN(JSGlobalObject *ctx, uint64_t n, JSBigInt *x);

typedef enum JSBigIntComparisonResult { JSBigInt_Equal, JSBigInt_Undefined, JSBigInt_GreaterThan, JSBigInt_LessThan } JSBigIntComparisonResult;
JSBigIntComparisonResult JSBigInt_compare(const JSBigInt *x, const JSBigInt *y), JSBigInt_compareToDouble(const JSBigInt *x, double y);
bool JSBigInt_equals(const JSBigInt *x, const JSBigInt *y);
double JSBigInt_toNumber(const JSBigInt *x);
/// The value modulo 2^64. As int64_t it is toBigInt64.
uint64_t JSBigInt_toBigUInt64(const JSBigInt *x);
#endif
