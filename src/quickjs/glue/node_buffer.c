#include "../bindgen.h"
#include "../builtins.h"

#define NODE_BUFFER_PROTOTYPE_METHODS(X) \
    X(asciiSlice)                        \
    X(asciiWrite)                        \
    X(base64Slice)                       \
    X(base64Write)                       \
    X(base64urlSlice)                    \
    X(base64urlWrite)                    \
    X(compare)                           \
    X(copy)                              \
    X(equals)                            \
    X(fill)                              \
    X(hexSlice)                          \
    X(hexWrite)                          \
    X(includes)                          \
    X(indexOf)                           \
    X(inspect)                           \
    X(lastIndexOf)                       \
    X(latin1Slice)                       \
    X(latin1Write)                       \
    X(readBigInt64BE)                    \
    X(readBigInt64LE)                    \
    X(readBigUInt64BE)                   \
    X(readBigUInt64LE)                   \
    X(readDoubleBE)                      \
    X(readDoubleLE)                      \
    X(readFloatBE)                       \
    X(readFloatLE)                       \
    X(readInt16BE)                       \
    X(readInt16LE)                       \
    X(readInt32BE)                       \
    X(readInt32LE)                       \
    X(readInt8)                          \
    X(readIntBE)                         \
    X(readIntLE)                         \
    X(readUInt16BE)                      \
    X(readUInt16LE)                      \
    X(readUInt32BE)                      \
    X(readUInt32LE)                      \
    X(readUInt8)                         \
    X(readUIntBE)                        \
    X(readUIntLE)                        \
    X(slice)                             \
    X(swap16)                            \
    X(swap32)                            \
    X(swap64)                            \
    X(toString)                          \
    X(utf16leSlice)                      \
    X(utf16leWrite)                      \
    X(utf8Slice)                         \
    X(utf8Write)                         \
    X(write)                             \
    X(writeBigInt64BE)                   \
    X(writeBigInt64LE)                   \
    X(writeBigUInt64BE)                  \
    X(writeBigUInt64LE)                  \
    X(writeDoubleBE)                     \
    X(writeDoubleLE)                     \
    X(writeFloatBE)                      \
    X(writeFloatLE)                      \
    X(writeInt16BE)                      \
    X(writeInt16LE)                      \
    X(writeInt32BE)                      \
    X(writeInt32LE)                      \
    X(writeInt8)                         \
    X(writeIntBE)                        \
    X(writeIntLE)                        \
    X(writeUInt16BE)                     \
    X(writeUInt16LE)                     \
    X(writeUInt32BE)                     \
    X(writeUInt32LE)                     \
    X(writeUInt8)                        \
    X(writeUIntBE)                       \
    X(writeUIntLE)

#define X(name) LkHostFunction jsBufferPrototypeFunction_##name;
NODE_BUFFER_PROTOTYPE_METHODS(X)
#undef X

LkHostFunction jsBufferConstructorFunction_alloc;
LkHostFunction jsBufferConstructorFunction_allocUnsafe;
LkHostFunction jsBufferConstructorFunction_allocUnsafeSlow;
LkHostFunction jsBufferConstructorFunction_byteLength;
LkHostFunction jsBufferConstructorFunction_compare;
LkHostFunction jsBufferConstructorFunction_concat;
LkHostFunction jsBufferConstructorFunction_copyBytesFrom;
LkHostFunction jsBufferConstructorFunction_isEncoding;
LkHostFunction constructJSBuffer;
LkHostFunction callJSBuffer;

LkValue BINDGEN_HOST_CALL js2native_bindgen_StringDecoder_StringDecoder(JSContext *ctx);
LkValue Bun__makeArrayBufferWithBytesNoCopy(JSContext *ctx, const void *bytes, size_t length,
    void (*release)(void *bytes, void *context), void *context);

struct BufferNative;
LkValue JSC__ArrayBuffer__toJS(struct BufferNative *native, JSContext *ctx);

LkValue JSBuffer__prototype(JSContext *ctx);
LkValue lk_node_buffer_constructor(JSContext *ctx);
void lk_node_buffer_set_inspect_max_bytes(JSContext *ctx, double max);
LkValue getBufferConstructor(JSContext *ctx);
LkValue lk_native_module_NodeStringDecoder(JSContext *ctx);

