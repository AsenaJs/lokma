/// The three kinds of `arguments`. After runtime/GenericArgumentsImplInlines.h, DirectArguments.cpp, ScopedArguments.cpp, ClonedArguments.cpp (two-clause BSD).
#include "ScopeInternals.h"

static bool isDirect(const JSObject *o) { return o->cell.type == DirectArgumentsType; }
static bool isCloned(const JSObject *o) { return o->cell.type == ClonedArgumentsType; }
static DirectArguments *direct(const JSObject *o) { return (DirectArguments *)o; }
static ScopedArguments *scoped(const JSObject *o) { return (ScopedArguments *)o; }
static ClonedArguments *cloned(const JSObject *o) { return (ClonedArguments *)o; }
static bool isSpecialName(JSAtom name) { return name == ScopeAtom_length || name == ScopeAtom_callee || name == ScopeAtom_Symbol_iterator; }
static RealmScopeStructures *realmOf(const JSObject *o) { return JSGlobalObject_scopeStructures(JSCell_structure(&o->cell)->realm); }

void DirectArguments_visitChildren(JSCell *cell, SlotVisitor *v)
{
    DirectArguments *a = (DirectArguments *)cell;
    JSObject_visitChildren(cell, v);
    if (a->modifiedArgumentsDescriptor)
        SlotVisitor_markAuxiliary(v, a->modifiedArgumentsDescriptor);
    if (a->mappedArguments)
        SlotVisitor_markAuxiliary(v, a->mappedArguments);
    for (uint32_t i = 0, n = a->length > a->minCapacity ? a->length : a->minCapacity; i < n; i++)
        SlotVisitor_append(v, __atomic_load_n(&a->storage[i], __ATOMIC_RELAXED));
    if (a->callee)
        SlotVisitor_appendCell(v, a->callee);
}
void ScopedArguments_visitChildren(JSCell *cell, SlotVisitor *v)
{
    ScopedArguments *a = (ScopedArguments *)cell;
    JSObject_visitChildren(cell, v);
    if (a->modifiedArgumentsDescriptor)
        SlotVisitor_markAuxiliary(v, a->modifiedArgumentsDescriptor);
    SlotVisitor_appendCell(v, a->callee);
    SlotVisitor_appendCell(v, a->table);
    SlotVisitor_appendCell(v, a->scope);
    if (!a->storage)
        return;
    SlotVisitor_markAuxiliary(v, a->storage);
    for (uint32_t i = a->table->length; i < a->totalLength; i++)
        SlotVisitor_append(v, __atomic_load_n(&a->storage[i - a->table->length], __ATOMIC_RELAXED));
}
void ClonedArguments_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSObject_visitChildren(cell, v);
    if (((ClonedArguments *)cell)->callee)
        SlotVisitor_appendCell(v, ((ClonedArguments *)cell)->callee);
}

