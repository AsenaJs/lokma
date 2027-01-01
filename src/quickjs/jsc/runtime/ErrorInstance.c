/// See ErrorInstance.h (our own code from our own description; ErrorInstance.* is LGPL and was not read).
#include "ErrorInstance.h"
#include "ExceptionsWanted.h"
#include "HeapInternals.h"
#include "JSCell.h"
#include "thunks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    __JS_ATOM_NULL,
#define DEF(name, str) JS_ATOM_##name,
#include "quickjs-atom.h"
#undef DEF
    JS_ATOM_END
};
extern const HeapCellType ErrorInstance_heapCellType;
void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
extern const ClassInfo ErrorInstance_info;
enum { firstCapacity = 256 };

/// A text that grows, of 16 bits as long as it is written. Without memory it stays as it is and says so.
typedef struct Text { uint16_t *letters; uint32_t length, capacity; bool isLost; } Text;
static bool Text_reserve(Text *t, uint32_t more)
{
    if (t->isLost || t->capacity - t->length >= more)
        return !t->isLost;
    uint64_t wanted = (uint64_t)t->length + more, capacity = t->capacity ? 2 * (uint64_t)t->capacity : firstCapacity;
    if (capacity < wanted)
        capacity = wanted;
    uint16_t *letters = capacity > INT32_MAX / 2 ? NULL : realloc(t->letters, capacity * sizeof *letters);
    if (!letters)
        return t->isLost = true, false;
    t->letters = letters;
    t->capacity = (uint32_t)capacity;
    return true;
}
static void Text_appendView(Text *t, StringView v)
{
    if (!Text_reserve(t, v.length))
        return;
    StringView_getCharacters16(v, t->letters + t->length);
    t->length += v.length;
}
static void Text_append(Text *t, const char *text) { Text_appendView(t, (StringView){ text, (uint32_t)strlen(text), true }); }
static void Text_appendNumber(Text *t, uint32_t number)
{
    char digits[16];
    snprintf(digits, sizeof digits, ":%u", number);
    Text_append(t, digits);
}
/// The letters of a text that may be a rope, without resolving it: that could make a cell.
static void Text_appendString(Text *t, const JSString *s)
{
    const JSString **pending = NULL;
    size_t count = 0, capacity = 0;
    for (;;) {
        if (!JSString_isRope(s))
            Text_appendView(t, StringImpl_view(JSString_valueInternal(s)));
        else {
            const JSRopeString *rope = (const JSRopeString *)(const void *)s;
            if (!JSString_isSubstring(s)) {
                if (count + 2 > capacity) {
                    capacity = capacity ? capacity * 2 : 16;
                    const JSString **grown = realloc(pending, capacity * sizeof *grown);
                    if (!grown) {
                        t->isLost = true;
                        break;
                    }
                    pending = grown;
                }
                if (JSRopeString_fiber2(rope))
                    pending[count++] = JSRopeString_fiber2(rope);
                pending[count++] = JSRopeString_fiber1(rope);
                s = JSRopeString_fiber0(rope);
                continue;
            }
            StringView base = StringImpl_view(JSString_valueInternal(JSRopeString_substringBase(rope)));
            Text_appendView(t, StringView_substring(base, JSRopeString_substringOffset(rope), JSString_length(s)));
        }
        if (!count || t->isLost)
            break;
        s = pending[--count];
    }
    free(pending);
}
static StringImpl *Text_finish(Text *t)
{
    StringImpl *made = t->length && !t->isLost ? StringImpl_create8BitIfPossible(t->letters, t->length) : NULL;
    free(t->letters);
    return made;
}