typedef enum NodeBufferBuilding {
    NODE_BUFFER_MISSING,
    NODE_BUFFER_STARTED,
    NODE_BUFFER_MADE,
} NodeBufferBuilding;

typedef struct NodeBufferRealm {
    bool initialized;
    NodeBufferBuilding buffer;
    JSValue prototype;
    JSValue constructor;
    double inspect_max_bytes;
} NodeBufferRealm;

typedef struct NodeBufferRuntime {
    JSClassID prototype_class;
} NodeBufferRuntime;

static void node_buffer_realm_mark(JSRuntime *rt, void *opaque, JS_MarkFunc *mark)
{
    NodeBufferRealm *realm = opaque;
    if (!realm->initialized)
        return;
    JS_MarkValue(rt, realm->prototype, mark);
    JS_MarkValue(rt, realm->constructor, mark);
}

static void node_buffer_realm_release(JSRuntime *rt, void *opaque)
{
    NodeBufferRealm *realm = opaque;
    if (!realm->initialized)
        return;
    realm->initialized = false;
    JS_FreeValueRT(rt, realm->prototype);
    JS_FreeValueRT(rt, realm->constructor);
}

static const LkStateOps node_buffer_realm_ops = {
    .size = sizeof(NodeBufferRealm),
    .mark = node_buffer_realm_mark,
    .release = node_buffer_realm_release,
};

static const LkStateOps node_buffer_runtime_ops = {
    .size = sizeof(NodeBufferRuntime),
};

static NodeBufferRealm *node_buffer_realm(JSContext *ctx)
{
    NodeBufferRealm *realm = lk_state(ctx, LK_UNIT_NODE_BUFFER, &node_buffer_realm_ops);
    if (!realm->initialized) {
        *realm = (NodeBufferRealm){
            .initialized = true,
            .prototype = JS_UNDEFINED,
            .constructor = JS_UNDEFINED,
            .inspect_max_bytes = 50,
        };
    }
    return realm;
}

static NodeBufferRuntime *node_buffer_runtime(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_NODE_BUFFER, &node_buffer_runtime_ops);
}

static bool node_buffer_define(JSContext *ctx, JSValueConst object, const char *name, JSValue value, int flags)
{
    if (JS_IsException(value))
        return false;
    return JS_DefinePropertyValueStr(ctx, object, name, value, flags | JS_PROP_THROW) >= 0;
}

static bool node_buffer_define_symbol(JSContext *ctx, JSValueConst object, const char *description, JSValue value, int flags)
{
    JSValue symbol = JS_NewSymbol(ctx, description, true);
    JSAtom atom = JS_IsException(symbol) ? JS_ATOM_NULL : JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, value);
        return false;
    }
    bool defined = JS_DefinePropertyValue(ctx, object, atom, value, flags | JS_PROP_THROW) >= 0;
    JS_FreeAtom(ctx, atom);
    return defined;
}

static bool node_buffer_define_getter(JSContext *ctx, JSValueConst object, const char *name, JSValue getter, int flags)
{
    if (JS_IsException(getter))
        return false;
    JSAtom atom = JS_NewAtom(ctx, name);
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, getter);
        return false;
    }
    bool defined = JS_DefinePropertyGetSet(ctx, object, atom, getter, JS_UNDEFINED, flags | JS_PROP_THROW) >= 0;
    JS_FreeAtom(ctx, atom);
    return defined;
}

static bool node_buffer_define_tag(JSContext *ctx, JSValueConst object, const char *tag)
{
    JSValue value = JS_NewString(ctx, tag);
    return !JS_IsException(value)
        && JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, value, JS_PROP_CONFIGURABLE | JS_PROP_THROW) >= 0;
}

static JSValue node_buffer_builtin(JSContext *ctx, const char *name)
{
    LkValue function = lk_builtin_function(ctx, name);
    return function == LK_EMPTY ? JS_EXCEPTION : lk_dup(function);
}

typedef enum NodeBufferMemberKind {
    NODE_BUFFER_METHOD,
    NODE_BUFFER_BUILTIN,
    NODE_BUFFER_GETTER,
    NODE_BUFFER_CONSTRUCTABLE,
} NodeBufferMemberKind;

typedef struct NodeBufferMember {
    const char *name;
    int length;
    LkHostFunction *function;
    NodeBufferMemberKind kind;
} NodeBufferMember;

