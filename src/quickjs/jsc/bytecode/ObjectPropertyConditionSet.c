/// Statements about a name in an object, sets of them along a chain of prototypes, and the watchpoints that keep one true or tell when it ends. After bytecode/PropertyCondition.cpp,
/// ObjectPropertyCondition.cpp, ObjectPropertyConditionSet.cpp, AdaptiveInferredPropertyValueWatchpointBase.cpp, CodeBlockJettisoningWatchpoint.cpp, ChainedWatchpoint.h,
/// dfg/DFGAdaptiveStructureWatchpoint.cpp, dfg/DFGAdaptiveInferredPropertyValueWatchpoint.cpp, runtime/ObjectAdaptiveStructureWatchpoint.h, runtime/ObjectPropertyChangeAdaptiveWatchpoint.h
/// (two-clause BSD).
#include "WatchpointInternals.h"
#include "code_block.h"

enum { AccessorOrCustomAccessorOrValue = Accessor | CustomAccessor | CustomValue, ReadOnlyOrAccessorOrCustomAccessorOrValue = ReadOnly | AccessorOrCustomAccessorOrValue };

static Structure *structureOf(const JSObject *object) { return StructureID_decode(__atomic_load_n(&object->cell.structureID, __ATOMIC_ACQUIRE)); }

static PropertyOffset getOffset(VM *vm, Concurrency where, Structure *s, JSAtom uid, uint32_t *attributes)
{
    switch (where) {
    case Concurrency_MainThread:
        return Structure_get(vm, s, uid, attributes);
    case Concurrency_ConcurrentThread:
        return Structure_getConcurrently(s, uid, attributes);
    }
    abort();
}

/// JSObject::getDirect(cellLocker, concurrency, structure, offset). The object had this structure a moment ago, under its lock if this is not the thread of the runtime.
static JSValue getDirect(const JSObject *object, PropertyOffset offset)
{
    if (offset < firstOutOfLineOffset)
        return __atomic_load_n(&JSObject_inlineStorage((JSObject *)object)[offset], __ATOMIC_ACQUIRE);
    Butterfly *butterfly = __atomic_load_n(&object->butterfly, __ATOMIC_ACQUIRE);
    return __atomic_load_n(Butterfly_propertyStorage(butterfly) - (offset - firstOutOfLineOffset) - 1, __ATOMIC_ACQUIRE);
}

static bool isProxy(const Structure *s) { return Structure_type(s) == GlobalProxyType || Structure_type(s) == ProxyObjectType; }
static bool isTypedArrayType(uint8_t type) { return type >= FirstTypedArrayType && type <= LastTypedArrayTypeExcludingDataView; }
static bool hasIndexedProperties(uint8_t indexingType) { return indexingType & IndexingShapeMask; }
static JSObject *storedPrototypeObject(const Structure *s) { return s->prototype == ValueNull ? NULL : (JSObject *)JSValue_asCell(s->prototype); }

static bool hasNonReifiedStaticProperties(const Structure *s) { return Structure_typeInfo(s).flags & HasStaticPropertyTable && !Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified); }

static bool mayInterceptIndexedAccesses(const Structure *s)
{
    if (Structure_indexingModeIncludingHistory(s) & MayHaveIndexedAccessors)
        return true;
    return s->realm && WatchpointSet_hasBeenInvalidated(&JSGlobalObject_watchpoints(s->realm)->havingABadTimeWatchpointSet);
}

static bool interceptsIndexedAccesses(const Structure *s) { return mayInterceptIndexedAccesses(s) || Structure_typeInfo(s).flags & InterceptsGetOwnPropertySlotByIndexEvenWhenLengthIsNotZero; }

static JSValue prototypeForLookup(const Structure *s, JSGlobalObject *ctx, const JSCell *base)
{
    if (Structure_isObject(s))
        return Structure_storedPrototype(s, (const JSObject *)(const void *)base);
    return JSValue_fromCell(JSGlobalObject_prototypeForPrimitive(ctx, Structure_type(s)));
}

static bool saysItsPrototype(const ObjectPropertyCondition *c, const Structure *s) { return !Structure_hasPolyProto(s) && storedPrototypeObject(s) == c->prototype; }

static bool equivalenceIsStillValid(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *s, JSObject *base)
{
    if (!base)
        return false;
    bool locks = where != Concurrency_MainThread;
    if (locks)
        JSCell_lock(&base->cell);
    bool result = false;
    if (structureOf(base) == s) {
        PropertyOffset offset = getOffset(vm, where, s, c->uid, NULL);
        if (offset != invalidOffset) {
            JSValue value = getDirect(base, offset);
            result = value != ValueEmpty && value == c->requiredValue;
        }
    }
    if (locks)
        JSCell_unlock(&base->cell);
    return result;
}

/// PropertyCondition::isStillValidAssumingImpurePropertyWatchpoint.
static bool conditionIsStillValidAssumingImpure(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *s, JSObject *base)
{
    if (!ObjectPropertyCondition_isSet(c))
        return false;
    PropertyConditionKind kind = (PropertyConditionKind)c->kind;
    if (kind == PropertyCondition_HasPrototype ? !Structure_prototypeQueriesAreCacheable(s) : !Structure_propertyAccessesAreCacheable(s))
        return false;

    uint32_t attributes = 0;
    switch (kind) {
    case PropertyCondition_Presence:
    case PropertyCondition_Replacement: {
        PropertyOffset offset = getOffset(vm, where, s, c->uid, &attributes);
        if (offset == invalidOffset || offset != c->offset || attributes != c->attributes)
            return false;
        if (kind == PropertyCondition_Replacement) {
            const WatchpointSet *set = Structure_propertyReplacementWatchpointSet(s, offset);
            return set && WatchpointSet_hasBeenInvalidated(set);
        }
        return true;
    }
    case PropertyCondition_Absence:
        if (Structure_isDictionary(s) || Structure_hasPolyProto(s) || getOffset(vm, where, s, c->uid, NULL) != invalidOffset)
            return false;
        if (hasNonReifiedStaticProperties(s) && Structure_findPropertyHashEntry(s, c->uid, &attributes))
            return false;
        return saysItsPrototype(c, s);
    case PropertyCondition_AbsenceOfSetEffect:
        if (Structure_isDictionary(s))
            return false;
        if (Structure_typeInfo(s).flags & OverridesPut && JSObject_mightBeSpecialProperty(vm, Structure_type(s), c->uid))
            return false;
        if (getOffset(vm, where, s, c->uid, &attributes) == invalidOffset) {
            attributes = 0;
            if (hasNonReifiedStaticProperties(s) && !Structure_findPropertyHashEntry(s, c->uid, &attributes))
                attributes = 0;
        }
        return !(attributes & ReadOnlyOrAccessorOrCustomAccessorOrValue) && saysItsPrototype(c, s);
    case PropertyCondition_AbsenceOfIndexedProperties:
        return !hasIndexedProperties(Structure_indexingType(s)) && !interceptsIndexedAccesses(s) && saysItsPrototype(c, s);
    case PropertyCondition_HasPrototype:
        return saysItsPrototype(c, s);
    case PropertyCondition_Equivalence:
        return equivalenceIsStillValid(vm, c, where, s, base);
    case PropertyCondition_HasStaticProperty:
        return getOffset(vm, where, s, c->uid, NULL) == invalidOffset && !Structure_hasAnyOfBitFieldFlags(s, Structure_staticPropertiesReified) && Structure_findPropertyHashEntry(s, c->uid, &attributes);
    }
    abort();
}

