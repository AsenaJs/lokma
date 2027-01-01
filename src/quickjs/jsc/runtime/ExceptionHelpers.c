/// The texts of errors. After runtime/ExceptionHelpers.cpp (three-clause BSD). Which text belongs to an instruction says ExpressionInfo; a merged function asks its own CodeBlock.
#include "ExceptionHelpers.h"
#include "bytecode.h"
#include "doors.h"
#include "quickjs.h"

void ErrorText_append(ErrorText *t, const char *text, size_t length)
{
    if (t->hasOverflowed || !length)
        return;
    size_t wanted;
    if (__builtin_add_overflow(t->length, length, &wanted) || wanted > SIZE_MAX / 2) {
        t->hasOverflowed = true;
        return;
    }
    if (wanted > t->capacity) {
        size_t capacity = wanted < 64 ? 64 : wanted + wanted / 2;
        char *data = realloc(t->data, capacity);
        if (!data) {
            t->hasOverflowed = true;
            return;
        }
        t->data = data;
        t->capacity = capacity;
    }
    memcpy(t->data + t->length, text, length);
    t->length = wanted;
}
void ErrorText_appendString(ErrorText *t, const char *text) { ErrorText_append(t, text, strlen(text)); }
static void appendView(ErrorText *t, TextView v) { ErrorText_append(t, v.data, v.length); }
void ErrorText_destroy(ErrorText *t)
{
    free(t->data);
    *t = (ErrorText){ 0 };
}

static size_t find(TextView text, const char *what, bool fromTheEnd)
{
    size_t length = strlen(what), found = SIZE_MAX;
    for (size_t i = 0; length <= text.length && i <= text.length - length; i++) {
        if (memcmp(text.data + i, what, length))
            continue;
        found = i;
        if (!fromTheEnd)
            break;
    }
    return found;
}
/// The message is cut at 2,048 units of UTF-16, never inside of a letter.
static TextView clampErrorMessage(TextView message)
{
    enum { maxLength = 2048 };
    size_t units = 0, i = 0;
    while (i < message.length) {
        unsigned char c = (unsigned char)message.data[i];
        size_t bytes = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        units += bytes == 4 ? 2 : 1;
        if (units > maxLength || bytes > message.length - i)
            break;
        i += bytes;
    }
    return (TextView){ message.data, i };
}
static size_t spaceAt(const char *p, size_t length)
{
    unsigned char c = (unsigned char)*p;
    if (c == ' ' || (c >= '\t' && c <= '\r'))
        return 1;
    if (length < 3)
        return 0;
    static const char spaces[][4] = { "\u1680", "\u2000", "\u2001", "\u2002", "\u2003", "\u2004", "\u2005", "\u2006", "\u2007", "\u2008", "\u2009", "\u200a", "\u2028", "\u205f", "\u3000" };
    for (size_t i = 0; i < sizeof spaces / sizeof *spaces; i++) {
        if (!memcmp(p, spaces[i], 3))
            return 3;
    }
    return 0;
}
static TextView trim(TextView v)
{
    for (size_t n; v.length && (n = spaceAt(v.data, v.length));)
        v = (TextView){ v.data + n, v.length - n };
    while (v.length) {
        if (spaceAt(v.data + v.length - 1, 1))
            v.length--;
        else if (v.length >= 3 && spaceAt(v.data + v.length - 3, 3) == 3)
            v.length -= 3;
        else
            break;
    }
    return v;
}

static void appendEvaluating(ErrorText *out, TextView source)
{
    ErrorText_appendString(out, " (evaluating '");
    appendView(out, source);
    ErrorText_appendString(out, "')");
}
static void appendApproximate(ErrorText *out, TextView message, TextView source)
{
    appendView(out, clampErrorMessage(message));
    ErrorText_appendString(out, " (near '...");
    appendView(out, source);
    ErrorText_appendString(out, "...')");
}

/// 'foo.bar' out of 'foo.bar(baz)', from the right to the left. Empty: no such place. Brackets in texts mislead it, as in JavaScriptCore; the sentences of the stock `bun` show it.
static TextView functionCallBase(TextView source)
{
    const TextView none = { NULL, 0 };
    if (source.length < 2 || source.data[source.length - 1] != ')')
        return none;
    size_t i = source.length - 2;
    uint32_t depth = 1;
    bool isInComment = false;
    while (depth && i) {
        char c = source.data[i], before = source.data[i - 1];
        if (isInComment) {
            if (c == '*' && before == '/') {
                isInComment = false;
                i--;
            }
        } else if (c == '(')
            depth--;
        else if (c == ')')
            depth++;
        else if (c == '/' && before == '*') {
            isInComment = true;
            i--;
        }
        if (i)
            i--;
    }
    if (depth)
        return none;
    if (i > 1 && source.data[i] == '.' && source.data[i - 1] == '?')
        i -= 2;
    return (TextView){ source.data, i + 1 };
}