#define METHOD(name, length, target) { #name, length, jsBufferPrototypeFunction_##target, NODE_BUFFER_METHOD }

static const NodeBufferMember node_buffer_prototype_members[] = {
    METHOD(asciiSlice, 2, asciiSlice),
    METHOD(asciiWrite, 3, asciiWrite),
    METHOD(base64Slice, 2, base64Slice),
    METHOD(base64Write, 3, base64Write),
    METHOD(base64urlSlice, 2, base64urlSlice),
    METHOD(base64urlWrite, 3, base64urlWrite),
    METHOD(compare, 5, compare),
    METHOD(copy, 4, copy),
    METHOD(equals, 1, equals),
    METHOD(fill, 4, fill),
    METHOD(hexSlice, 2, hexSlice),
    METHOD(hexWrite, 3, hexWrite),
    METHOD(includes, 3, includes),
    METHOD(indexOf, 3, indexOf),
    METHOD(inspect, 2, inspect),
    METHOD(lastIndexOf, 3, lastIndexOf),
    METHOD(latin1Slice, 2, latin1Slice),
    METHOD(latin1Write, 3, latin1Write),
    { "offset", 0, NULL, NODE_BUFFER_GETTER },
    { "parent", 0, NULL, NODE_BUFFER_GETTER },
    METHOD(readBigInt64, 1, readBigInt64LE),
    METHOD(readBigInt64BE, 1, readBigInt64BE),
    METHOD(readBigInt64LE, 1, readBigInt64LE),
    METHOD(readBigUInt64, 1, readBigUInt64LE),
    METHOD(readBigUInt64BE, 1, readBigUInt64BE),
    METHOD(readBigUInt64LE, 1, readBigUInt64LE),
    METHOD(readDouble, 1, readDoubleLE),
    METHOD(readDoubleBE, 1, readDoubleBE),
    METHOD(readDoubleLE, 1, readDoubleLE),
    METHOD(readFloat, 1, readFloatLE),
    METHOD(readFloatBE, 1, readFloatBE),
    METHOD(readFloatLE, 1, readFloatLE),
    METHOD(readInt16, 1, readInt16LE),
    METHOD(readInt16BE, 1, readInt16BE),
    METHOD(readInt16LE, 1, readInt16LE),
    METHOD(readInt32, 1, readInt32LE),
    METHOD(readInt32BE, 1, readInt32BE),
    METHOD(readInt32LE, 1, readInt32LE),
    METHOD(readInt8, 1, readInt8),
    METHOD(readIntBE, 2, readIntBE),
    METHOD(readIntLE, 2, readIntLE),
    METHOD(readUInt16BE, 1, readUInt16BE),
    METHOD(readUInt16LE, 1, readUInt16LE),
    METHOD(readUInt32BE, 1, readUInt32BE),
    METHOD(readUInt32LE, 1, readUInt32LE),
    METHOD(readUInt8, 1, readUInt8),
    METHOD(readUIntBE, 2, readUIntBE),
    METHOD(readUIntLE, 2, readUIntLE),
    METHOD(slice, 2, slice),
    METHOD(subarray, 2, slice),
    METHOD(swap16, 0, swap16),
    METHOD(swap32, 0, swap32),
    METHOD(swap64, 0, swap64),
    { "toJSON", 1, NULL, NODE_BUFFER_BUILTIN },
    METHOD(toLocaleString, 4, toString),
    METHOD(toString, 4, toString),
    METHOD(ucs2Slice, 2, utf16leSlice),
    METHOD(ucs2Write, 3, utf16leWrite),
    METHOD(utf16leSlice, 2, utf16leSlice),
    METHOD(utf16leWrite, 3, utf16leWrite),
    METHOD(utf8Slice, 2, utf8Slice),
    METHOD(utf8Write, 3, utf8Write),
    METHOD(write, 4, write),
    METHOD(writeBigInt64BE, 3, writeBigInt64BE),
    METHOD(writeBigInt64LE, 3, writeBigInt64LE),
    METHOD(writeBigUInt64BE, 3, writeBigUInt64BE),
    METHOD(writeBigUInt64LE, 3, writeBigUInt64LE),
    METHOD(writeDouble, 2, writeDoubleLE),
    METHOD(writeDoubleBE, 2, writeDoubleBE),
    METHOD(writeDoubleLE, 2, writeDoubleLE),
    METHOD(writeFloat, 2, writeFloatLE),
    METHOD(writeFloatBE, 2, writeFloatBE),
    METHOD(writeFloatLE, 2, writeFloatLE),
    METHOD(writeInt16BE, 2, writeInt16BE),
    METHOD(writeInt16LE, 2, writeInt16LE),
    METHOD(writeInt32BE, 2, writeInt32BE),
    METHOD(writeInt32LE, 2, writeInt32LE),
    METHOD(writeInt8, 2, writeInt8),
    METHOD(writeIntBE, 3, writeIntBE),
    METHOD(writeIntLE, 3, writeIntLE),
    METHOD(writeUInt16, 2, writeUInt16LE),
    METHOD(writeUInt16BE, 2, writeUInt16BE),
    METHOD(writeUInt16LE, 2, writeUInt16LE),
    METHOD(writeUInt32, 2, writeUInt32LE),
    METHOD(writeUInt32BE, 2, writeUInt32BE),
    METHOD(writeUInt32LE, 2, writeUInt32LE),
    METHOD(writeUInt8, 2, writeUInt8),
    METHOD(writeUIntBE, 3, writeUIntBE),
    METHOD(writeUIntLE, 3, writeUIntLE),
};