static const JSString *ownText(const JSObject *o, JSAtom name)
{
    uint32_t attributes;
    PropertyOffset offset = Structure_getConcurrently(JSCell_structure(&o->cell), name, &attributes);
    if (offset == invalidOffset || attributes & (Accessor | CustomAccessor | CustomValue))
        return NULL;
    JSValue value = *JSObject_locationForOffset((JSObject *)(uintptr_t)o, offset);
    if (!JSValue_isCell(value) || value == ValueEmpty || JSValue_asCell(value)->type != StringType)
        return NULL;
    const JSString *text = (const JSString *)(const void *)JSValue_asCell(value);
    return JSString_length(text) ? text : NULL;
}
static bool appendName(VM *vm, Text *to, const JSCell *callee, const CodeBlock *codeBlock)
{
    JSAtom name = 0;
    if (callee && callee->type == JSFunctionType) {
        const JSString *text = ownText((const JSObject *)(const void *)callee, JS_ATOM_name);
        if (text) {
            Text_appendString(to, text);
            return true;
        }
        const JSCell *executable = JSFunction_executable((const JSFunction *)(const void *)callee);
        if (executable && executable->type == NativeExecutableType)
            name = ((const NativeExecutable *)(const void *)executable)->name;
    }
    if (codeBlock && codeBlock->ownerExecutable->unlinkedExecutable)
        name = codeBlock->ownerExecutable->unlinkedExecutable->ecmaName;
    if (!name || name == JS_ATOM_empty_string)
        return false;
    StringView view = StringImpl_view(JSAtom_impl(vm, name));
    Text_appendView(to, view);
    return view.length > 0;
}
bool ErrorStackFrame_hasName(VM *vm, const JSCell *callee, const CodeBlock *codeBlock)
{
    Text text = { 0 };
    bool has = appendName(vm, &text, callee, codeBlock);
    free(text.letters);
    return has;
}
StringImpl *ErrorStackFrame_name(VM *vm, const JSCell *callee, const CodeBlock *codeBlock)
{
    Text text = { 0 };
    if (appendName(vm, &text, callee, codeBlock))
        return Text_finish(&text);
    free(text.letters);
    return NULL;
}

static ExpressionInfoEntry placeAt(UnlinkedCodeBlock *u, BytecodeIndex index)
{
    if (!u->expressionInfo)
        return (ExpressionInfoEntry){ 0 };
    Lock_lock(&u->lock);
    ExpressionInfoEntry entry = ExpressionInfo_entryForInstPC(u->expressionInfo, &u->lock, index);
    Lock_unlock(&u->lock);
    return entry;
}
/// A script of the library shows the place that JavaScriptCore gives all of them, and `native` for its file.
static bool isOfLibrary(const CodeBlock *codeBlock)
{
    const UnlinkedFunctionExecutable *u = codeBlock->ownerExecutable->unlinkedExecutable;
    return u && u->isBuiltinFunction;
}
/// The constructor of a class that writes none has no places in the text, whose letters are those of the class: it shows no file, and a column of its own.
static uint32_t implicitColumn(const CodeBlock *codeBlock)
{
    const UnlinkedFunctionExecutable *u = codeBlock->ownerExecutable->unlinkedExecutable;
    if (!u || u->constructorKind == ConstructorKind_None || placeAt(codeBlock->unlinkedCode, 0).line)
        return 0;
    return u->constructorKind == ConstructorKind_Extends ? 28 : 11;
}
bool ErrorStackFrame_position(const ErrorStackFrame *f, uint32_t *line, uint32_t *column)
{
    const CodeBlock *codeBlock = f->frame.codeBlock;
    if (!codeBlock)
        return false;
    if (isOfLibrary(codeBlock)) {
        *line = 1;
        *column = 11;
        return true;
    }
    if (*line = 1, (*column = implicitColumn(codeBlock)))
        return true;
    ExpressionInfoEntry entry = placeAt(codeBlock->unlinkedCode, f->frame.bytecodeIndex);
    *line = entry.line;
    *column = entry.column;
    return entry.line != 0;
}