/// Births.
static void *auxiliary(VM *vm, size_t size, AllocationFailureMode mode) { return Heap_allocate(vm, size, (CellAttributes){ DoesNotNeedDestruction, HeapCell_Auxiliary }, mode); }
static DirectArguments *newDirect(VM *vm, Structure *structure, uint32_t length, uint32_t capacity, JSFunction *callee)
{
    assert(capacity >= length);
    DirectArguments *a = Cell_allocate(vm, sizeof *a + (size_t)capacity * sizeof(JSValue));
    memset(a, 0, sizeof *a);
    Cell_initialize(&a->object.cell, structure);
    a->length = length;
    a->minCapacity = capacity;
    a->callee = callee;
    return a;
}
DirectArguments *DirectArguments_create(VM *vm, Structure *structure, uint32_t length, uint32_t capacity)
{
    DirectArguments *a = newDirect(vm, structure, length, capacity, NULL);
    for (uint32_t i = 0; i < capacity; i++)
        a->storage[i] = ValueUndefined;
    return JSCell_finishCreation(vm, a);
}
DirectArguments *DirectArguments_createByCopying(VM *vm, Structure *structure, const JSValue *values, uint32_t length, uint32_t capacity, JSFunction *callee)
{
    DirectArguments *a = newDirect(vm, structure, length, capacity, callee);
    gcSafeMemcpy(a->storage, values, capacity * sizeof *values);
    return JSCell_finishCreation(vm, a);
}
ScopedArguments *ScopedArguments_createByCopying(VM *vm, Structure *structure, const JSValue *values, uint32_t totalLength, JSFunction *callee, ScopedArgumentsTable *table, JSLexicalEnvironment *scope)
{
    uint32_t named = table->length, overflow = totalLength > named ? totalLength - named : 0;
    JSValue *storage = NULL;
    if (overflow) {
        storage = auxiliary(vm, overflow * sizeof *storage, AllocationFailureMode_Assert);
        gcSafeMemcpy(storage, values + named, overflow * sizeof *storage);
    }
    ScopedArguments *a = Cell_allocate(vm, sizeof *a);
    memset(a, 0, sizeof *a);
    Cell_initialize(&a->object.cell, structure);
    a->totalLength = totalLength;
    a->callee = callee;
    a->table = table;
    a->scope = scope;
    a->storage = storage;
    return JSCell_finishCreation(vm, a);
}
ClonedArguments *ClonedArguments_createByCopying(JSGlobalObject *ctx, Structure *structure, const JSValue *values, uint32_t length, JSFunction *callee, Butterfly *butterfly)
{
    VM *vm = VM_ofCell(structure);
    bool isSlowPut = (Structure_indexingType(structure) & IndexingShapeMask) >= ArrayStorageShape;
    if (length > IndexingHeader_maximumLength) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    if (!butterfly) {
        size_t properties = Structure_outOfLineCapacity(Structure_maxOffset(structure)) * sizeof(JSValue), head = isSlowPut ? sizeof(ArrayStorage) : 0;
        char *base = auxiliary(vm, properties + sizeof(IndexingHeader) + head + (size_t)length * sizeof(JSValue), AllocationFailureMode_ReturnNull);
        if (base) {
            memset(base, 0, properties + sizeof(IndexingHeader) + head);
            butterfly = (Butterfly *)(void *)(base + properties + sizeof(IndexingHeader));
            *Butterfly_indexingHeader(butterfly) = (IndexingHeader){ .publicLength = length, .vectorLength = length };
            if (isSlowPut)
                ((ArrayStorage *)(void *)butterfly)->numValuesInVector = length;
        }
    }
    if (butterfly)
        gcSafeMemcpy(isSlowPut ? ((ArrayStorage *)(void *)butterfly)->vector : butterfly->contiguous, values, length * sizeof *values);
    if (!butterfly) {
        throwOutOfMemoryError(ctx);
        return NULL;
    }
    ClonedArguments *a = Cell_allocate(vm, sizeof *a);
    Cell_initialize(&a->object.cell, structure);
    a->object.butterfly = butterfly;
    a->callee = callee;
    *JSObject_locationForOffset(&a->object, clonedArgumentsLengthPropertyOffset) = JSValue_fromInt32((int32_t)length);
    return JSCell_finishCreation(vm, a);
}