#undef METHOD

static const char *const node_buffer_aliases[][2] = {
    { "toLocaleString", "toString" },
    { "readUintBE", "readUIntBE" },
    { "readUintLE", "readUIntLE" },
    { "readUint8", "readUInt8" },
    { "readUint16BE", "readUInt16BE" },
    { "readUint16LE", "readUInt16LE" },
    { "readUint32BE", "readUInt32BE" },
    { "readUint32LE", "readUInt32LE" },
    { "readBigUint64BE", "readBigUInt64BE" },
    { "readBigUint64LE", "readBigUInt64LE" },
    { "writeUintBE", "writeUIntBE" },
    { "writeUintLE", "writeUIntLE" },
    { "writeUint8", "writeUInt8" },
    { "writeUint16", "writeUInt16" },
    { "writeUint16BE", "writeUInt16BE" },
    { "writeUint16LE", "writeUInt16LE" },
    { "writeUint32", "writeUInt32" },
    { "writeUint32BE", "writeUInt32BE" },
    { "writeUint32LE", "writeUInt32LE" },
    { "writeBigUint64BE", "writeBigUInt64BE" },
    { "writeBigUint64LE", "writeBigUInt64LE" },
};

static const NodeBufferMember node_buffer_constructor_members[] = {
    { "alloc", 1, jsBufferConstructorFunction_alloc, NODE_BUFFER_CONSTRUCTABLE },
    { "allocUnsafe", 1, jsBufferConstructorFunction_allocUnsafe, NODE_BUFFER_CONSTRUCTABLE },
    { "allocUnsafeSlow", 1, jsBufferConstructorFunction_allocUnsafeSlow, NODE_BUFFER_CONSTRUCTABLE },
    { "byteLength", 2, jsBufferConstructorFunction_byteLength, NODE_BUFFER_METHOD },
    { "compare", 2, jsBufferConstructorFunction_compare, NODE_BUFFER_METHOD },
    { "concat", 2, jsBufferConstructorFunction_concat, NODE_BUFFER_METHOD },
    { "copyBytesFrom", 1, jsBufferConstructorFunction_copyBytesFrom, NODE_BUFFER_METHOD },
    { "from", 1, NULL, NODE_BUFFER_BUILTIN },
    { "isBuffer", 1, NULL, NODE_BUFFER_BUILTIN },
    { "isEncoding", 1, jsBufferConstructorFunction_isEncoding, NODE_BUFFER_METHOD },
};

static bool node_buffer_install(JSContext *ctx, JSValueConst object, const NodeBufferMember *members, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const NodeBufferMember *member = &members[i];
        if (member->kind == NODE_BUFFER_GETTER) {
            if (!node_buffer_define_getter(ctx, object, member->name, node_buffer_builtin(ctx, member->name), JS_PROP_CONFIGURABLE))
                return false;
            continue;
        }
        JSValue function = member->kind == NODE_BUFFER_BUILTIN
            ? node_buffer_builtin(ctx, member->name)
            : lk_new_host_function(ctx, member->name, member->length, member->function, member->kind == NODE_BUFFER_CONSTRUCTABLE);
        if (member->kind == NODE_BUFFER_BUILTIN && !JS_IsException(function)
            && JS_DefinePropertyValue(ctx, function, JS_ATOM_name, js_empty_string(JS_GetRuntime(ctx)), JS_PROP_CONFIGURABLE) < 0) {
            JS_FreeValue(ctx, function);
            return false;
        }
        if (!node_buffer_define(ctx, object, member->name, function, JS_PROP_C_W_E))
            return false;
    }
    return true;
}

