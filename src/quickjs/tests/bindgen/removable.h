/// The functions of Rust that the C of `removable-schema.ts` calls, and whether its feature is there.

typedef struct Removable {
    int32_t count;
} Removable;

static bool is_feature_removed;
static int alive_removables;

bool Bun__RemovableFeature__isRemoved(uint16_t feature)
{
    return is_feature_removed;
}

LkValue Bun__throwForRemovedFeature(JSContext *realm, uint16_t feature)
{
    JSValue error = JS_NewError(realm);
    stand_in_define_text(realm, error, "code", "ERR_FEATURE_REMOVED");
    JS_Throw(realm, error);
    return LK_EMPTY;
}

const size_t Bun__Bindgen__Removable__structSize = sizeof(Removable);

LkValue Bun__Bindgen__Removable__measure(JSContext *realm, BindgenBytes text, int32_t times)
{
    return rust_number((double)text.length * times);
}

LkValue Bun__Bindgen__RemovableClass__construct(JSContext *realm, LkValue prototype, int32_t start)
{
    alive_removables++;
    LkValue made = Bun__Bindgen__Removable__create(realm, prototype);
    ((Removable *)Bun__Bindgen__Removable__fromJS(made))->count = start;
    return made;
}

void Bun__Bindgen__RemovableClass__finalize(void *payload)
{
    alive_removables--;
}

LkValue Bun__Bindgen__RemovablePrototype__add(JSContext *realm, LkValue self, int32_t amount)
{
    return rust_number(((Removable *)Bun__Bindgen__Removable__fromJS(self))->count += amount);
}

LkValue Bun__Bindgen__RemovablePrototypeGetter__count(JSContext *realm, LkValue self)
{
    return rust_number(((Removable *)Bun__Bindgen__Removable__fromJS(self))->count);
}

bool Bun__Bindgen__RemovablePrototypeSetter__count(JSContext *realm, LkValue self, int32_t value)
{
    ((Removable *)Bun__Bindgen__Removable__fromJS(self))->count = value;
    return true;
}