/// PropertyCondition::isStillValid.
static bool conditionIsStillValid(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *s, JSObject *base)
{
    if (!conditionIsStillValidAssumingImpure(vm, c, where, s, base))
        return false;
    uint32_t flags = Structure_typeInfo(s).flags;
    switch ((PropertyConditionKind)c->kind) {
    case PropertyCondition_Absence:
        return !(flags & (GetOwnPropertySlotIsImpure | GetOwnPropertySlotIsImpureForPropertyAbsence));
    case PropertyCondition_Presence:
    case PropertyCondition_Replacement:
    case PropertyCondition_Equivalence:
    case PropertyCondition_HasStaticProperty:
        return !(flags & GetOwnPropertySlotIsImpure);
    case PropertyCondition_AbsenceOfSetEffect:
    case PropertyCondition_AbsenceOfIndexedProperties:
    case PropertyCondition_HasPrototype:
        return true;
    }
    abort();
}

static bool isWatchableWhenValid(VM *vm, const ObjectPropertyCondition *c, Structure *s, WatchabilityEffort effort, Concurrency where)
{
    if (InlineWatchpointSet_hasBeenInvalidated(&s->transitionWatchpointSet))
        return false;
    switch ((PropertyConditionKind)c->kind) {
    case PropertyCondition_Replacement: {
        PropertyOffset offset = getOffset(vm, where, s, c->uid, NULL);
        RELEASE_ASSERT(offset != invalidOffset);
        if (effort == PropertyCondition_EnsureWatchability) {
            if (!Structure_ensurePropertyReplacementWatchpointSet(vm, s, offset))
                return false;
            Structure_firePropertyReplacementWatchpointSet(vm, s, offset, "Firing replacement to ensure validity");
        }
        const WatchpointSet *set = Structure_propertyReplacementWatchpointSet(s, offset);
        return set && WatchpointSet_hasBeenInvalidated(set);
    }
    case PropertyCondition_Equivalence: {
        PropertyOffset offset = getOffset(vm, where, s, c->uid, NULL);
        RELEASE_ASSERT(offset != invalidOffset);
        const WatchpointSet *set = effort == PropertyCondition_EnsureWatchability ? Structure_ensurePropertyReplacementWatchpointSet(vm, s, offset) : Structure_propertyReplacementWatchpointSet(s, offset);
        return set && WatchpointSet_isStillValid(set);
    }
    case PropertyCondition_Presence:
    case PropertyCondition_Absence:
    case PropertyCondition_AbsenceOfSetEffect:
    case PropertyCondition_AbsenceOfIndexedProperties:
    case PropertyCondition_HasStaticProperty:
    case PropertyCondition_HasPrototype:
        return true;
    }
    abort();
}

static Structure *orItsOwn(const ObjectPropertyCondition *c, Structure *structure) { return structure ? structure : structureOf(c->object); }

bool ObjectPropertyCondition_isStillValidAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure)
{
    return ObjectPropertyCondition_isSet(c) && conditionIsStillValidAssumingImpure(vm, c, where, orItsOwn(c, structure), c->object);
}

bool ObjectPropertyCondition_isStillValid(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure)
{
    return ObjectPropertyCondition_isSet(c) && conditionIsStillValid(vm, c, where, orItsOwn(c, structure), c->object);
}

bool ObjectPropertyCondition_structureEnsuresValidityAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure)
{
    return ObjectPropertyCondition_isSet(c) && conditionIsStillValidAssumingImpure(vm, c, where, orItsOwn(c, structure), NULL);
}

bool ObjectPropertyCondition_structureEnsuresValidity(VM *vm, const ObjectPropertyCondition *c, Concurrency where, Structure *structure)
{
    return ObjectPropertyCondition_isSet(c) && conditionIsStillValid(vm, c, where, orItsOwn(c, structure), NULL);
}

bool ObjectPropertyCondition_validityRequiresImpurePropertyWatchpoint(const ObjectPropertyCondition *c, const Structure *structure)
{
    if (!ObjectPropertyCondition_isSet(c))
        return false;
    const Structure *s = structure ? structure : structureOf(c->object);
    switch ((PropertyConditionKind)c->kind) {
    case PropertyCondition_Presence:
    case PropertyCondition_Replacement:
    case PropertyCondition_Absence:
    case PropertyCondition_Equivalence:
    case PropertyCondition_HasStaticProperty: {
        uint32_t flags = Structure_typeInfo(s).flags;
        uint32_t impurity = GetOwnPropertySlotIsImpure;
        if (c->kind == PropertyCondition_Absence)
            impurity |= GetOwnPropertySlotIsImpureForPropertyAbsence;
        return Structure_propertyAccessesAreCacheable(s) && (flags & NewImpurePropertyFiresWatchpoints) && (flags & impurity);
    }
    case PropertyCondition_AbsenceOfSetEffect:
    case PropertyCondition_AbsenceOfIndexedProperties:
    case PropertyCondition_HasPrototype:
        return false;
    }
    abort();
}