/// What GenericArgumentsImpl asks of the two mapped kinds.
static uint32_t internalLength(const JSObject *o) { return isDirect(o) ? direct(o)->length : scoped(o)->totalLength; }
static JSFunction *calleeOf(const JSObject *o) { return isDirect(o) ? direct(o)->callee : scoped(o)->callee; }
static bool overrodeThings(const JSObject *o) { return isDirect(o) ? direct(o)->mappedArguments != NULL : scoped(o)->overrodeThings; }
static bool isMappedArgument(const JSObject *o, uint32_t i)
{
    if (i >= internalLength(o))
        return false;
    if (isDirect(o))
        return !direct(o)->mappedArguments || !((const bool *)direct(o)->mappedArguments)[i];
    uint32_t named = scoped(o)->table->length;
    return i < named ? scoped(o)->table->arguments[i] != invalidScopeOffset : scoped(o)->storage[i - named] != ValueEmpty;
}
static JSValue getIndexQuickly(const JSObject *o, uint32_t i)
{
    assert(isMappedArgument(o, i));
    if (isDirect(o))
        return direct(o)->storage[i];
    const ScopedArguments *a = scoped(o);
    return i < a->table->length ? *JSLexicalEnvironment_variableAt(a->scope, a->table->arguments[i]) : a->storage[i - a->table->length];
}
static void setIndexQuickly(VM *vm, JSObject *o, uint32_t i, JSValue value)
{
    static const FireDetail write = { "Write to ScopedArgument.", NULL, false, NULL };
    assert(isMappedArgument(o, i));
    if (isDirect(o)) {
        WriteBarrier_setSlot(vm, &direct(o)->storage[i], &o->cell, value);
        return;
    }
    ScopedArguments *a = scoped(o);
    if (i >= a->table->length) {
        WriteBarrier_setSlot(vm, &a->storage[i - a->table->length], &o->cell, value);
        return;
    }
    WriteBarrier_setSlot(vm, JSLexicalEnvironment_variableAt(a->scope, a->table->arguments[i]), &a->scope->scope.object.cell, value);
    if (a->table->watchpointSets[i])
        InlineWatchpointSet_touch(vm, a->table->watchpointSets[i], &write);
}
static bool *newFlags(JSGlobalObject *ctx, VM *vm, uint32_t length)
{
    size_t size = ((size_t)(length ? length : 1) + 7) / 8 * 8;
    bool *flags = auxiliary(vm, size, AllocationFailureMode_ReturnNull);
    if (flags)
        memset(flags, 0, size);
    else
        throwOutOfMemoryError(ctx);
    return flags;
}
/// `length`, `callee` and the iterator become ordinary properties. For ScopedArguments JavaScriptCore writes the number of named parameters into `length`, a wrong answer that a script sees.
static bool overrideThingsIfNecessary(JSGlobalObject *ctx, VM *vm, JSObject *o)
{
    if (overrodeThings(o))
        return true;
    bool *flags = isDirect(o) ? newFlags(ctx, vm, direct(o)->length) : NULL;
    if (isDirect(o) && !flags)
        return false;
    JSObject_putDirect(vm, o, ScopeAtom_length, JSValue_fromInt32((int32_t)internalLength(o)), DontEnum, NULL);
    JSObject_putDirect(vm, o, ScopeAtom_callee, JSValue_fromCell(calleeOf(o)), DontEnum, NULL);
    JSObject_putDirect(vm, o, ScopeAtom_Symbol_iterator, JSValue_fromCell(realmOf(o)->arrayProtoValuesFunction), DontEnum, NULL);
    if (!isDirect(o)) {
        scoped(o)->overrodeThings = true;
        return true;
    }
    direct(o)->mappedArguments = flags;
    Heap_writeBarrierOwner(vm, &o->cell);
    return true;
}
static bool prepareUnmap(JSGlobalObject *ctx, VM *vm, JSObject *o, uint32_t i)
{
    if (isDirect(o))
        return overrideThingsIfNecessary(ctx, vm, o);
    ScopedArguments *a = scoped(o);
    if (i >= a->table->length || !a->table->locked)
        return true;
    ScopedArgumentsTable *table = ScopedArgumentsTable_trySetLength(vm, a->table, a->table->length);
    if (!table) {
        throwOutOfMemoryError(ctx);
        return false;
    }
    a->table = table;
    Heap_writeBarrierOwner(vm, &o->cell);
    return true;
}
static void unmapArgument(JSObject *o, uint32_t i)
{
    if (isDirect(o)) {
        ((bool *)direct(o)->mappedArguments)[i] = true;
        return;
    }
    ScopedArguments *a = scoped(o);
    a->hasUnmappedArgument = true;
    if (i >= a->table->length) {
        a->storage[i - a->table->length] = ValueEmpty;
        return;
    }
    a->table->arguments[i] = invalidScopeOffset;
    a->table->watchpointSets[i] = NULL;
}
static void **descriptorOf(JSObject *o) { return isDirect(o) ? &direct(o)->modifiedArgumentsDescriptor : &scoped(o)->modifiedArgumentsDescriptor; }
/// JavaScriptCore has a byte for the named ones only in ScopedArguments, and forgets the attributes of the others; today's engine does not.
static uint32_t descriptorLength(const JSObject *o) { return internalLength(o); }
static bool isModifiedArgumentDescriptor(JSObject *o, uint32_t i) { return *descriptorOf(o) && i < descriptorLength(o) && ((const bool *)*descriptorOf(o))[i]; }
static bool reserveArgumentDescriptor(JSGlobalObject *ctx, VM *vm, JSObject *o, uint32_t i)
{
    if (i >= descriptorLength(o))
        return true;
    if (!*descriptorOf(o)) {
        bool *flags = newFlags(ctx, vm, descriptorLength(o));
        if (!flags)
            return false;
        *descriptorOf(o) = flags;
        Heap_writeBarrierOwner(vm, &o->cell);
    }
    return true;
}
static void setModifiedArgumentDescriptor(JSObject *o, uint32_t i)
{
    if (i < descriptorLength(o))
        ((bool *)*descriptorOf(o))[i] = true;
}