static void appendNotAFunction(ErrorText *out, TextView message, TextView source, RuntimeType type)
{
    TextView base = functionCallBase(source);
    if (!base.length) {
        appendApproximate(out, message, source);
        return;
    }
    size_t at = find(message, "is not a function", true);
    RELEASE_ASSERT(at != SIZE_MAX && at);
    appendView(out, base);
    ErrorText_appendString(out, " is not a function. (In '");
    appendView(out, source);
    ErrorText_appendString(out, "', '");
    appendView(out, base);
    ErrorText_appendString(out, "' is ");
    if (type == RuntimeType_Symbol)
        ErrorText_appendString(out, "a Symbol");
    else {
        if (type == RuntimeType_Object)
            ErrorText_appendString(out, "an instance of ");
        appendView(out, (TextView){ message.data, at - 1 });
    }
    ErrorText_appendString(out, ")");
}
/// The right side of `word`. A text that has the word twice is not taken apart.
static void appendRightSide(ErrorText *out, const char *word, const char *sentence, TextView message, TextView source)
{
    size_t at = find(source, word, true);
    if (at == SIZE_MAX) {
        appendView(out, message);
        return;
    }
    if (find(source, word, false) != at)
        appendView(out, message);
    else {
        size_t behind = at + strlen(word);
        appendView(out, trim((TextView){ source.data + behind, source.length - behind }));
        ErrorText_appendString(out, sentence);
    }
    appendEvaluating(out, source);
}

void SourceAppender_append(ErrorText *out, SourceAppender appender, TextView message, TextView source, RuntimeType type, bool isExact)
{
    if (appender == Appender_none) {
        appendView(out, message);
        return;
    }
    if (!isExact) {
        appendApproximate(out, message, source);
        return;
    }
    switch (appender) {
    case Appender_none:
        __builtin_unreachable();
    case Appender_default:
        appendView(out, clampErrorMessage(message));
        appendEvaluating(out, source);
        return;
    case Appender_notAFunction:
        appendNotAFunction(out, message, source, type);
        return;
    case Appender_invalidIn:
        appendRightSide(out, "in", " is not an Object.", message, source);
        return;
    case Appender_instanceofNotFunction:
        appendRightSide(out, "instanceof", " is not a function.", message, source);
        return;
    case Appender_hasInstanceNotFunction:
        appendRightSide(out, "instanceof", "[Symbol.hasInstance] is not a function, undefined, or null.", message, source);
        return;
    case Appender_invalidPrototype: {
        size_t at = find(source, "extends", true);
        if (at == SIZE_MAX || find(source, "extends", false) != at) {
            appendView(out, message);
            appendEvaluating(out, source);
        } else
            ErrorText_appendString(out, "The value of the superclass's prototype property is not an object or null.");
        return;
    }
    }
    __builtin_trap();
}

/// errorDescriptionForValue. JS_ToCStringLen() of what is no object runs no script.
static RuntimeType describe(JSGlobalObject *ctx, JSValue value, ErrorText *out)
{
    if (js_is_object(value)) {
        JSObject *object = (JSObject *)(void *)JSValue_asCell(value);
        ErrorText_appendString(out, JS_IsFunction(ctx, value) ? "function" : JSObject_calculatedClassName(object));
        return RuntimeType_Object;
    }
    bool isString = js_is_string(value), isSymbol = js_is_symbol(value);
    JSValue text = isSymbol ? js_symbol_descriptive_string(ctx, value) : value;
    size_t length;
    const char *letters = JS_ToCStringLen(ctx, &length, text);
    if (!letters)
        out->hasOverflowed = true;
    else {
        if (isString)
            ErrorText_appendString(out, "\"");
        ErrorText_append(out, letters, length);
        if (isString)
            ErrorText_appendString(out, "\"");
        JS_FreeCString(ctx, letters);
    }
    if (isSymbol)
        JS_FreeValue(ctx, text);
    return isSymbol ? RuntimeType_Symbol : RuntimeType_Other;
}

bool CodeBlock_expressionText(const CodeBlock *codeBlock, InstPC instPC, TextView *source)
{
    UnlinkedCodeBlock *unlinked = codeBlock->unlinkedCode;
    const char *text;
    size_t length;
    if (!unlinked->expressionInfo || !CodeBlock_sourceText(codeBlock, &text, &length))
        return false;
    Lock_lock(&unlinked->lock);
    ExpressionInfoEntry entry = ExpressionInfo_entryForInstPC(unlinked->expressionInfo, &unlinked->lock, instPC);
    Lock_unlock(&unlinked->lock);
    if (entry.startOffset >= entry.endOffset || entry.endOffset > length)
        return false;
    *source = (TextView){ text + entry.startOffset, entry.endOffset - entry.startOffset };
    return true;
}
/// The text of the instruction where the frame on top stands. False: a function in C, or its text was not kept.
static bool findSource(VM *vm, TextView *source, bool *isExact)
{
    CallFrame *top = VM_fields(vm)->topCallFrame;
    if (!top)
        return false;
    StackVisitor visitor;
    StackVisitor_begin(&visitor, vm, top);
    if (!visitor.callFrame || !visitor.codeBlock)
        return false;
    *isExact = true;
    return CodeBlock_expressionText(visitor.codeBlock, visitor.bytecodeIndex, source);
}