static bool conditionIsWatchable(VM *vm, const ObjectPropertyCondition *c, Structure *structure, WatchabilityEffort effort, Concurrency where, bool assumeImpureWatchpoint)
{
    if (!ObjectPropertyCondition_isSet(c))
        return false;
    Structure *s = orItsOwn(c, structure);
    ObjectPropertyCondition presence;
    const ObjectPropertyCondition *check = c;
    if (c->kind == PropertyCondition_Replacement && effort == PropertyCondition_EnsureWatchability) {
        if (c->attributes & ReadOnly || where != Concurrency_MainThread)
            return false;
        presence = *c;
        presence.kind = PropertyCondition_Presence;
        check = &presence;
    }
    bool valid = assumeImpureWatchpoint ? conditionIsStillValidAssumingImpure(vm, check, where, s, c->object) : conditionIsStillValid(vm, check, where, s, c->object);
    return valid && isWatchableWhenValid(vm, c, s, effort, where);
}

bool ObjectPropertyCondition_isWatchableAssumingImpurePropertyWatchpoint(VM *vm, const ObjectPropertyCondition *c, Structure *structure, WatchabilityEffort effort, Concurrency where)
{
    return conditionIsWatchable(vm, c, structure, effort, where, true);
}

bool ObjectPropertyCondition_isWatchable(VM *vm, const ObjectPropertyCondition *c, Structure *structure, WatchabilityEffort effort, Concurrency where)
{
    return conditionIsWatchable(vm, c, structure, effort, where, false);
}

bool ObjectPropertyCondition_equals(const ObjectPropertyCondition *a, const ObjectPropertyCondition *b)
{
    if (a->object != b->object || a->uid != b->uid || a->kind != b->kind)
        return false;
    switch ((PropertyConditionKind)a->kind) {
    case PropertyCondition_Presence:
    case PropertyCondition_Replacement:
        return a->offset == b->offset && a->attributes == b->attributes;
    case PropertyCondition_Absence:
    case PropertyCondition_AbsenceOfSetEffect:
    case PropertyCondition_AbsenceOfIndexedProperties:
    case PropertyCondition_HasPrototype:
        return a->prototype == b->prototype;
    case PropertyCondition_Equivalence:
        return a->requiredValue == b->requiredValue;
    case PropertyCondition_HasStaticProperty:
        return true;
    }
    abort();
}

/// ObjectPropertyCondition::isCompatibleWith: they say the same, or speak of different names or objects.
bool ObjectPropertyCondition_isCompatibleWith(const ObjectPropertyCondition *a, const ObjectPropertyCondition *b)
{
    if (!ObjectPropertyCondition_isSet(a) || !ObjectPropertyCondition_isSet(b))
        return false;
    return ObjectPropertyCondition_equals(a, b) || a->object != b->object || a->uid != b->uid;
}

static uint32_t hashOf64(uint64_t bits)
{
    bits *= UINT64_C(0x9e3779b97f4a7c15);
    return (uint32_t)(bits >> 32) ^ (uint32_t)bits;
}

uint32_t ObjectPropertyCondition_hash(const ObjectPropertyCondition *c)
{
    uint32_t result = hashOf64((uint64_t)c->uid << 8 | c->kind);
    if (ObjectPropertyCondition_hasPrototype(c))
        result ^= hashOf64((uintptr_t)c->prototype);
    else if (c->kind == PropertyCondition_Equivalence)
        result ^= hashOf64(c->requiredValue);
    else if (c->kind != PropertyCondition_HasStaticProperty)
        result ^= (uint32_t)c->offset ^ c->attributes;
    return hashOf64((uintptr_t)c->object) + result * 3;
}

void ObjectPropertyCondition_forEachDependentCell(const ObjectPropertyCondition *c, void (*functor)(void *opaque_, JSCell *cell), void *opaque_)
{
    if (!ObjectPropertyCondition_isSet(c))
        return;
    functor(opaque_, &c->object->cell);
    if (ObjectPropertyCondition_hasPrototype(c) && c->prototype)
        functor(opaque_, &c->prototype->cell);
    if (c->kind == PropertyCondition_Equivalence && JSValue_isCell(c->requiredValue))
        functor(opaque_, JSValue_asCell(c->requiredValue));
}

static void andIsMarked(void *result, JSCell *cell) { *(bool *)result &= Heap_isMarked(cell); }

bool ObjectPropertyCondition_isStillLive(const ObjectPropertyCondition *c)
{
    bool result = ObjectPropertyCondition_isSet(c);
    ObjectPropertyCondition_forEachDependentCell(c, andIsMarked, &result);
    return result;
}

bool PropertyCondition_isValidValueForAttributes(JSValue value, uint32_t attributes)
{
    if (value == ValueEmpty)
        return false;
    if (JSValue_isCell(value) && JSValue_asCell(value)->type == GetterSetterType)
        return attributes & Accessor;
    if (JSValue_isCell(value) && JSValue_asCell(value)->type == CustomGetterSetterType)
        return attributes & (CustomAccessor | CustomValue);
    return !(attributes & AccessorOrCustomAccessorOrValue);
}

ObjectPropertyCondition ObjectPropertyCondition_attemptToMakeEquivalenceWithoutBarrier(const ObjectPropertyCondition *c)
{
    if (!ObjectPropertyCondition_isSet(c))
        return (ObjectPropertyCondition){ 0 };
    ASSERT(c->kind == PropertyCondition_Presence || c->kind == PropertyCondition_Replacement);
    JSCell_lock(&c->object->cell);
    uint32_t attributes = 0;
    PropertyOffset offset = Structure_getConcurrently(structureOf(c->object), c->uid, &attributes);
    JSValue value = offset != invalidOffset && offset == c->offset && attributes == c->attributes ? getDirect(c->object, offset) : ValueEmpty;
    JSCell_unlock(&c->object->cell);
    if (!PropertyCondition_isValidValueForAttributes(value, c->attributes))
        return (ObjectPropertyCondition){ 0 };
    return (ObjectPropertyCondition){ .object = c->object, .uid = c->uid, .kind = PropertyCondition_Equivalence, .requiredValue = value };
}