ErrorInfo ErrorInfo_compute(VM *vm, const ErrorStackFrame *frames, uint32_t count, const StringImpl *parsedFile, uint32_t parsedLine, uint32_t parsedColumn)
{
    ErrorInfo info = { 0 };
    Text text = { 0 };
    JSAtom first = count && frames[0].frame.codeBlock ? ScriptExecutable_sourceURL(frames[0].frame.codeBlock->ownerExecutable) : 0;
    if (parsedFile) {
        info.hasPosition = true;
        info.line = parsedLine;
        info.column = parsedColumn;
        info.sourceURL = StringImpl_ref((StringImpl *)(uintptr_t)parsedFile);
        if (!first || !StringImpl_equal(JSAtom_impl(vm, first), parsedFile)) {
            Text_append(&text, "\n    at <parse> (");
            Text_appendView(&text, StringImpl_view(parsedFile));
            Text_appendNumber(&text, parsedLine);
            Text_append(&text, ")");
        }
    }
    for (uint32_t i = 0; i < count; i++) {
        const ErrorStackFrame *f = &frames[i];
        Text_append(&text, "\n    at ");
        uint32_t before = text.length;
        Text name = { 0 };
        bool hasName = appendName(vm, &name, f->frame.callee, f->frame.codeBlock);
        if (hasName && f->type == ErrorCode_Constructor)
            Text_append(&text, "new ");
        if (hasName && !name.isLost)
            Text_appendView(&text, (StringView){ name.letters, name.length, false });
        free(name.letters);
        if (!hasName && (f->type == ErrorCode_Function || f->type == ErrorCode_Constructor || f->type == ErrorCode_Eval))
            Text_append(&text, "<anonymous>");
        bool isNamed = text.length != before;
        if (isNamed)
            Text_append(&text, " (");
        uint32_t line, column;
        bool hasPosition = ErrorStackFrame_position(f, &line, &column), isImplicit = f->frame.codeBlock && implicitColumn(f->frame.codeBlock);
        bool isNative = !f->frame.codeBlock || isOfLibrary(f->frame.codeBlock);
        JSAtom file = !isNative && !isImplicit ? ScriptExecutable_sourceURL(f->frame.codeBlock->ownerExecutable) : 0;
        if (isNative)
            Text_append(&text, "native");
        else if (file)
            Text_appendView(&text, StringImpl_view(JSAtom_impl(vm, file)));
        else
            Text_append(&text, "unknown");
        if (hasPosition) {
            Text_appendNumber(&text, line);
            Text_appendNumber(&text, column);
        }
        if (isNamed)
            Text_append(&text, ")");
        if (hasPosition && !info.hasPosition) {
            info.hasPosition = true;
            info.line = line;
            info.column = column;
            info.sourceURL = file ? StringImpl_ref(JSAtom_impl(vm, file)) : NULL;
        }
    }
    info.frames = Text_finish(&text);
    return info;
}
void ErrorInfo_destroy(VM *vm, ErrorInfo *info)
{
    if (info->frames)
        StringImpl_deref(vm, info->frames);
    if (info->sourceURL)
        StringImpl_deref(vm, info->sourceURL);
    *info = (ErrorInfo){ 0 };
}

static ErrorInstance *errorOf(const JSCell *cell) { return (ErrorInstance *)(uintptr_t)cell; }
/// The frames become text. Called by a question and by the end of a marking.
static void computeErrorInfo(VM *vm, ErrorInstance *e)
{
    if (!e->stackTrace && !e->parsedFile)
        return;
    e->info = ErrorInfo_compute(vm, e->stackTrace, e->stackTraceSize, e->parsedFile, e->parsedLine, e->parsedColumn);
    free(e->stackTrace);
    e->stackTrace = NULL;
    e->stackTraceSize = 0;
    if (e->parsedFile)
        StringImpl_deref(vm, e->parsedFile);
    e->parsedFile = NULL;
}
static bool finalizeUnconditionally(void *opaque, void *cell, uint8_t cellKind)
{
    (void)cellKind;
    ErrorInstance *e = errorOf(cell);
    for (uint32_t i = 0; i < e->stackTraceSize; i++) {
        const StackFrame *f = &e->stackTrace[i].frame;
        if ((f->codeBlock && !Heap_isMarked(f->codeBlock)) || (f->callee && !Heap_isMarked(f->callee))) {
            computeErrorInfo(opaque, e);
            break;
        }
    }
    return false;
}
static void finalizeAll(VM *vm, CollectionScope scope) { (void)scope, Subspace_forEachMarkedCell(&VM_errorInstances(vm)->space.base, finalizeUnconditionally, vm); }
void ErrorInstances_initialize(VM *vm)
{
    MarkedSpace *space = Heap_objectSpace(vm);
    IsoSubspace_initialize(&VM_errorInstances(vm)->space, space, "ErrorInstance", &ErrorInstance_heapCellType, sizeof(ErrorInstance), &space->defaultAllocator);
    Heap_registerEndOfCollectionPass(End_errorInstances, finalizeAll);
}
void ErrorInstances_end(VM *vm)
{
    JSAtom *names = VM_errorInstances(vm)->names;
    for (int i = 0; i < numberOfErrorNames; i++) {
        if (names[i])
            JS_FreeAtomRT(vm, names[i]);
        names[i] = 0;
    }
}