static LkValue node_buffer_call_constructor(JSContext *ctx, LkCallFrame *frame)
{
    return frame->new_target == LK_UNDEFINED ? callJSBuffer(ctx, frame) : constructJSBuffer(ctx, frame);
}

static bool node_buffer_build(JSContext *ctx, NodeBufferRealm *realm)
{
    NodeBufferRuntime *state = node_buffer_runtime(ctx->rt);
    if (!state->prototype_class) {
        JSClassDef definition = { .class_name = "Object" };
        JSClassID id = 0;
        JS_NewClassID(ctx->rt, &id);
        if (JS_NewClass(ctx->rt, id, &definition) < 0) {
            JS_ThrowOutOfMemory(ctx);
            return false;
        }
        state->prototype_class = id;
    }

    JSValueConst uint8_prototype = ctx->class_proto[JS_CLASS_UINT8_ARRAY];
    JSValue prototype = JS_NewObjectProtoClass(ctx, uint8_prototype, state->prototype_class);
    if (JS_IsException(prototype))
        return false;
    JS_FreeValue(ctx, realm->prototype);
    realm->prototype = prototype;

    if (!node_buffer_define_tag(ctx, prototype, "Uint8Array"))
        return false;
    if (!node_buffer_install(ctx, prototype, node_buffer_prototype_members, countof(node_buffer_prototype_members)))
        return false;
    for (size_t i = 0; i < countof(node_buffer_aliases); i++) {
        JSValue original = JS_GetPropertyStr(ctx, prototype, node_buffer_aliases[i][1]);
        if (!node_buffer_define(ctx, prototype, node_buffer_aliases[i][0], original, JS_PROP_C_W_E))
            return false;
    }

    JSValue constructor = lk_new_host_function(ctx, "Buffer", 3, node_buffer_call_constructor, true);
    if (JS_IsException(constructor))
        return false;
    JS_FreeValue(ctx, realm->constructor);
    realm->constructor = constructor;

    JSValue uint8_constructor = JS_GetPropertyStr(ctx, uint8_prototype, "constructor");
    int linked = JS_IsException(uint8_constructor) ? -1 : JS_SetPrototype(ctx, constructor, uint8_constructor);
    JS_FreeValue(ctx, uint8_constructor);
    if (linked < 0)
        return false;

    JSValue name = JS_GetProperty(ctx, constructor, JS_ATOM_name);
    if (JS_IsException(name))
        return false;
    if (JS_DeleteProperty(ctx, constructor, JS_ATOM_length, JS_PROP_THROW) < 0
        || JS_DeleteProperty(ctx, constructor, JS_ATOM_name, JS_PROP_THROW) < 0
        || !node_buffer_install(ctx, constructor, node_buffer_constructor_members, countof(node_buffer_constructor_members))
        || JS_DefinePropertyValue(ctx, constructor, JS_ATOM_length, JS_NewInt32(ctx, 3), JS_PROP_CONFIGURABLE) < 0) {
        JS_FreeValue(ctx, name);
        return false;
    }
    if (JS_DefinePropertyValue(ctx, constructor, JS_ATOM_name, name, JS_PROP_CONFIGURABLE) < 0)
        return false;

    return JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, js_dup(prototype), 0) >= 0
        && node_buffer_define(ctx, constructor, "poolSize", JS_NewInt32(ctx, 8192), JS_PROP_C_W_E)
        && node_buffer_define(ctx, prototype, "constructor", js_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE)
        && node_buffer_define_symbol(ctx, prototype, "nodejs.util.inspect.custom", JS_GetPropertyStr(ctx, prototype, "inspect"), JS_PROP_C_W_E)
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_Symbol_species, js_dup(constructor), JS_PROP_ENUMERABLE) >= 0;
}