ObjectPropertyCondition ObjectPropertyCondition_attemptToMakeReplacementWithoutBarrier(const ObjectPropertyCondition *c)
{
    ObjectPropertyCondition result = *c;
    result.kind = PropertyCondition_Replacement;
    uint32_t attributes = 0;
    if (!ObjectPropertyCondition_isSet(c) || c->kind != PropertyCondition_Presence || Structure_getConcurrently(structureOf(c->object), c->uid, &attributes) != c->offset
        || attributes != c->attributes || attributes & ReadOnly)
        return (ObjectPropertyCondition){ 0 };
    return result;
}

ObjectPropertyConditionSet *ObjectPropertyConditionSet_invalid(void)
{
    static ObjectPropertyConditionSet invalid;
    return &invalid;
}

ObjectPropertyConditionSet *ObjectPropertyConditionSet_create(const ObjectPropertyCondition *conditions, uint32_t size)
{
    if (!size)
        return NULL;
    ObjectPropertyConditionSet *s = fastZeroedMalloc(sizeof *s + size * sizeof *conditions);
    atomic_init(&s->refCount, 1);
    s->size = size;
    memcpy(s->conditions, conditions, size * sizeof *conditions);
    return s;
}

void ObjectPropertyConditionSet_ref(ObjectPropertyConditionSet *s)
{
    if (ObjectPropertyConditionSet_size(s))
        atomic_fetch_add_explicit(&s->refCount, 1, memory_order_relaxed);
}

void ObjectPropertyConditionSet_deref(ObjectPropertyConditionSet *s)
{
    if (ObjectPropertyConditionSet_size(s) && atomic_fetch_sub_explicit(&s->refCount, 1, memory_order_acq_rel) == 1)
        free(s);
}

#define FOR_EACH_CONDITION(s, c) for (const ObjectPropertyCondition *c = (s) ? (s)->conditions : NULL, *c##End = (s) ? (s)->conditions + (s)->size : NULL; c != c##End; c++)

bool ObjectPropertyConditionSet_equals(const ObjectPropertyConditionSet *a, const ObjectPropertyConditionSet *b)
{
    if (!a || !b)
        return a == b;
    if (a->size != b->size)
        return false;
    for (uint32_t i = 0; i < ObjectPropertyConditionSet_size(a); i++) {
        if (!ObjectPropertyCondition_equals(&a->conditions[i], &b->conditions[i]))
            return false;
    }
    return true;
}

uint32_t ObjectPropertyConditionSet_hash(const ObjectPropertyConditionSet *s)
{
    uint32_t result = 0;
    FOR_EACH_CONDITION (s, c)
        result = hashOf64((uint64_t)result << 32 | ObjectPropertyCondition_hash(c));
    return result;
}

const ObjectPropertyCondition *ObjectPropertyConditionSet_forObject(const ObjectPropertyConditionSet *s, const JSObject *object)
{
    FOR_EACH_CONDITION (s, c) {
        if (c->object == object)
            return c;
    }
    return NULL;
}

const ObjectPropertyCondition *ObjectPropertyConditionSet_forConditionKind(const ObjectPropertyConditionSet *s, PropertyConditionKind kind)
{
    FOR_EACH_CONDITION (s, c) {
        if (c->kind == kind)
            return c;
    }
    return NULL;
}

uint32_t ObjectPropertyConditionSet_numberOfConditionsWithKind(const ObjectPropertyConditionSet *s, PropertyConditionKind kind)
{
    uint32_t result = 0;
    FOR_EACH_CONDITION (s, c)
        result += c->kind == kind;
    return result;
}

static const ObjectPropertyCondition *findSlotBase(const ObjectPropertyConditionSet *s, uint32_t *count)
{
    const ObjectPropertyCondition *result = NULL;
    *count = 0;
    FOR_EACH_CONDITION (s, c) {
        if (c->kind == PropertyCondition_Presence || c->kind == PropertyCondition_Replacement || c->kind == PropertyCondition_Equivalence || c->kind == PropertyCondition_HasStaticProperty) {
            result = c;
            ++*count;
        }
    }
    return result;
}

bool ObjectPropertyConditionSet_hasOneSlotBaseCondition(const ObjectPropertyConditionSet *s)
{
    uint32_t count;
    findSlotBase(s, &count);
    return count == 1;
}

const ObjectPropertyCondition *ObjectPropertyConditionSet_slotBaseCondition(const ObjectPropertyConditionSet *s)
{
    uint32_t count;
    const ObjectPropertyCondition *result = findSlotBase(s, &count);
    RELEASE_ASSERT(count == 1);
    return result;
}

/// The conditions of a walk: eight of them on the stack, where the look at the stack sees their cells.
typedef struct Conditions { ObjectPropertyCondition *data, inlineData[8]; uint32_t size, capacity; } Conditions;

static void Conditions_append(Conditions *v, const ObjectPropertyCondition *c)
{
    if (v->size == v->capacity) {
        ObjectPropertyCondition *grown = fastZeroedMalloc(2 * v->capacity * sizeof *grown);
        memcpy(grown, v->data, v->size * sizeof *grown);
        if (v->data != v->inlineData)
            free(v->data);
        v->data = grown;
        v->capacity *= 2;
    }
    v->data[v->size++] = *c;
}

static void Conditions_begin(Conditions *v)
{
    v->data = v->inlineData;
    v->size = 0;
    v->capacity = sizeof v->inlineData / sizeof v->inlineData[0];
}

static ObjectPropertyConditionSet *Conditions_end(Conditions *v, bool isValid)
{
    ObjectPropertyConditionSet *result = isValid ? ObjectPropertyConditionSet_create(v->data, v->size) : ObjectPropertyConditionSet_invalid();
    if (v->data != v->inlineData)
        free(v->data);
    return result;
}