ErrorInstance *ErrorInstance_createWithStructure(VM *vm, Structure *s)
{
    LocalAllocator *allocator = &VM_errorInstances(vm)->space.localAllocator;
    ErrorInstance *e = LocalAllocator_allocate(vm, allocator, allocator->freeList.cellSize, AllocationFailureMode_Assert);
    memset((void *)e, 0, sizeof *e);
    JSCell_initialize(&e->object.cell, s);
    return JSCell_finishCreation(vm, e);
}
/// For the exceptions of the core: not protected, never NULL.
JSCell *ErrorInstance_create(JSGlobalObject *ctx, ErrorType type, const char *message, size_t length)
{
    JSValue made = ErrorInstance_createProtected(ctx, type, message, length);
    if (made == ValueException)
        crashBecauseMemoryIsExhausted("an error");
    Heap_unprotect(JSGlobalObject_vm(ctx), made);
    return JSValue_asCell(made);
}
void ErrorInstance_visitChildren(JSCell *cell, SlotVisitor *v)
{
    const ErrorInstance *e = errorOf(cell);
    JSObject_visitChildren(cell, v);
    for (uint32_t i = 0; e->holdsFrames && i < e->stackTraceSize; i++) {
        const StackFrame *f = &e->stackTrace[i].frame;
        if (f->callee)
            SlotVisitor_appendCell(v, f->callee);
        if (f->codeBlock)
            SlotVisitor_appendCell(v, f->codeBlock);
    }
    SlotVisitor_reportExtraMemoryVisited(v, errorOf(cell)->stackTraceSize * sizeof(ErrorStackFrame));
}
void ErrorInstance_destroy(VM *vm, JSCell *cell)
{
    ErrorInstance *e = errorOf(cell);
    free(e->stackTrace);
    if (e->parsedFile)
        StringImpl_deref(vm, e->parsedFile);
    ErrorInfo_destroy(vm, &e->info);
}
ErrorStackFrame *ErrorStackFrames_reallocate(ErrorStackFrame *frames, uint32_t capacity)
{
    if (capacity)
        return realloc(frames, capacity * sizeof *frames);
    free(frames);
    return NULL;
}
void ErrorInstance_holdFrames(ErrorInstance *e) { e->holdsFrames = true; }
bool ErrorInstance_isUncatchable(const JSObject *error) { return errorOf(&error->cell)->isUncatchable; }
void ErrorInstance_setUncatchable(JSObject *error, bool on) { errorOf(&error->cell)->isUncatchable = on; }
void ErrorInstance_setStackTrace(VM *vm, ErrorInstance *e, ErrorStackFrame *frames, uint32_t count, StringImpl *parsedFile, uint32_t line, uint32_t column)
{
    if (e->hasStack || (!count && !parsedFile)) {
        free(frames);
        if (parsedFile)
            StringImpl_deref(vm, parsedFile);
        return;
    }
    e->stackTrace = frames;
    e->stackTraceSize = count;
    e->parsedFile = parsedFile;
    e->parsedLine = line;
    e->parsedColumn = column;
    e->hasStack = true;
    if (e->holdsFrames)
        Heap_writeBarrierOwner(vm, &e->object.cell);
    Heap_reportExtraMemoryAllocated(vm, &e->object.cell, count * sizeof *frames);
}