static NodeBufferRealm *node_buffer_ready(JSContext *ctx)
{
    NodeBufferRealm *realm = node_buffer_realm(ctx);
    if (realm->buffer == NODE_BUFFER_MISSING) {
        realm->buffer = NODE_BUFFER_STARTED;
        if (!node_buffer_build(ctx, realm)) {
            realm->buffer = NODE_BUFFER_MISSING;
            return NULL;
        }
        realm->buffer = NODE_BUFFER_MADE;
    }
    return realm;
}

LkValue JSBuffer__prototype(JSContext *ctx)
{
    NodeBufferRealm *realm = node_buffer_ready(ctx);
    return realm ? lk_own(ctx, js_dup(realm->prototype)) : LK_EMPTY;
}

LkValue lk_node_buffer_constructor(JSContext *ctx)
{
    NodeBufferRealm *realm = node_buffer_ready(ctx);
    return realm ? lk_own(ctx, js_dup(realm->constructor)) : LK_EMPTY;
}

static JSValue node_buffer_view(JSContext *ctx, JSValue buffer, uint64_t offset, uint64_t length, bool track)
{
    if (JS_IsException(buffer))
        return buffer;
    NodeBufferRealm *realm = node_buffer_ready(ctx);
    if (!realm) {
        JS_FreeValue(ctx, buffer);
        return JS_EXCEPTION;
    }
    JSArrayBuffer *storage = js_fields(JS_VALUE_GET_OBJ(buffer), array_buffer);
    if (storage->detached) {
        JS_FreeValue(ctx, buffer);
        return JS_ThrowTypeError(ctx, "Buffer is already detached");
    }
    if (offset > (uint64_t)storage->byte_length || length > (uint64_t)storage->byte_length - offset) {
        JS_FreeValue(ctx, buffer);
        return JS_ThrowRangeError(ctx, "Length out of range of buffer");
    }
    JSValue object = JS_NewObjectProtoClass(ctx, realm->prototype, JS_CLASS_UINT8_ARRAY);
    if (JS_IsException(object)) {
        JS_FreeValue(ctx, buffer);
        return object;
    }
    if (typed_array_init(ctx, object, buffer, offset, length, track)) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

static JSValue node_buffer_allocate(JSContext *ctx, size_t length, bool zeroed, uint8_t **bytes)
{
    if (length > INT32_MAX)
        return JS_ThrowRangeError(ctx, "Array buffer allocation failed");
    JSRuntime *rt = JS_GetRuntime(ctx);
    uint8_t *memory = js_malloc_rt(rt, length ? length : 1);
    if (!memory)
        return JS_ThrowOutOfMemory(ctx);
    if (zeroed)
        memset(memory, 0, length);
    JSValue buffer = JS_NewArrayBuffer(ctx, memory, length, 0, js_array_buffer_realloc, NULL, false);
    if (JS_IsException(buffer)) {
        js_free_rt(rt, memory);
        return buffer;
    }
    JSValue view = node_buffer_view(ctx, buffer, 0, length, false);
    if (!JS_IsException(view) && bytes)
        *bytes = memory;
    return view;
}

LkValue JSBuffer__bufferFromLength(JSContext *ctx, int64_t length)
{
    if (length < 0) {
        JS_ThrowRangeError(ctx, "Invalid array length");
        JSValue error = JS_GetException(ctx);
        if (!node_buffer_define(ctx, error, "code", JS_NewString(ctx, "ERR_OUT_OF_RANGE"), JS_PROP_C_W_E)) {
            JS_FreeValue(ctx, error);
            return LK_EMPTY;
        }
        JS_Throw(ctx, error);
        return LK_EMPTY;
    }
    return lk_own(ctx, node_buffer_allocate(ctx, length, true, NULL));
}

LkValue JSBuffer__bufferUninitialized(JSContext *ctx, size_t length, uint8_t **bytes)
{
    return lk_own(ctx, node_buffer_allocate(ctx, length, false, bytes));
}

static LkValue node_buffer_adopt(JSContext *ctx, char *bytes, size_t length, void *context,
    void (*release)(void *bytes, void *context))
{
    if (!length) {
        if (release)
            release(bytes, context);
        return lk_own(ctx, node_buffer_allocate(ctx, 0, false, NULL));
    }
    LkValue buffer = Bun__makeArrayBufferWithBytesNoCopy(ctx, bytes, length, release, context);
    if (buffer == LK_EMPTY)
        return LK_EMPTY;
    return lk_own(ctx, node_buffer_view(ctx, lk_dup(buffer), 0, length, false));
}

LkValue JSBuffer__bufferFromPointerAndLengthAndDeinit(JSContext *ctx, char *bytes, size_t length, void *context,
    void (*release)(void *bytes, void *context))
{
    return node_buffer_adopt(ctx, bytes, length, context, release);
}

LkValue JSBuffer__bufferFromPointerInPlace(JSContext *ctx, char *bytes, size_t length, void *context,
    void (*release)(void *bytes, void *context))
{
    return node_buffer_adopt(ctx, bytes, length, context, release);
}

LkValue JSBuffer__bufferOfArrayBuffer(JSContext *ctx, LkValue array_buffer, size_t byte_offset, size_t length)
{
    JSArrayBuffer *storage = js_fields(JS_VALUE_GET_OBJ(lk_decode(array_buffer)), array_buffer);
    bool track = length == SIZE_MAX;
    uint64_t count = length;
    if (track)
        count = byte_offset <= (size_t)storage->byte_length ? storage->byte_length - byte_offset : 0;
    return lk_own(ctx, node_buffer_view(ctx, lk_dup(array_buffer), byte_offset, count, track));
}

/// The bytes of `backing_store` stay where they are.
LkValue JSBuffer__createWithArrayBuffer(JSContext *ctx, struct BufferNative *backing_store)
{
    LkValue buffer = JSC__ArrayBuffer__toJS(backing_store, ctx);
    if (buffer == LK_EMPTY)
        return LK_EMPTY;
    size_t length = js_fields(JS_VALUE_GET_OBJ(lk_decode(buffer)), array_buffer)->byte_length;
    return lk_own(ctx, node_buffer_view(ctx, lk_dup(buffer), 0, length, false));
}

LkValue JSBuffer__bufferOfView(JSContext *ctx, LkValue view, size_t byte_offset, size_t length)
{
    JSObject *source = JS_VALUE_GET_OBJ(lk_decode(view));
    JSValue buffer = js_dup(JS_MKPTR(JS_TAG_OBJECT, js_fields(source, typed_array)->buffer));
    return lk_own(ctx, node_buffer_view(ctx, buffer, byte_offset, length, false));
}

static uint8_t node_buffer_to_uint8(double number)
{
    if (!isfinite(number))
        return 0;
    double rest = fmod(trunc(number), 256.0);
    return (uint8_t)(rest < 0 ? rest + 256.0 : rest);
}

static JSValue node_buffer_from_array(JSContext *ctx, JSValueConst array)
{
    uint32_t length;
    if (js_get_length32(ctx, &length, array))
        return JS_EXCEPTION;
    uint8_t *bytes = NULL;
    JSValue buffer = node_buffer_allocate(ctx, length, true, &bytes);
    if (JS_IsException(buffer))
        return buffer;
    for (uint32_t i = 0; i < length; i++) {
        JSValue element = JS_GetPropertyUint32(ctx, array, i);
        double number;
        if (JS_IsException(element) || JS_ToFloat64(ctx, &number, element) < 0) {
            JS_FreeValue(ctx, element);
            JS_FreeValue(ctx, buffer);
            return JS_EXCEPTION;
        }
        JS_FreeValue(ctx, element);
        bytes[i] = node_buffer_to_uint8(number);
    }
    return buffer;
}

LkValue JSBuffer__bufferOfArrayLike(JSContext *ctx, LkValue value)
{
    JSValue source = lk_decode(value);
    if (JS_IsObject(source) && js_class_of(JS_VALUE_GET_OBJ(source)) == JS_CLASS_ARRAY)
        return lk_own(ctx, node_buffer_from_array(ctx, source));
    NodeBufferRealm *realm = node_buffer_ready(ctx);
    if (!realm)
        return LK_EMPTY;
    JSValueConst arguments[3] = { source, JS_UNDEFINED, JS_UNDEFINED };
    return lk_own(ctx, js_typed_array_constructor(ctx, realm->constructor, 1, arguments, JS_CLASS_UINT8_ARRAY));
}

bool JSBuffer__isBuffer(JSContext *ctx, LkValue value)
{
    if (!lk_is_heap(value) || (value & LK_KIND_MASK) != LK_KIND_OBJECT)
        return false;
    JSObject *object = JS_VALUE_GET_OBJ(lk_decode(value));
    if (js_class_of(object) != JS_CLASS_UINT8_ARRAY)
        return false;
    JSObject *prototype = js_proto_of(object);
    return prototype && js_class_of(prototype) == node_buffer_runtime(ctx->rt)->prototype_class;
}

bool JSBuffer__isArray(JSContext *ctx, LkValue value)
{
    return js_is_array(ctx, lk_decode(value)) > 0;
}

static bool node_buffer_append(JSContext *ctx, JSValueConst array, uint32_t index, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueUint32(ctx, array, index, value, JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
}

LkValue JSBuffer__ownProperties(JSContext *ctx, LkValue view, bool include_dont_enum)
{
    JSOwnWalk names = js_own_walk(JS_VALUE_GET_OBJ(lk_decode(view)));
    JSValue pairs = JS_NewArray(ctx);
    if (JS_IsException(pairs))
        return LK_EMPTY;
    static const JSAtomKindEnum order[] = { JS_ATOM_KIND_STRING, JS_ATOM_KIND_SYMBOL };
    uint32_t length = 0;
    for (size_t kind = 0; kind < countof(order); kind++) {
        for (int i = 0; i < js_own_walk_end(&names); i++) {
            if (js_own_walk_name(&names, i) == JS_ATOM_NULL || JS_AtomGetKind(ctx, js_own_walk_name(&names, i)) != order[kind])
                continue;
            if (!include_dont_enum && !(js_own_walk_attributes(&names, i) & JS_PROP_ENUMERABLE))
                continue;
            if (!node_buffer_append(ctx, pairs, length++, JS_AtomToString(ctx, js_own_walk_name(&names, i)))
                || !node_buffer_append(ctx, pairs, length++, JS_AtomToValue(ctx, js_own_walk_name(&names, i)))) {
                JS_FreeValue(ctx, pairs);
                return LK_EMPTY;
            }
        }
    }
    return lk_own(ctx, pairs);
}

LkValue JSBuffer__property(JSContext *ctx, LkValue view, LkValue key)
{
    JSAtom atom = JS_ValueToAtom(ctx, lk_decode(key));
    if (atom == JS_ATOM_NULL)
        return LK_EMPTY;
    JSValue value = JS_GetProperty(ctx, lk_decode(view), atom);
    JS_FreeAtom(ctx, atom);
    return lk_own(ctx, value);
}

/// Whether a value is `Buffer.prototype.inspect`, of whichever realm.
bool lk_buffer_is_inspect_function(LkValue value)
{
    LkHostFunctionData *data = JS_GetOpaque(lk_decode(value), lk_thread_runtime->host_function_class);
    return data && data->function == jsBufferPrototypeFunction_inspect;
}

double JSBuffer__inspectMaxBytes(JSContext *ctx)
{
    return node_buffer_realm(ctx)->inspect_max_bytes;
}

void lk_node_buffer_set_inspect_max_bytes(JSContext *ctx, double max)
{
    node_buffer_realm(ctx)->inspect_max_bytes = max;
}

LkValue WebCore_BufferEncodingType_toJS(JSContext *ctx, uint8_t encoding)
{
    static const char *const names[] = { "utf8", "ucs2", "utf16le", "latin1", "ascii", "base64", "base64url", "hex", "buffer" };
    return lk_own(ctx, JS_NewAtomString(ctx, encoding < countof(names) ? names[encoding] : ""));
}

/// `Buffer` of `globalThis` and of `$natives`.
LkValue getBufferConstructor(JSContext *ctx)
{
    return lk_node_buffer_constructor(ctx);
}

LkValue lk_native_module_NodeStringDecoder(JSContext *ctx)
{
    LkValue constructor = js2native_bindgen_StringDecoder_StringDecoder(ctx);
    if (constructor == LK_EMPTY)
        return LK_EMPTY;
    JSValue exports = JS_NewObject(ctx);
    if (JS_IsException(exports))
        return LK_EMPTY;
    if (!node_buffer_define(ctx, exports, "StringDecoder", lk_dup(constructor), JS_PROP_C_W_E)) {
        JS_FreeValue(ctx, exports);
        return LK_EMPTY;
    }
    return lk_own(ctx, exports);
}