ObjectPropertyConditionSet *ObjectPropertyConditionSet_mergedWith(const ObjectPropertyConditionSet *a, const ObjectPropertyConditionSet *b)
{
    if (!ObjectPropertyConditionSet_isValid(a) || !ObjectPropertyConditionSet_isValid(b))
        return ObjectPropertyConditionSet_invalid();
    Conditions result;
    Conditions_begin(&result);
    enum { localCapacity = 16 };
    const ObjectPropertyCondition *local[localCapacity] = { 0 };
    size_t count = (size_t)ObjectPropertyConditionSet_size(a) + ObjectPropertyConditionSet_size(b);
    size_t capacity = localCapacity;
    while (capacity < count * 2)
        capacity *= 2;
    const ObjectPropertyCondition **index = capacity == localCapacity ? local : fastZeroedMalloc(capacity * sizeof *index);
    const ObjectPropertyConditionSet *inputs[] = { a, b };
    bool valid = true;
    for (unsigned input = 0; valid && input < 2; ++input) {
        FOR_EACH_CONDITION (inputs[input], next) {
            if (!ObjectPropertyCondition_isSet(next)) {
                valid = false;
                break;
            }
            size_t slot = hashOf64((uintptr_t)next->object) ^ hashOf64(next->uid);
            slot &= capacity - 1;
            while (index[slot] && (index[slot]->object != next->object || index[slot]->uid != next->uid))
                slot = (slot + 1) & (capacity - 1);
            if (!index[slot]) {
                index[slot] = next;
                Conditions_append(&result, next);
            } else if (!ObjectPropertyCondition_equals(index[slot], next)) {
                valid = false;
                break;
            }
        }
    }
    if (index != local)
        free(index);
    return Conditions_end(&result, valid);
}

bool ObjectPropertyConditionSet_isStillValid(VM *vm, const ObjectPropertyConditionSet *s)
{
    if (!ObjectPropertyConditionSet_isValid(s))
        return false;
    FOR_EACH_CONDITION (s, c) {
        if (!ObjectPropertyCondition_isStillValid(vm, c, Concurrency_ConcurrentThread, NULL))
            return false;
    }
    return true;
}

bool ObjectPropertyConditionSet_structuresEnsureValidity(VM *vm, const ObjectPropertyConditionSet *s)
{
    if (!ObjectPropertyConditionSet_isValid(s))
        return false;
    FOR_EACH_CONDITION (s, c) {
        if (!ObjectPropertyCondition_structureEnsuresValidity(vm, c, Concurrency_ConcurrentThread, NULL))
            return false;
    }
    return true;
}

bool ObjectPropertyConditionSet_needImpurePropertyWatchpoint(const ObjectPropertyConditionSet *s)
{
    FOR_EACH_CONDITION (s, c) {
        if (ObjectPropertyCondition_validityRequiresImpurePropertyWatchpoint(c, NULL))
            return true;
    }
    return false;
}

void ObjectPropertyConditionSet_forEachDependentCell(const ObjectPropertyConditionSet *s, void (*functor)(void *opaque_, JSCell *cell), void *opaque_)
{
    FOR_EACH_CONDITION (s, c)
        ObjectPropertyCondition_forEachDependentCell(c, functor, opaque_);
}

bool ObjectPropertyConditionSet_areStillLive(const ObjectPropertyConditionSet *s)
{
    bool result = true;
    ObjectPropertyConditionSet_forEachDependentCell(s, andIsMarked, &result);
    return result;
}

/// The condition is made for the structure that is handed in; whether it still holds is asked of the one that the object has then.
static bool generateCondition(VM *vm, JSCell *owner, JSObject *object, Structure *s, JSAtom uid, PropertyConditionKind kind, Concurrency where, ObjectPropertyCondition *result)
{
    ObjectPropertyCondition c = { .object = object, .uid = uid, .kind = kind };
    uint32_t attributes = 0;
    switch (kind) {
    case PropertyCondition_Presence:
    case PropertyCondition_Replacement:
        c.offset = getOffset(vm, where, s, uid, &attributes);
        if (c.offset == invalidOffset || (kind == PropertyCondition_Replacement && attributes & ReadOnly))
            return false;
        c.attributes = (uint8_t)attributes;
        break;
    case PropertyCondition_AbsenceOfIndexedProperties:
        if (hasIndexedProperties(Structure_indexingType(s)) || interceptsIndexedAccesses(s))
            return false;
        [[fallthrough]];
    case PropertyCondition_Absence:
    case PropertyCondition_AbsenceOfSetEffect:
        if (Structure_hasPolyProto(s))
            return false;
        c.prototype = storedPrototypeObject(s);
        break;
    case PropertyCondition_Equivalence: {
        bool locks = where != Concurrency_MainThread;
        if (locks)
            JSCell_lock(&object->cell);
        c.requiredValue = ValueEmpty;
        if (!locks || structureOf(object) == s) {
            PropertyOffset offset = getOffset(vm, where, s, uid, &attributes);
            if (offset != invalidOffset)
                c.requiredValue = getDirect(object, offset);
        }
        if (locks)
            JSCell_unlock(&object->cell);
        if (c.requiredValue == ValueEmpty)
            return false;
        break;
    }
    case PropertyCondition_HasStaticProperty:
        if (!Structure_findPropertyHashEntry(structureOf(object), uid, &attributes))
            return false;
        break;
    case PropertyCondition_HasPrototype:
        abort();
    }
    if (owner) {
        Heap_writeBarrier(vm, owner, JSValue_fromCell(object));
        if (c.prototype)
            Heap_writeBarrier(vm, owner, JSValue_fromCell(c.prototype));
        if (kind == PropertyCondition_Equivalence)
            Heap_writeBarrier(vm, owner, c.requiredValue);
    }
    if (!ObjectPropertyCondition_isStillValidAssumingImpurePropertyWatchpoint(vm, &c, where, NULL))
        return false;
    *result = c;
    return true;
}

typedef struct Walk Walk;
/// False: no set says it.
typedef bool WalkFunctor(Walk *w, JSObject *object, Structure *s);
struct Walk {
    VM *vm;
    JSCell *owner;
    JSGlobalObject *ctx;
    JSObject *prototype;
    JSAtom uid;
    Concurrency where;
    uint32_t attributes;
    /// What is asked of an object on the way, and of `prototype`.
    PropertyConditionKind onTheWay, atTheHolder;
    bool shouldHit, didHit;
    Conditions conditions;
};

static bool appendCondition(Walk *w, JSObject *object, Structure *s, PropertyConditionKind kind)
{
    ObjectPropertyCondition c;
    if (!generateCondition(w->vm, w->owner, object, s, w->uid, kind, w->where, &c))
        return false;
    Conditions_append(&w->conditions, &c);
    return true;
}

static bool appendByPlace(Walk *w, JSObject *object, Structure *s) { return appendCondition(w, object, s, object == w->prototype ? w->atTheHolder : w->onTheWay); }