static void throwWithText(JSGlobalObject *ctx, ErrorText *message, RuntimeType type, SourceAppender appender, const TextView *source, bool isExact)
{
    VM *vm = JSGlobalObject_vm(ctx);
    ErrorText whole = { 0 };
    bool hasSource = !message->hasOverflowed && source;
    if (hasSource)
        SourceAppender_append(&whole, appender, (TextView){ message->data, message->length }, *source, type, isExact);
    const ErrorText *used = hasSource ? &whole : message;
    if (used->hasOverflowed) {
        VM_tryClearException(vm);
        throwOutOfMemoryError(ctx);
    } else
        VM_throwException(ctx, JSValue_fromCell(ErrorInstance_create(ctx, ErrorType_TypeError, used->data, used->length)));
    ErrorText_destroy(&whole);
    ErrorText_destroy(message);
}
static void throwWithSource(JSGlobalObject *ctx, ErrorText *message, RuntimeType type, SourceAppender appender)
{
    TextView source;
    bool isExact = true;
    throwWithText(ctx, message, type, appender, findSource(JSGlobalObject_vm(ctx), &source, &isExact) ? &source : NULL, isExact);
}
static void throwForValue(JSGlobalObject *ctx, JSValue value, const char *sentence, SourceAppender appender)
{
    ErrorText message = { 0 };
    RuntimeType type = describe(ctx, value, &message);
    ErrorText_appendString(&message, sentence);
    throwWithSource(ctx, &message, type, appender);
}
void throwNotAFunctionError(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, " is not a function", Appender_notAFunction); }
static void throwForValueAt(JSGlobalObject *ctx, JSValue value, const char *sentence, SourceAppender appender, const CodeBlock *codeBlock, BytecodeIndex index)
{
    ErrorText message = { 0 };
    TextView source;
    RuntimeType type = describe(ctx, value, &message);
    ErrorText_appendString(&message, sentence);
    throwWithText(ctx, &message, type, appender, codeBlock && CodeBlock_expressionText(codeBlock, BytecodeIndex_offset(index), &source) ? &source : NULL, true);
}
void throwNotAFunctionErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index) { throwForValueAt(ctx, value, " is not a function", Appender_notAFunction, codeBlock, index); }
void throwNotAConstructorErrorAt(JSGlobalObject *ctx, JSValue value, CodeBlock *codeBlock, BytecodeIndex index) { throwForValueAt(ctx, value, " is not a constructor", Appender_default, codeBlock, index); }
void throwNotAConstructorError(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, " is not a constructor", Appender_default); }
void throwNotAnObjectError(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, " is not an object", Appender_default); }
void throwInvalidInParameterError(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, " is not an Object.", Appender_invalidIn); }
void throwInvalidInstanceofParameterErrorNotFunction(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, "  is not a function", Appender_instanceofNotFunction); }
void throwInvalidInstanceofParameterErrorHasInstanceValueNotFunction(JSGlobalObject *ctx, JSValue value)
{
    throwForValue(ctx, value, " [Symbol.hasInstance] is not a function, undefined, or null", Appender_hasInstanceNotFunction);
}
void throwInvalidPrototypeError(JSGlobalObject *ctx, JSValue value) { throwForValue(ctx, value, " is not an object or null", Appender_invalidPrototype); }

void throwTypeErrorWithSource(JSGlobalObject *ctx, const char *sentence, SourceAppender appender)
{
    ErrorText message = { 0 };
    ErrorText_appendString(&message, sentence);
    throwWithSource(ctx, &message, RuntimeType_Nothing, appender);
}
static void throwReferenceError(JSGlobalObject *ctx, const char *front, const char *name, const char *behind, const char *without)
{
    ErrorText t = { 0 };
    if (name) {
        ErrorText_appendString(&t, front);
        ErrorText_appendString(&t, name);
        ErrorText_appendString(&t, behind);
    }
    bool isWhole = name && !t.hasOverflowed;
    const char *text = isWhole ? t.data : without;
    VM_throwException(ctx, JSValue_fromCell(ErrorInstance_create(ctx, ErrorType_ReferenceError, text, isWhole ? t.length : strlen(without))));
    ErrorText_destroy(&t);
}
void throwUndefinedVariableError(JSGlobalObject *ctx, const char *name) { throwReferenceError(ctx, "", name, " is not defined", "Variable is not defined"); }
void throwTDZError(JSGlobalObject *ctx, const char *name) { throwReferenceError(ctx, "Cannot access '", name, "' before initialization.", "Cannot access uninitialized variable."); }