/// ClonedArguments: `callee` and the iterator.
static bool calleeThrows(const ClonedArguments *a)
{
    const FunctionExecutable *e = (const FunctionExecutable *)JSFunction_executable(a->callee);
    return e->unlinkedExecutable->isStrict || FunctionExecutable_usesNonSimpleParameterList(e);
}
static void materializeSpecialsIfNecessary(VM *vm, ClonedArguments *a)
{
    if (!a->callee)
        return;
    RealmScopeStructures *realm = realmOf(&a->object);
    if (calleeThrows(a))
        JSObject_putDirect(vm, &a->object, ScopeAtom_callee, JSValue_fromCell(realm->throwTypeErrorArgumentsCalleeGetterSetter), DontDelete | DontEnum | Accessor, NULL);
    else
        JSObject_putDirect(vm, &a->object, ScopeAtom_callee, JSValue_fromCell(a->callee), DontEnum, NULL);
    JSObject_putDirect(vm, &a->object, ScopeAtom_Symbol_iterator, JSValue_fromCell(realm->arrayProtoValuesFunction), DontEnum, NULL);
    a->callee = NULL;
}
static bool makeSpecials(JSGlobalObject *ctx, JSObject *o)
{
    if (!isCloned(o))
        return overrideThingsIfNecessary(ctx, VM_ofCell(o), o);
    materializeSpecialsIfNecessary(VM_ofCell(o), cloned(o));
    return true;
}