/// `end`: where the walk stops, NULL for the end of the chain.
static ObjectPropertyConditionSet *generateConditions(Walk *w, Structure *s, JSObject *end, WalkFunctor *functor)
{
    if (w->onTheWay == PropertyCondition_Absence && Structure_getConcurrently(s, w->uid, NULL) != invalidOffset)
        return ObjectPropertyConditionSet_invalid();
    Conditions_begin(&w->conditions);
    for (;;) {
        if (isProxy(s) || Structure_hasPolyProto(s))
            return Conditions_end(&w->conditions, false);
        if (isTypedArrayType(Structure_type(s)) && w->uid && JSAtom_isCanonicalNumericIndexString(w->vm, w->uid))
            return Conditions_end(&w->conditions, !end);
        JSValue value = prototypeForLookup(s, w->ctx, NULL);
        if (value == ValueNull) {
            if (!end)
                break;
            return Conditions_end(&w->conditions, false);
        }
        JSObject *object = (JSObject *)JSValue_asCell(value);
        s = structureOf(object);
        if (Structure_isDictionary(s) || !functor(w, object, s))
            return Conditions_end(&w->conditions, false);
        if (object == end)
            break;
    }
    return Conditions_end(&w->conditions, true);
}

ObjectPropertyConditionSet *generateConditionsForPropertyMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid)
{
    return generateConditions(&(Walk){ .vm = vm, .owner = owner, .ctx = ctx, .uid = uid, .where = Concurrency_MainThread, .onTheWay = PropertyCondition_Absence }, headStructure, NULL, appendByPlace);
}

ObjectPropertyConditionSet *generateConditionsForPropertySetterMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid)
{
    return generateConditions(&(Walk){ .vm = vm, .owner = owner, .ctx = ctx, .uid = uid, .where = Concurrency_MainThread, .onTheWay = PropertyCondition_AbsenceOfSetEffect }, headStructure, NULL,
        appendByPlace);
}

ObjectPropertyConditionSet *generateConditionsForIndexedMiss(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure)
{
    return generateConditions(&(Walk){ .vm = vm, .owner = owner, .ctx = ctx, .where = Concurrency_MainThread, .onTheWay = PropertyCondition_AbsenceOfIndexedProperties }, headStructure, NULL,
        appendByPlace);
}

static ObjectPropertyConditionSet *conditionsForPrototype(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid, PropertyConditionKind atTheHolder,
    Concurrency where)
{
    return generateConditions(&(Walk){ .vm = vm, .owner = owner, .ctx = ctx, .prototype = prototype, .uid = uid, .where = where, .onTheWay = PropertyCondition_Absence, .atTheHolder = atTheHolder },
        headStructure, prototype, appendByPlace);
}

ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHit(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid)
{
    return conditionsForPrototype(vm, owner, ctx, headStructure, prototype, uid, PropertyCondition_Presence, Concurrency_MainThread);
}

ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHitConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid)
{
    return conditionsForPrototype(vm, NULL, ctx, headStructure, prototype, uid, PropertyCondition_Presence, Concurrency_ConcurrentThread);
}

ObjectPropertyConditionSet *generateConditionsForPrototypeEquivalenceConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid)
{
    return conditionsForPrototype(vm, NULL, ctx, headStructure, prototype, uid, PropertyCondition_Equivalence, Concurrency_ConcurrentThread);
}

ObjectPropertyConditionSet *generateConditionsForPropertyMissConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid)
{
    return generateConditions(&(Walk){ .vm = vm, .ctx = ctx, .uid = uid, .where = Concurrency_ConcurrentThread, .onTheWay = PropertyCondition_Absence }, headStructure, NULL, appendByPlace);
}

ObjectPropertyConditionSet *generateConditionsForPropertySetterMissConcurrently(VM *vm, JSGlobalObject *ctx, Structure *headStructure, JSAtom uid)
{
    return generateConditions(&(Walk){ .vm = vm, .ctx = ctx, .uid = uid, .where = Concurrency_ConcurrentThread, .onTheWay = PropertyCondition_AbsenceOfSetEffect }, headStructure, NULL, appendByPlace);
}

static bool appendCustom(Walk *w, JSObject *object, Structure *s)
{
    if (object != w->prototype)
        return appendCondition(w, object, s, PropertyCondition_Absence);
    uint32_t attributes = 0;
    PropertyOffset offset = Structure_get(w->vm, s, w->uid, NULL);
    if (offset != invalidOffset) {
        JSValue value = getDirect(object, offset);
        if (!JSValue_isCell(value) || JSValue_asCell(value)->type != CustomGetterSetterType)
            return false;
        return appendCondition(w, object, s, PropertyCondition_Equivalence);
    }
    if (Structure_findPropertyHashEntry(s, w->uid, &attributes))
        return appendCondition(w, object, s, PropertyCondition_HasStaticProperty);
    ASSERT(w->attributes & DontDelete);
    return w->attributes & DontDelete;
}

ObjectPropertyConditionSet *generateConditionsForPrototypePropertyHitCustom(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, JSAtom uid, uint32_t attributes)
{
    return generateConditions(&(Walk){ .vm = vm, .owner = owner, .ctx = ctx, .prototype = prototype, .uid = uid, .where = Concurrency_MainThread, .onTheWay = PropertyCondition_Absence, .attributes = attributes }, headStructure, prototype,
        appendCustom);
}

static bool appendHasPrototype(Walk *w, JSObject *object, Structure *s)
{
    if (object == w->prototype) {
        w->didHit = w->shouldHit;
        return w->shouldHit;
    }
    if (Structure_hasPolyProto(s))
        return false;
    ObjectPropertyCondition c = { .object = object, .kind = PropertyCondition_HasPrototype, .prototype = storedPrototypeObject(s) };
    if (w->owner) {
        Heap_writeBarrier(w->vm, w->owner, JSValue_fromCell(object));
        if (c.prototype)
            Heap_writeBarrier(w->vm, w->owner, JSValue_fromCell(c.prototype));
    }
    Conditions_append(&w->conditions, &c);
    return true;
}

