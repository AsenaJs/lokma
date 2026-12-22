/// The C of `src/jsc/bindings/BindgenTest.cpp`.

LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__runInCpp(JSContext *realm, LkValue self, LkValue n, bool fail)
{
    if (fail && Bun__Bindgen__TestMemberFunctionsMemberFunction__failInRust(realm, self) == LK_EMPTY)
        return LK_EMPTY;
    LkValue twice = bindgen_TestMemberFunctions_twice(realm, self, n);
    if (twice == LK_EMPTY)
        return LK_EMPTY;
    static const uint8_t bytes[] = { 1, 2, 3 };
    uint32_t sum = Bun__Bindgen__TestMemberFunctionsMemberFunction__sum(realm, self, (BindgenBytes){ bytes, 3 });
    uint32_t nothing = Bun__Bindgen__TestMemberFunctionsMemberFunction__sum(realm, self, (BindgenBytes){ 0 });
    uint32_t calls = Bun__Bindgen__TestMemberFunctionsMemberFunction__callCount(realm, self);
    return rust_array((const LkValue[]){ twice, rust_number(sum), rust_number(nothing), rust_number(calls) }, 4);
}

void Bun__Bindgen__TestMemberFunctionsMemberFunction__setNoteInCpp(LkValue self, LkValue value)
{
    bindgen_set_field(self, FIELD(TestMemberFunctions, 0), value);
}

LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__noteInCpp(LkValue self)
{
    return bindgen_field(self, FIELD(TestMemberFunctions, 0));
}

bool Bun__Bindgen__TestMemberFunctionsMemberFunction__failInCpp(JSContext *realm, LkValue self)
{
    JS_ThrowTypeError(realm, "thrown in C++");
    return false;
}

LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__promiseInCpp(JSContext *realm, LkValue self)
{
    uint32_t field = FIELD(TestMemberFunctions, 1);
    if (bindgen_field(self, field) == LK_EMPTY)
        bindgen_set_field(self, field, js("new Promise(() => {})"));
    return bindgen_field(self, field);
}

LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__measureInCpp(JSContext *realm, LkValue self, LkValue text)
{
    uint32_t length = Bun__Bindgen__TestMemberFunctionsMemberFunction__lengthOf(realm, text);
    LkValue itself = Bun__Bindgen__TestMemberFunctionsMemberFunction__self(realm, self);
    uint32_t calls = Bun__Bindgen__TestMemberFunctionsMemberFunction__calls(realm, self);
    return rust_array((const LkValue[]){ rust_number(length), itself, rust_number(calls) }, 3);
}

static const void *shared_native;

const void *Bun__Bindgen__TestNativeNative__shared(void)
{
    return shared_native;
}

void Bun__Bindgen__TestNativeNative__releaseShared(void)
{
    const void *released = shared_native;
    shared_native = NULL;
    Bun__Bindgen__TestNativeNative__deref(released);
}

typedef struct NativeTask {
    const void *captured;
    uint32_t *calls;
} NativeTask;

void Bun__Bindgen__TestNativeNative__discard(void *task)
{
    Bun__Bindgen__TestNativeNative__deref(((NativeTask *)task)->captured);
    free(task);
}

void Bun__Bindgen__TestNativeNative__run(JSContext *realm, void *opaque)
{
    NativeTask *task = opaque;
    *task->calls += Bun__Bindgen__TestNativeNative__length(task->captured);
    Bun__Bindgen__TestNativeNative__discard(task);
}

static const void *native_of(const char *text)
{
    size_t length = strlen(text);
    if (!length)
        return Bun__Bindgen__TestNativeNative__tryCreate(&(BunString){ LK_BUN_STRING_EMPTY });
    BunString string = { LK_BUN_STRING_STATIC, .impl.encoded = { (const uint8_t *)text, length } };
    return Bun__Bindgen__TestNativeNative__create(&string);
}

static NativeTask *native_task(const char *text, uint32_t *calls)
{
    NativeTask *task = malloc(sizeof(*task));
    *task = (NativeTask){ native_of(text), calls };
    return task;
}

LkValue Bun__Bindgen__TestNativeNative__exercise(JSContext *realm, LkValue value, const uint8_t *bytes, size_t length)
{
    if (value == LK_EMPTY)
        return LK_EMPTY;
    LkValue results[13];
    size_t count = 0;
    const void *first = native_of("four");
    const void *other = native_of("four");
    Bun__Bindgen__TestNativeNative__weakRef(first);
    results[count++] = rust_number(Bun__Bindgen__TestNativeNative__length(first));
    results[count++] = lk_bool(Bun__Bindgen__TestNativeNative__isSame(first, first));
    results[count++] = lk_bool(Bun__Bindgen__TestNativeNative__isSame(first, other));
    Bun__Bindgen__TestNativeNative__deref(other);
    results[count++] = lk_bool(Bun__Bindgen__TestNativeNative__isAlive(first));
    Bun__Bindgen__TestNativeNative__deref(first);
    results[count++] = lk_bool(!Bun__Bindgen__TestNativeNative__isAlive(first));
    Bun__Bindgen__TestNativeNative__weakDeref(first);
    const void *single = native_of("a");
    results[count++] = lk_bool(!native_of("") && single);
    Bun__Bindgen__TestNativeNative__deref(single);
    shared_native = native_of("shared");
    results[count++] = rust_number(Bun__Bindgen__TestNativeNative__outliveHolder(realm, shared_native));
    results[count++] = rust_number(Bun__Bindgen__TestNativeNative__liveCount());
    results[count++] = lk_bool(Bun__Bindgen__TestNativeNative__isObject(realm, value));
    results[count++] = lk_bool(Bun__Bindgen__TestNativeNative__realm(realm) == realm);
    uint32_t calls = 0;
    Bun__Bindgen__TestNativeNative__run(realm, native_task("ran", &calls));
    Bun__Bindgen__TestNativeNative__discard(native_task("did not", &calls));
    results[count++] = rust_number(calls);
    results[count++] = rust_number(Bun__Bindgen__TestNativeNative__liveCount());
    results[count++] = rust_number(length * bytes[length - 1]);
    return rust_array(results, count);
}