static int answer(PropertySlot *slot, JSObject *o, uint32_t attributes, JSValue value)
{
    PropertySlot_setSlot(slot, o, attributes, value, invalidOffset);
    PropertySlot_disableCaching(slot);
    return 1;
}
int Arguments_getOwnPropertySlot(JSGlobalObject *ctx, JSObject *o, JSAtom name, PropertySlot *slot)
{
    (void)ctx;
    if (!isSpecialName(name) || (isCloned(o) ? !cloned(o)->callee || name == ScopeAtom_length : overrodeThings(o)))
        return 0;
    if (name == ScopeAtom_Symbol_iterator)
        return answer(slot, o, DontEnum, JSValue_fromCell(realmOf(o)->arrayProtoValuesFunction));
    if (name == ScopeAtom_length)
        return answer(slot, o, DontEnum, JSValue_fromInt32((int32_t)internalLength(o)));
    if (!isCloned(o))
        return answer(slot, o, DontEnum, JSValue_fromCell(calleeOf(o)));
    if (calleeThrows(cloned(o)))
        return answer(slot, o, DontDelete | DontEnum | Accessor, JSValue_fromCell(realmOf(o)->throwTypeErrorArgumentsCalleeGetterSetter));
    return answer(slot, o, DontEnum, JSValue_fromCell(cloned(o)->callee));
}
int Arguments_getOwnPropertySlotByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, PropertySlot *slot)
{
    if (isCloned(o) || !isMappedArgument(o, index))
        return 0;
    uint32_t attributes = 0;
    if (isModifiedArgumentDescriptor(o, index) && JSObject_getOwnPropertySlotByIndexOrdinary(ctx, o, index, slot))
        attributes = slot->attributes;
    return answer(slot, o, attributes, getIndexQuickly(o, index));
}
/// JavaScriptCore makes them only for a change of one of the three, and then a name that a script added sooner stands in front of them. Today's engine has them in front from the birth on.
int Arguments_defineOwnProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name) { return !(isCloned(o) && name == ScopeAtom_length) && !makeSpecials(ctx, o) ? -1 : 0; }
int Arguments_put(JSGlobalObject *ctx, JSObject *o, JSAtom name) { return Arguments_defineOwnProperty(ctx, o, name); }
int Arguments_deleteProperty(JSGlobalObject *ctx, JSObject *o, JSAtom name) { return (void)name, makeSpecials(ctx, o) ? 0 : -1; }
int Arguments_putByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index, JSValue value, JSValue receiver)
{
    (void)ctx;
    if (isCloned(o) || receiver != JSValue_fromCell(o) || !isMappedArgument(o, index))
        return 0;
    setIndexQuickly(VM_ofCell(o), o, index, value);
    return 1;
}
int Arguments_deletePropertyByIndex(JSGlobalObject *ctx, JSObject *o, uint32_t index)
{
    if (isCloned(o))
        return JSObject_deletePropertyByIndexOrdinary(ctx, o, index);
    VM *vm = VM_ofCell(o);
    bool mapped = isMappedArgument(o, index);
    if (!reserveArgumentDescriptor(ctx, vm, o, index) || (mapped && !prepareUnmap(ctx, vm, o, index)))
        return -1;
    if ((isModifiedArgumentDescriptor(o, index) || !mapped) && !JSObject_deletePropertyByIndexOrdinary(ctx, o, index))
        return 0;
    if (mapped)
        unmapArgument(o, index);
    setModifiedArgumentDescriptor(o, index);
    return 1;
}
PropertyRefusal Arguments_defineOwnIndexedProperty(JSGlobalObject *ctx, JSObject *o, uint32_t index, const PropertyDescriptor *descriptor)
{
    if (isCloned(o))
        return JSObject_defineOwnIndexedPropertyOrdinary(ctx, o, index, descriptor);
    VM *vm = VM_ofCell(o);
    bool isMapped = isMappedArgument(o, index), becomesReadOnly = descriptor->present & Descriptor_hasWritable && descriptor->attributes & ReadOnly;
    bool isAccessor = descriptor->present & (Descriptor_hasGet | Descriptor_hasSet);
    bool needsUnmap = isMapped && (isAccessor || becomesReadOnly);
    if (!reserveArgumentDescriptor(ctx, vm, o, index) || (needsUnmap && !prepareUnmap(ctx, vm, o, index)))
        return PropertyRefusal_Threw;
    PropertyDescriptor d = *descriptor;
    if (isMapped && !isModifiedArgumentDescriptor(o, index)) {
        PropertyRefusal materialized = JSObject_putDirectIndex(ctx, o, index, getIndexQuickly(o, index), 0);
        if (materialized != PropertyRefusal_None)
            return materialized;
    } else if (isMapped && becomesReadOnly && !(d.present & Descriptor_hasValue)) {
        d.value = getIndexQuickly(o, index);
        d.present |= Descriptor_hasValue;
    }
    PropertyRefusal refusal = JSObject_defineOwnIndexedPropertyOrdinary(ctx, o, index, &d);
    if (refusal != PropertyRefusal_None)
        return refusal;
    setModifiedArgumentDescriptor(o, index);
    if (!isMapped)
        return PropertyRefusal_None;
    if (!isAccessor && descriptor->present & Descriptor_hasValue)
        setIndexQuickly(vm, o, index, descriptor->value);
    if (needsUnmap)
        unmapArgument(o, index);
    return PropertyRefusal_None;
}
bool Arguments_forEachMappedIndex(JSObject *o, void (*functor)(void *opaque, uint32_t index), void *opaque_)
{
    for (uint32_t i = 0, n = isCloned(o) ? 0 : internalLength(o); i < n; i++) {
        if (isMappedArgument(o, i))
            functor(opaque_, i);
    }
    return true;
}
bool Arguments_materializeSpecialsForNames(JSGlobalObject *ctx, JSObject *o) { return isCloned(o) ? makeSpecials(ctx, o) : true; }
void Arguments_forEachSpecialName(JSObject *o, OwnNameFunctor *functor, void *opaque_)
{
    if (isCloned(o) || overrodeThings(o))
        return;
    functor(opaque_, ScopeAtom_length, DontEnum);
    functor(opaque_, ScopeAtom_callee, DontEnum);
    functor(opaque_, ScopeAtom_Symbol_iterator, DontEnum);
}