ObjectPropertyConditionSet *generateConditionsForInstanceOf(VM *vm, JSCell *owner, JSGlobalObject *ctx, Structure *headStructure, JSObject *prototype, bool shouldHit)
{
    Walk w = { .vm = vm, .owner = owner, .ctx = ctx, .prototype = prototype, .where = Concurrency_MainThread, .shouldHit = shouldHit };
    ObjectPropertyConditionSet *result = generateConditions(&w, headStructure, shouldHit ? prototype : NULL, appendHasPrototype);
    if (ObjectPropertyConditionSet_isValid(result) && w.didHit != shouldHit) {
        ObjectPropertyConditionSet_deref(result);
        return ObjectPropertyConditionSet_invalid();
    }
    return result;
}

ObjectPropertyCondition generateConditionForSelfEquivalence(VM *vm, JSCell *owner, JSObject *object, JSAtom uid)
{
    ObjectPropertyCondition result = { 0 };
    generateCondition(vm, owner, object, structureOf(object), uid, PropertyCondition_Equivalence, Concurrency_MainThread, &result);
    return result;
}

static bool prepareChain(VM *vm, JSGlobalObject *ctx, JSCell *current, Structure *s, JSAtom uid, JSObject *target, PrototypeChainCachingStatus *result)
{
    *result = (PrototypeChainCachingStatus){ 0 };
    for (;;) {
        if (Structure_isDictionary(s)) {
            if (!current)
                return false;
            ASSERT(Structure_isObject(s));
            if (!Structure_canFlattenForCaching(s)) {
                if (Structure_isUncacheableDictionary(s) || !Structure_propertyAccessesAreCacheable(s) || isProxy(s) || current != (JSCell *)target)
                    return false;
                return true;
            }
            Structure_flattenDictionaryStructure(vm, s, (JSObject *)(void *)current);
            result->flattenedDictionary = true;
        }
        if (!Structure_propertyAccessesAreCacheable(s) || isProxy(s))
            return false;
        if (current && current == (JSCell *)target)
            return true;
        if (uid && isTypedArrayType(Structure_type(s)) && JSAtom_isCanonicalNumericIndexString(vm, uid))
            return !target;
        if (Structure_hasPolyProto(s)) {
            if (!current)
                return false;
            result->usesPolyProto = true;
        }
        JSValue prototype = prototypeForLookup(s, ctx, current);
        if (prototype == ValueNull)
            break;
        current = JSValue_asCell(prototype);
        s = JSCell_structure(current);
    }
    return !target;
}

bool prepareChainForCaching(VM *vm, JSGlobalObject *ctx, JSCell *base, JSAtom uid, JSObject *target, PrototypeChainCachingStatus *result)
{
    return prepareChain(vm, ctx, base, JSCell_structure(base), uid, target, result);
}

bool prepareChainForCachingWithStructure(VM *vm, JSGlobalObject *ctx, Structure *baseStructure, JSAtom uid, JSObject *target, PrototypeChainCachingStatus *result)
{
    return prepareChain(vm, ctx, NULL, baseStructure, uid, target, result);
}

static bool isWatchableNow(VM *vm, const ObjectPropertyCondition *key) { return ObjectPropertyCondition_isWatchable(vm, key, NULL, PropertyCondition_MakeNoChanges, Concurrency_ConcurrentThread); }
static bool canBeWatched(VM *vm, const ObjectPropertyCondition *key) { return ObjectPropertyCondition_isWatchable(vm, key, NULL, PropertyCondition_EnsureWatchability, Concurrency_MainThread); }

void ObjectPropertyCondition_installTransitionWatchpoint(VM *vm, const ObjectPropertyCondition *key, Watchpoint *w)
{
    RELEASE_ASSERT(isWatchableNow(vm, key));
    InlineWatchpointSet_add(&structureOf(key->object)->transitionWatchpointSet, w);
}

static void checkStructureKey(const ObjectPropertyCondition *key)
{
    RELEASE_ASSERT(ObjectPropertyCondition_watchingRequiresStructureTransitionWatchpoint(key) && !ObjectPropertyCondition_watchingRequiresReplacementWatchpoint(key));
}

void AdaptiveInferredPropertyValueWatchpointBase_initialize(AdaptiveInferredPropertyValueWatchpointBase *w, const ObjectPropertyCondition *key, const AdaptiveInferredPropertyValueWatchpointMethods *methods)
{
    RELEASE_ASSERT(ObjectPropertyCondition_isSet(key) && key->kind == PropertyCondition_Equivalence);
    w->key = *key;
    w->methods = methods;
    Watchpoint_init(&w->structureWatchpoint, Watchpoint_AdaptiveInferredPropertyValueStructure);
    Watchpoint_init(&w->propertyWatchpoint, Watchpoint_AdaptiveInferredPropertyValueProperty);
}

void AdaptiveInferredPropertyValueWatchpointBase_install(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w)
{
    ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->structureWatchpoint);
    Structure *s = structureOf(w->key.object);
    WatchpointSet_add(Structure_propertyReplacementWatchpointSet(s, Structure_get(vm, s, w->key.uid, NULL)), &w->propertyWatchpoint);
}

void AdaptiveInferredPropertyValueWatchpointBase_destroy(AdaptiveInferredPropertyValueWatchpointBase *w)
{
    Watchpoint_destroy(&w->structureWatchpoint);
    Watchpoint_destroy(&w->propertyWatchpoint);
}

static void fireAdaptiveValue(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail)
{
    AdaptiveInferredPropertyValueWatchpointBase_destroy(w);
    if (w->methods->isValid && !w->methods->isValid(w))
        return;
    if (canBeWatched(vm, &w->key))
        AdaptiveInferredPropertyValueWatchpointBase_install(vm, w);
    else
        w->methods->handleFire(vm, w, detail);
}

#define PARENT(w, field) ((AdaptiveInferredPropertyValueWatchpointBase *)(void *)((char *)(w) - offsetof(AdaptiveInferredPropertyValueWatchpointBase, field)))
void AdaptiveInferredPropertyValueStructureWatchpoint_fireInternal(VM *vm, struct AdaptiveInferredPropertyValueStructureWatchpoint *w, const FireDetail *detail)
{
    fireAdaptiveValue(vm, PARENT(w, structureWatchpoint), detail);
}
void AdaptiveInferredPropertyValuePropertyWatchpoint_fireInternal(VM *vm, struct AdaptiveInferredPropertyValuePropertyWatchpoint *w, const FireDetail *detail)
{
    fireAdaptiveValue(vm, PARENT(w, propertyWatchpoint), detail);
}