bool ErrorInstance_materializeErrorInfoIfNeeded(JSGlobalObject *ctx, ErrorInstance *e)
{
    if (!e->hasStack)
        return true;
    VM *vm = JSGlobalObject_vm(ctx);
    const JSAtom *names = VM_errorInstances(vm)->names;
    JSValue callSites = e->stackTrace || e->parsedFile ? ErrorInstance_callSites(ctx, e->stackTrace, e->stackTraceSize, e->parsedFile, e->parsedLine, e->parsedColumn) : ValueUndefined;
    if (callSites == ValueException)
        return false;
    computeErrorInfo(vm, e);
    e->hasStack = false;
    ErrorInfo info = e->info;
    e->info = (ErrorInfo){ 0 };
    PutPropertySlot slot = { 0 };
    if (info.hasPosition) {
        JSValue line = JSValue_fromInt32((int32_t)info.line), column = JSValue_fromInt32((int32_t)info.column);
        JSObject_putDirect(vm, &e->object, names[ErrorName_originalLine], line, DontEnum, &slot);
        JSObject_putDirect(vm, &e->object, names[ErrorName_originalColumn], column, DontEnum, &slot);
        JSObject_putDirect(vm, &e->object, names[ErrorName_line], line, DontEnum, &slot);
        JSObject_putDirect(vm, &e->object, names[ErrorName_column], column, DontEnum, &slot);
        StringImpl *file = info.sourceURL;
        JSString *text = jsStringFromImpl(vm, file ? StringImpl_ref(file) : StringImpl_create8((const Latin1Character *)"", 0));
        if (text)
            JSObject_putDirect(vm, &e->object, names[ErrorName_sourceURL], JSValue_fromCell(&text->cell), DontEnum, &slot);
    }
    JSValue stack = ErrorInstance_stackText(ctx, &e->object, info.frames);
    ErrorInfo_destroy(vm, &info);
    if (stack == ValueException) {
        Heap_unprotect(vm, callSites);
        return false;
    }
    JSObject_putDirect(vm, &e->object, JS_ATOM_stack, stack, DontEnum, &slot);
    Heap_unprotect(vm, stack);
    if (callSites == ValueUndefined)
        return true;
    stack = ErrorInstance_prepareStackTrace(ctx, &e->object, callSites);
    if (stack == ValueException)
        return false;
    JSObject_putDirect(vm, &e->object, JS_ATOM_stack, stack, DontEnum, &slot);
    Heap_unprotect(vm, stack);
    return true;
}
static bool isMadeLate(JSGlobalObject *ctx, const JSObject *o, JSAtom name)
{
    if (!errorOf(&o->cell)->hasStack)
        return false;
    if (name == JS_ATOM_stack)
        return true;
    const JSAtom *names = VM_errorInstances(JSGlobalObject_vm(ctx))->names;
    for (int i = 0; i < numberOfErrorNames; i++)
        if (names[i] == name)
            return true;
    return false;
}
static bool make(JSGlobalObject *ctx, JSObject *o, JSAtom name) { return !isMadeLate(ctx, o, name) || ErrorInstance_materializeErrorInfoIfNeeded(ctx, errorOf(&o->cell)); }

/// An answer for which the properties were made first is not cached: the asker looked at the structure before.
static bool ErrorInstance_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    if (!isMadeLate(ctx, o, name))
        return JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
    bool found = ErrorInstance_materializeErrorInfoIfNeeded(ctx, errorOf(&o->cell)) && JSObject_getOwnPropertySlotOrdinary(ctx, o, name, slot);
    slot->isCacheable = false;
    return found;
}
static PropertyRefusal ErrorInstance_put(JSGlobalObject *ctx, JSObject *o, JSAtom name, JSValue value, JSValue receiver, PutPropertySlot *slot)
{
    if (!isMadeLate(ctx, o, name))
        return JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
    if (!ErrorInstance_materializeErrorInfoIfNeeded(ctx, errorOf(&o->cell)))
        return PropertyRefusal_Threw;
    PropertyRefusal refusal = JSObject_putOrdinary(ctx, o, name, value, receiver, slot);
    slot->type = PutPropertySlot_Uncachable;
    return refusal;
}
static PropertyRefusal ErrorInstance_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, const PropertyDescriptor *descriptor)
{
    return make(ctx, o, name) ? JSObject_defineOwnPropertyOrdinary(ctx, o, name, descriptor) : PropertyRefusal_Threw;
}
static bool ErrorInstance_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name, DeletePropertySlot *slot)
{
    bool isLate = isMadeLate(ctx, o, name), done = make(ctx, o, name) && JSObject_deletePropertyOrdinary(ctx, o, name, slot);
    slot->isCacheable &= !isLate;
    return done;
}
static bool ErrorInstance_getOwnPropertyNames(JSGlobalObject *ctx, JSObject *o, const OwnPropertyNames *names)
{
    if (!ErrorInstance_materializeErrorInfoIfNeeded(ctx, errorOf(&o->cell)))
        return false;
    JSObject_forEachOwnIndex(o, names->index, names->opaque);
    JSObject_forEachOwnProperty(ctx, o, names->name, names->opaque);
    return true;
}
const PropertyMethods ErrorInstance_propertyMethods = {
    .getOwnPropertySlot = ErrorInstance_getOwnPropertySlot, .put = ErrorInstance_put, .defineOwnProperty = ErrorInstance_defineOwnProperty, .deleteProperty = ErrorInstance_deleteProperty,
    .getOwnPropertyNames = ErrorInstance_getOwnPropertyNames,
};
