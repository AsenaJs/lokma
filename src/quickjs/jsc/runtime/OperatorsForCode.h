/// What the instructions of the interpreter ask of the language: the operators and conversions of quickjs-ng under the names that JavaScriptCore has for them. The bodies are in
/// engine/operators/for_code.c, which belongs to the shared half. Baseline's and the compilers' operations (the operations of numbers) may call the same ones.
///
/// Arguments are values of the frame and not protected. A result is not protected either: whoever called stores it before the next birth. After an exception the result is ValueException
/// or -1 and VM.exception is set.
#ifndef LOKMA_OPERATORS_FOR_CODE_H
#define LOKMA_OPERATORS_FOR_CODE_H
#include "layout.h"
#include "frame.h"
#include "error_type.h"

#define FOR_EACH_BINARY_OPERATOR_FOR_CODE(OP) \
    OP(jsAdd) OP(jsSub) OP(jsMul) OP(jsDiv) OP(jsRemainder) OP(jsPow) OP(jsLShift) OP(jsRShift) OP(jsURShift) OP(jsBitwiseAnd) OP(jsBitwiseOr) OP(jsBitwiseXor)
/// jsNegate is toPrimitive with the wish for a number, then unary minus. JSValue_toObject knows no message for undefined and null.
#define FOR_EACH_UNARY_OPERATOR_FOR_CODE(OP) \
    OP(jsBitwiseNot) OP(jsInc) OP(jsDec) OP(jsNegate) OP(JSValue_toNumber) OP(JSValue_toNumeric) OP(JSValue_toString) OP(JSValue_toPrimitive) OP(JSValue_toPropertyKeyValue) \
    OP(JSValue_toObject) OP(jsTypeStringForValue)
/// 1, 0, or -1 after an exception. The comparisons convert the left operand first, `a > b` too.
#define FOR_EACH_COMPARISON_FOR_CODE(OP) OP(jsLess) OP(jsLessEq) OP(jsGreater) OP(jsGreaterEq) OP(JSValue_equal) OP(JSValue_strictEqual)
/// Never throw.
#define FOR_EACH_QUESTION_FOR_CODE(OP) OP(JSValue_toBoolean)

#define LOKMA_BINARY(name) JSValue name(JSGlobalObject *ctx, JSValue left, JSValue right);
#define LOKMA_UNARY(name) JSValue name(JSGlobalObject *ctx, JSValue value);
#define LOKMA_COMPARISON(name) int name(JSGlobalObject *ctx, JSValue left, JSValue right);
#define LOKMA_QUESTION(name) int name(JSGlobalObject *ctx, JSValue value);
FOR_EACH_BINARY_OPERATOR_FOR_CODE(LOKMA_BINARY)
FOR_EACH_UNARY_OPERATOR_FOR_CODE(LOKMA_UNARY)
FOR_EACH_COMPARISON_FOR_CODE(LOKMA_COMPARISON)
FOR_EACH_QUESTION_FOR_CODE(LOKMA_QUESTION)
#undef LOKMA_BINARY
#undef LOKMA_UNARY
#undef LOKMA_COMPARISON
#undef LOKMA_QUESTION

/// Bodies in JSFunction.c.
/// The global `this` of the realm.
JSValue JSGlobalObject_globalThis(JSGlobalObject *ctx);
/// `count` primitives, which lie downwards in the frame from `first` on, joined to one text.
JSValue jsStringFromRegisterArray(JSGlobalObject *ctx, const JSValue *first, uint32_t count);
void throwErrorWithText(JSGlobalObject *ctx, uint32_t errorType, JSValue message);
/// `name` is a text, ValueEmpty for `this` in front of super(), or anything else if nobody knows it.
/// A TypeError with the sentence that this name is.
void throwTypeErrorWithAtom(JSGlobalObject *ctx, JSAtom message);
/// The name of nothing: a `to_object` with it has no sentence of its own.
bool JSAtom_isEmptyText(JSAtom name);
/// Of the texts (JSString.h) and the exceptions (VMTraps.h): the letters of a text, a rope is made flat, NULL after an exception; `throw`.
StringImpl *JSString_value(JSGlobalObject *ctx, JSString *text);
struct Exception *VM_throwException(JSGlobalObject *ctx, JSValue value);
void throwTDZErrorForName(JSGlobalObject *ctx, JSValue name);
#endif