static void jettison(CodeBlock *codeBlock, const FireDetail *detail)
{
    if (detail->isSingletonInvalidation)
        CodeBlock_jettison(codeBlock, JettisonDueToSingletonInvalidation, DontCountReoptimization, detail);
    else
        CodeBlock_jettison(codeBlock, JettisonDueToUnprofiledWatchpoint, CountReoptimization, detail);
}

static void jettisonAfterAdaptation(CodeBlock *codeBlock, const ObjectPropertyCondition *key, const FireDetail *cause)
{
    jettison(codeBlock, &(FireDetail){ .what = "Adaptation failed", .about = key, .cause = cause });
}

void CodeBlockJettisoningWatchpoint_initialize(CodeBlockJettisoningWatchpoint *w, CodeBlock *codeBlock)
{
    Watchpoint_init(&w->base, Watchpoint_CodeBlockJettisoning);
    w->codeBlock = codeBlock;
}

void CodeBlockJettisoningWatchpoint_fireInternal(VM *vm, CodeBlockJettisoningWatchpoint *w, const FireDetail *detail)
{
    (void)vm;
    if (!HeapCell_isPendingDestruction(w->codeBlock))
        jettison(w->codeBlock, detail);
}

void AdaptiveStructureWatchpoint_initialize(AdaptiveStructureWatchpoint *w, const ObjectPropertyCondition *key, CodeBlock *codeBlock)
{
    checkStructureKey(key);
    Watchpoint_init(&w->base, Watchpoint_AdaptiveStructure);
    w->codeBlock = codeBlock;
    w->key = *key;
}

void AdaptiveStructureWatchpoint_install(VM *vm, AdaptiveStructureWatchpoint *w) { ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base); }

void AdaptiveStructureWatchpoint_fireInternal(VM *vm, AdaptiveStructureWatchpoint *w, const FireDetail *detail)
{
    if (HeapCell_isPendingDestruction(w->codeBlock))
        return;
    if (canBeWatched(vm, &w->key))
        AdaptiveStructureWatchpoint_install(vm, w);
    else
        jettisonAfterAdaptation(w->codeBlock, &w->key, detail);
}

static bool codeBlockIsValid(const AdaptiveInferredPropertyValueWatchpointBase *w) { return !HeapCell_isPendingDestruction(((const AdaptiveInferredPropertyValueWatchpoint *)w)->codeBlock); }
static void jettisonForValue(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail)
{
    (void)vm;
    jettisonAfterAdaptation(((AdaptiveInferredPropertyValueWatchpoint *)w)->codeBlock, &w->key, detail);
}

void AdaptiveInferredPropertyValueWatchpoint_initialize(AdaptiveInferredPropertyValueWatchpoint *w, const ObjectPropertyCondition *key, CodeBlock *codeBlock)
{
    static const AdaptiveInferredPropertyValueWatchpointMethods methods = { jettisonForValue, codeBlockIsValid };
    AdaptiveInferredPropertyValueWatchpointBase_initialize(&w->base, key, &methods);
    w->codeBlock = codeBlock;
}

void ObjectAdaptiveStructureWatchpoint_initialize(ObjectAdaptiveStructureWatchpoint *w, JSCell *owner, const ObjectPropertyCondition *key, WatchpointSet *set)
{
    checkStructureKey(key);
    RELEASE_ASSERT(WatchpointSet_state(set) == IsWatched);
    Watchpoint_init(&w->base, Watchpoint_ObjectAdaptiveStructure);
    w->owner = owner;
    w->key = *key;
    w->watchpointSet = set;
}

void ObjectAdaptiveStructureWatchpoint_install(VM *vm, ObjectAdaptiveStructureWatchpoint *w) { ObjectPropertyCondition_installTransitionWatchpoint(vm, &w->key, &w->base); }

void ObjectAdaptiveStructureWatchpoint_fireInternal(VM *vm, ObjectAdaptiveStructureWatchpoint *w, const FireDetail *detail)
{
    if (HeapCell_isPendingDestruction(w->owner))
        return;
    if (canBeWatched(vm, &w->key))
        ObjectAdaptiveStructureWatchpoint_install(vm, w);
    else
        WatchpointSet_fireAll(vm, w->watchpointSet, &(FireDetail){ .what = "Object Property is added.", .about = &w->key, .cause = detail });
}

static bool ownerIsValid(const AdaptiveInferredPropertyValueWatchpointBase *w) { return !HeapCell_isPendingDestruction(((const ObjectPropertyChangeAdaptiveWatchpoint *)w)->owner); }
static void fireForValue(VM *vm, AdaptiveInferredPropertyValueWatchpointBase *w, const FireDetail *detail)
{
    WatchpointSet_fireAll(vm, ((ObjectPropertyChangeAdaptiveWatchpoint *)w)->watchpointSet, &(FireDetail){ .what = "Object Property is changed.", .about = &w->key, .cause = detail });
}

void ObjectPropertyChangeAdaptiveWatchpoint_initialize(ObjectPropertyChangeAdaptiveWatchpoint *w, JSCell *owner, const ObjectPropertyCondition *key, WatchpointSet *set)
{
    static const AdaptiveInferredPropertyValueWatchpointMethods methods = { fireForValue, ownerIsValid };
    RELEASE_ASSERT(WatchpointSet_state(set) == IsWatched);
    AdaptiveInferredPropertyValueWatchpointBase_initialize(&w->base, key, &methods);
    w->owner = owner;
    w->watchpointSet = set;
}

void ChainedWatchpoint_initialize(ChainedWatchpoint *w, JSCell *owner, WatchpointSet *set)
{
    RELEASE_ASSERT(WatchpointSet_state(set) == IsWatched);
    Watchpoint_init(&w->base, Watchpoint_Chained);
    w->owner = owner;
    w->watchpointSet = set;
}

void ChainedWatchpoint_fireInternal(VM *vm, ChainedWatchpoint *w, const FireDetail *detail)
{
    if (!HeapCell_isPendingDestruction(w->owner))
        WatchpointSet_fireAll(vm, w->watchpointSet, &(FireDetail){ .what = "chained watchpoint is fired.", .cause = detail });
}