bool Arguments_copyToArguments(JSGlobalObject *ctx, JSObject *o, JSValue *firstElementDest, uint32_t offset, uint32_t length)
{
    for (uint32_t i = 0; i < length; i++) {
        uint32_t at = i + offset;
        JSValue value = ValueEmpty;
        if (!isCloned(o))
            value = isMappedArgument(o, at) ? getIndexQuickly(o, at) : ValueEmpty;
        else if ((o->cell.indexingTypeAndMisc & IndexingShapeMask) == ContiguousShape && at < Butterfly_indexingHeader(o->butterfly)->vectorLength)
            value = o->butterfly->contiguous[at];
        if (value == ValueEmpty)
            value = JSObject_getIndex(ctx, o, at);
        if (value == ValueException)
            return false;
        firstElementDest[i] = value;
    }
    return true;
}
int64_t Arguments_lengthIfPlain(const JSObject *o)
{
    if (!isCloned(o))
        return overrodeThings(o) ? -1 : (int64_t)internalLength(o);
    if (Structure_hasAnyOfBitFieldFlags(JSCell_structure(&o->cell), Structure_didTransition))
        return -1;
    JSValue length = *JSObject_locationForOffset((JSObject *)o, clonedArgumentsLengthPropertyOffset);
    if (!JSValue_isInt32(length))
        return -1;
    return JSValue_asInt32(length) < 0 ? 0 : JSValue_asInt32(length);
}
bool Arguments_isIteratorProtocolFastAndNonObservable(JSObject *o)
{
    Structure *s = JSCell_structure(&o->cell);
    if (Structure_hasAnyOfBitFieldFlags(s, Structure_didTransition))
        return false;
    if (!isCloned(o))
        return !overrodeThings(o) && (isDirect(o) || !scoped(o)->hasUnmappedArgument);
    if ((Structure_indexingType(s) & IndexingShapeMask) >= ArrayStorageShape)
        return false;
    JSValue length = *JSObject_locationForOffset(o, clonedArgumentsLengthPropertyOffset);
    return JSValue_isInt32(length) && JSValue_asInt32(length) >= 0;
}
