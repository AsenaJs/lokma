#ifndef LOKMA_BINDGEN_H
#define LOKMA_BINDGEN_H

#include "lokma.h"

#if defined(_WIN32) && defined(__x86_64__)
#define BINDGEN_HOST_CALL __attribute__((sysv_abi))
#else
#define BINDGEN_HOST_CALL
#endif

/// How the type of a refused value is reported.
enum {
    /// `<name> must be ..`, ERR_INVALID_ARG_TYPE.
    BINDGEN_NAMED,
    /// Node's ERR_INVALID_ARG_TYPE for `name`, the `count` names at `expected` and the value.
    BINDGEN_EXPECTED,
    /// The message is `text`.
    BINDGEN_MESSAGE,
    /// `The "<name>" property must be of type <text>, got ..`.
    BINDGEN_VALIDATOR,
    /// As BINDGEN_VALIDATOR, for the argument of a `b.rest` that is number `index`.
    BINDGEN_VALIDATOR_ELEMENT,
    /// `Type error`.
    BINDGEN_WEBIDL_MEMBER,
    /// An element of what `parent` names.
    BINDGEN_ELEMENT,
};

typedef struct BindgenContext {
    uint8_t kind;
    uint8_t count;
    const char *name;
    union {
        const char *const *expected;
        const char *text;
        const struct BindgenContext *parent;
    };
    size_t index;
} BindgenContext;

/// How a number, a boolean or a string is converted.
enum {
    /// Takes only what is one already.
    BINDGEN_STRICT = 0,
    /// Converts first: `ToNumber`, `ToString`.
    BINDGEN_LOOSE = 1,
    /// An integer modulo the width, after `ToNumber`.
    BINDGEN_WRAP = 2,
    /// The nearest integer in range, after `ToNumber`.
    BINDGEN_CLAMP = 3,
    /// `ToString`, then U+FFFD for each unpaired surrogate.
    BINDGEN_USV = 4,
    /// `ToString`, then the string that is the same for equal characters.
    BINDGEN_ATOM = 5,
    BINDGEN_MODE = 7,
    BINDGEN_ALLOW_BIGINT = 1 << 3,
    BINDGEN_ALLOW_STRING_OBJECT = 1 << 4,
    BINDGEN_ALLOW_DATE = 1 << 5,
    BINDGEN_FINITE = 1 << 6,
    /// The error for a symbol has the message of Node.
    BINDGEN_REFUSE_SYMBOL_AS_NODE = 1 << 7,
};

/// What `b.bytes` takes.
enum {
    BINDGEN_FROM_STRING = 1 << 0,
    BINDGEN_FROM_BUFFER = 1 << 1,
    BINDGEN_FROM_BLOB = 1 << 2,
    BINDGEN_TO_STRING_OTHERWISE = 1 << 3,
    BINDGEN_REFUSE_UNDEFINED = 1 << 4,
    BINDGEN_REFUSE_NULL = 1 << 5,
    BINDGEN_REFUSE_STRING_OBJECT = 1 << 6,
};

/// `bindgen::extern_types::ExternBytes`. No data and a length of BINDGEN_UNREAD: a buffer or a Blob, which is read once every argument is converted.
typedef struct BindgenBytes {
    const uint8_t *data;
    size_t length;
} BindgenBytes;
#define BINDGEN_UNREAD 1

/// `bindgen::extern_types::ExternVariadicArguments`.
typedef struct BindgenArguments {
    const LkValue *data;
    size_t length;
} BindgenArguments;

/// `bindgen::extern_types::ExternVector`. Rust frees the buffer.
typedef struct BindgenVector {
    void *data;
    uint32_t length;
    uint32_t capacity;
} BindgenVector;

/// `bindgen::extern_types::ExternOptional` and `ExternWithValue`.
#define BINDGEN_OPTIONAL(name, type) \
    typedef struct name {            \
        union {                      \
            uint8_t none;            \
            type some;               \
        } data;                      \
        uint8_t tag;                 \
    } name
#define BINDGEN_WITH_VALUE(name, type) \
    typedef struct name {              \
        type converted;                \
        LkValue value;                 \
    } name

typedef struct BindgenSpelling {
    const char *text;
    uint32_t variant;
} BindgenSpelling;

typedef struct BindgenEnumeration {
    /// `"red", "green", or "blue"`.
    const char *description;
    const BindgenSpelling *spellings;
    uint32_t count;
} BindgenEnumeration;

enum {
    /// `function`, with `length`.
    BINDGEN_FUNCTION,
    /// `function` is the getter, `setter` the setter if there is one.
    BINDGEN_ACCESSOR,
    /// The same without a setter. Assigning to it does nothing, in strict mode either.
    BINDGEN_ACCESSOR_IGNORING_ASSIGNMENT,
    /// The integer `constant`.
    BINDGEN_CONSTANT,
    /// Looks like a data property whose value is what `function` returns at each read. Only of a constructor.
    BINDGEN_LIVE_DATA,
    /// The function of src/js/builtins that `text` names.
    BINDGEN_BUILTIN,
    /// The value of the property `text`, which comes before.
    BINDGEN_ALIAS,
};

enum {
    BINDGEN_KEY_STRING,
    /// `name` is that of a property of `Symbol`.
    BINDGEN_KEY_SYMBOL,
    /// `Symbol.for("nodejs.util.inspect.custom")`.
    BINDGEN_KEY_INSPECT,
    /// `private_name` is that of a private symbol, an LkPrivateName of builtins.h.
    BINDGEN_KEY_PRIVATE,
};

typedef struct BindgenProperty {
    const char *name;
    uint8_t kind;
    uint8_t key;
    /// JS_PROP_*.
    uint8_t flags;
    uint8_t length;
    uint16_t private_name;
    union {
        LkHostFunction *function;
        int64_t constant;
    };
    union {
        LkHostFunction *setter;
        /// Of a function whose key is no string: its `name`.
        const char *text;
    };
} BindgenProperty;

enum {
    BINDGEN_REF_COUNTED = 1 << 0,
    /// As WebCore makes the class of a WebIDL interface.
    BINDGEN_WEB_IDL = 1 << 1,
    BINDGEN_HAS_CONSTRUCTOR = 1 << 2,
    /// A receiver is a function that is bound to an instance.
    BINDGEN_FOR_BIND = 1 << 3,
    /// The prototype of the prototype cannot be changed.
    BINDGEN_IMMUTABLE_PROTOTYPE = 1 << 4,
    /// The prototype has no `Symbol.toStringTag` of its own.
    BINDGEN_INHERITS_TO_STRING_TAG = 1 << 5,
    /// The prototype has no `constructor`.
    BINDGEN_NO_CONSTRUCTOR_PROPERTY = 1 << 6,
};

enum {
    BINDGEN_BASE_OBJECT,
    BINDGEN_BASE_ERROR,
    BINDGEN_BASE_FUNCTION,
    BINDGEN_BASE_ITERATOR,
};

/// The `JSC::JSType` that `JSValue::js_type` gives for an instance.
enum {
    BINDGEN_TYPE_OBJECT,
    BINDGEN_TYPE_DOM_WRAPPER,
    BINDGEN_TYPE_EVENT,
    BINDGEN_TYPE_AS_JSON,
};

/// A generated class. The offsets are those that the generated Rust has: they count from the cell (`bindgen_cell`).
typedef struct BindgenClass {
    /// What the class is exported as.
    const char *name;
    /// Of the constructor, or null for `name`.
    const char *constructor_name;
    /// Of `Symbol.toStringTag` and of the messages.
    const char *class_name;
    const struct BindgenClass *base;
    uint32_t index;
    uint16_t flags;
    uint8_t prototype_base;
    uint8_t type;
    uint32_t fields_offset;
    uint32_t field_count;
    /// `field_count` names, for heap snapshots.
    const char *const *field_names;
    /// Of the struct, or of the pointer to the struct of a BINDGEN_REF_COUNTED class.
    uint32_t payload_offset;
    /// Of a cell, without `struct_size`.
    uint32_t cell_size;
    /// Of the struct, which adds it to the cell unless the class is BINDGEN_REF_COUNTED. Absent if `cell_size` has it.
    const size_t *struct_size;
    /// Absent if the class has the struct of its base.
    void (*finalize)(void *payload);
    size_t (*memory_cost)(const void *payload);
    size_t (*estimated_size)(const void *payload);
    LkHostFunction *construct;
    LkHostFunction *call_instance;
    const BindgenProperty *prototype_properties;
    const BindgenProperty *constructor_properties;
    const BindgenProperty *own_properties;
    uint16_t prototype_count;
    uint16_t constructor_count;
    uint16_t own_count;
    uint16_t construct_length;
    /// The code of the error for a call without `new`.
    uint16_t error_code_if_called;
} BindgenClass;

/// What `GeneratedBindings+Tables.c` defines. The indices are those that the generated Rust has.
typedef struct BindgenTables {
    const BindgenClass *const *classes;
    uint32_t class_count;
    uint32_t member_name_count;
    /// Numbers of `LkErrorCode` in ErrorCode.generated.h. A row of ErrorCode.ts with several classes has one for each.
    uint16_t invalid_arg_type;
    uint16_t out_of_range;
    uint16_t missing_args;
    uint16_t invalid_this;
    uint16_t illegal_constructor;
    uint16_t construct_call_invalid;
} BindgenTables;
extern const BindgenTables bindgen_tables;
/// The names of the members of dictionaries, and the canonical spellings of enumerations.
extern const char *const Bun__Bindgen__memberNames[];
extern const char *const Bun__Bindgen__enumerationValues[];

static inline LkValue bindgen_argument(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_UNDEFINED;
}

static inline LkValue bindgen_argument_or_empty(const LkCallFrame *frame, uint32_t index)
{
    return index < frame->argc ? frame->argv[index] : LK_EMPTY;
}

static inline BindgenArguments bindgen_arguments_from(const LkCallFrame *frame, uint32_t first)
{
    uint32_t start = first < frame->argc ? first : frame->argc;
    return (BindgenArguments){ frame->argv + start, frame->argc - start };
}

static inline LkValue bindgen_double(double number)
{
    return lk_peek(__JS_NewFloat64(number));
}

static inline bool bindgen_is_nullish(LkValue v)
{
    return v == LK_UNDEFINED || v == LK_NULL;
}

static inline bool bindgen_is_boolean(LkValue v)
{
    return v == LK_TRUE || v == LK_FALSE;
}

static inline bool bindgen_is_number(LkValue v)
{
    return v >= LK_DOUBLE_OFFSET;
}

static inline bool bindgen_is_int32(LkValue v)
{
    return v >= LK_NUMBER;
}

static inline bool bindgen_is_object(LkValue v)
{
    return lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_OBJECT;
}

static inline bool bindgen_is_string(LkValue v)
{
    return lk_is_heap(v) && ((v & LK_KIND_MASK) == LK_KIND_STRING || (v & LK_KIND_MASK) == LK_KIND_ROPE);
}

static inline bool bindgen_is_symbol(LkValue v)
{
    return lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_SYMBOL;
}

static inline bool bindgen_is_bigint(LkValue v)
{
    return (lk_is_heap(v) && (v & LK_KIND_MASK) == LK_KIND_BIGINT) || (v >= LK_BIGINT32 && v < LK_DOUBLE_OFFSET);
}

bool Bun__RemovableFeature__isRemoved(uint16_t feature);
LkValue Bun__throwForRemovedFeature(JSContext *ctx, uint16_t feature);

#define BINDGEN_STUB_THROW 1
#define BINDGEN_STUB_IGNORE 2

/// A record for the trimmable link, laid out as those of `record_removable_entry_point!`: the code
/// around it calls `entry` only after it has asked whether `feature` is in the executable, so that
/// call does not keep the feature. Nothing on macOS, where no link is trimmable yet.
#ifdef __APPLE__
#define BINDGEN_RECORD_REMOVABLE(feature, stub, entry) ((void)0)
#else
#define BINDGEN_RECORD_REMOVABLE(feature, stub, entry)                            \
    __asm__ volatile("2:\n"                                                       \
                     ".pushsection .bun_removable_entry_points,\"e\",@progbits\n" \
                     ".p2align 3\n"                                               \
                     ".quad 2b\n"                                                 \
                     ".quad " #entry "\n"                                         \
                     ".short %c0\n"                                               \
                     ".byte %c1\n"                                                \
                     ".byte 0\n"                                                  \
                     ".long 0\n"                                                  \
                     ".popsection"                                                \
                     :                                                            \
                     : "i"(feature), "i"(stub))
#endif

/// False with `ERR_FEATURE_REMOVED` pending.
static inline bool bindgen_includes(JSContext *ctx, uint16_t feature)
{
    if (!Bun__RemovableFeature__isRemoved(feature))
        return true;
    Bun__throwForRemovedFeature(ctx, feature);
    return false;
}

bool bindgen_is_string_object(LkValue v);
/// Not a proxy of one.
bool bindgen_is_array(LkValue v);
bool bindgen_is_array_buffer(LkValue v);
bool bindgen_is_array_buffer_view(LkValue v);
bool bindgen_is_unshared_buffer_source(LkValue v);
bool bindgen_is_date(LkValue v);
bool bindgen_is_callable(LkValue v);
bool bindgen_is_empty_string(LkValue v);
bool bindgen_truthy(LkValue v);

/// Each of these returns false with an exception pending.
bool bindgen_to_bool(JSContext *ctx, LkValue v, const BindgenContext *context, bool *result);
bool bindgen_to_u8(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, uint8_t *result);
bool bindgen_to_u16(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, uint16_t *result);
bool bindgen_to_i32(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, int32_t *result);
bool bindgen_to_u32(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, uint32_t *result);
bool bindgen_to_u64(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, uint64_t *result);
bool bindgen_to_double(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, double *result);
bool bindgen_enforce_range(JSContext *ctx, LkValue v, double min, double max, double *result);
bool bindgen_validate_integer(JSContext *ctx, LkValue v, const char *name, double min, double max, double *result);
/// The result has a reference that is the caller's.
bool bindgen_to_string(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, LkStringImpl **result);
bool bindgen_to_string_view(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, EncodedSlice *result);
/// The JavaScript string. With BINDGEN_STRICT it can be a rope.
bool bindgen_to_local_string(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, LkValue *result);
/// `ToString` of a `String` object, any other value as it is. LK_EMPTY: it threw.
LkValue bindgen_string_of_string_object(JSContext *ctx, LkValue v);
/// The arguments from `first` on, each through `bindgen_string_of_string_object`.
bool bindgen_strings_of_string_objects(JSContext *ctx, LkCallFrame *frame, uint32_t first, BindgenArguments *result);
bool bindgen_require_strings(JSContext *ctx, BindgenArguments arguments, const BindgenContext *context);
/// UTF-8 that lives as long as the scope of the call.
bool bindgen_to_utf8(JSContext *ctx, LkValue v, const BindgenContext *context, int mode, BindgenBytes *result);
/// `expected` is what `from` takes without `ToString`, for the message.
bool bindgen_to_bytes(JSContext *ctx, LkValue v, const BindgenContext *context, int from, const char *expected, BindgenBytes *result);
bool bindgen_to_string_or_bytes(JSContext *ctx, LkValue v, const BindgenContext *context, int from, const char *expected, LkStringImpl **result);
/// For once every argument is converted: `v` is the argument that `bytes` was converted from.
void bindgen_read_bytes(LkValue v, BindgenBytes *bytes);
bool bindgen_read_bytes_copying_shared(JSContext *ctx, LkValue v, BindgenBytes *bytes);
bool bindgen_copy_bytes_if_shared(JSContext *ctx, LkValue v, BindgenBytes *bytes);
bool bindgen_to_enumeration(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenEnumeration *enumeration, uint32_t *result);
bool bindgen_to_object(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result);
bool bindgen_to_js_array(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result);
bool bindgen_to_callable(JSContext *ctx, LkValue v, const BindgenContext *context, LkValue *result);
bool bindgen_to_buffer_source(JSContext *ctx, LkValue v, const BindgenContext *context, bool allow_shared, LkValue *result);
/// A reference to a buffer that is not shared, or to a copy of what a view shows. The reference is the caller's.
bool bindgen_to_array_buffer(JSContext *ctx, LkValue v, const BindgenContext *context, void **result);
/// A reference to the struct behind a `Blob`. `blob` is its class.
bool bindgen_to_blob(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *blob, void **result);
bool bindgen_to_instance(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *type, LkValue *result);
/// What an instance of a BINDGEN_REF_COUNTED class holds. The reference stays with the instance.
bool bindgen_to_wrapped(JSContext *ctx, LkValue v, const BindgenContext *context, const BindgenClass *type, void **result);
void *bindgen_to_promise_pointer(LkValue v);
void *Bun__NativePromiseContext__take(LkValue value);

typedef bool BindgenConvertElement(JSContext *ctx, LkValue v, const BindgenContext *context, void *result);
typedef void BindgenReleaseElement(void *element);
/// `expected` says what the array holds, for the message.
bool bindgen_to_vector(JSContext *ctx, LkValue v, const BindgenContext *context, const char *expected, size_t size, BindgenConvertElement *convert, BindgenReleaseElement *release, BindgenVector *result);
/// The default of a string type.
LkStringImpl *bindgen_string_literal(const char *text);
void bindgen_release_string(LkStringImpl *string);
void bindgen_release_array_buffer(void *buffer);
void bindgen_release_blob(void *blob);
void bindgen_release_vector(BindgenVector *vector, size_t size, BindgenReleaseElement *release);

enum {
    /// An array is refused.
    BINDGEN_REFUSE_ARRAY = 1 << 0,
    /// What is not an object has no members.
    BINDGEN_NON_OBJECT_AS_EMPTY = 1 << 1,
    /// With BINDGEN_NON_OBJECT_AS_EMPTY: nor has a function.
    BINDGEN_FUNCTION_AS_EMPTY = 1 << 2,
    BINDGEN_WEB_IDL_DICTIONARY = 1 << 3,
};
/// The object whose members are read. LK_UNDEFINED: every member has its default. LK_EMPTY: it threw. `context` can be absent.
LkValue bindgen_dictionary_object(JSContext *ctx, LkValue v, const BindgenContext *context, const char *reported_as, int flags);
/// A member by its place in `Bun__Bindgen__memberNames`. The lookup stops before Object.prototype. LK_EMPTY: it threw.
LkValue bindgen_member(JSContext *ctx, LkValue object, uint32_t name);
/// The same as WebIDL has it, with Object.prototype.
LkValue bindgen_webidl_member(JSContext *ctx, LkValue object, uint32_t name);
LkValue bindgen_private_member(JSContext *ctx, LkValue object, int private_name);

/// Each of these throws, and returns LK_EMPTY.
LkValue bindgen_throw_required(JSContext *ctx, const BindgenContext *context, LkValue v);
LkValue bindgen_throw_no_match(JSContext *ctx, const BindgenContext *context, LkValue v, const char *expected);
LkValue bindgen_throw_unsupported(JSContext *ctx, const BindgenContext *context, LkValue v);
LkValue bindgen_throw_missing_arguments(JSContext *ctx, const char *message);
LkValue bindgen_throw_called_without_new(JSContext *ctx, const BindgenClass *type);
LkValue bindgen_throw_called_as_class(JSContext *ctx, const BindgenClass *type);
LkValue bindgen_throw_illegal_constructor(JSContext *ctx, const BindgenClass *type);

LkValue bindgen_empty_string(JSContext *ctx);

/// Whether the script goes on. If it was asked to stop, it throws what cannot be caught.
bool bindgen_check_termination(JSContext *ctx);
/// `result`, or a promise that is rejected with what is pending. What cannot be caught stays pending.
LkValue bindgen_reject_if_thrown(JSContext *ctx, LkValue result);
/// The same as WebIDL has it: the promise stays pending if the context of the script has stopped.
LkValue bindgen_reject_unless_stopped(JSContext *ctx, LkValue result);

/// The class of an instance, NULL for any other value.
const BindgenClass *bindgen_class_of(LkValue v);
/// Of the class or of one that extends it.
bool bindgen_is_instance(LkValue v, const BindgenClass *type);
/// The struct of an instance, NULL if `v` is none. It does not move, and lives until it is finalized.
void *bindgen_payload(LkValue v, const BindgenClass *type);
/// The same, NULL also for an instance with another prototype, with a property that a new one lacks, or that takes no new ones.
void *bindgen_direct_payload(LkValue v, const BindgenClass *type);
/// LK_EMPTY if the field is empty.
LkValue bindgen_field(LkValue instance, uint32_t offset);
/// LK_EMPTY empties the field.
void bindgen_set_field(LkValue instance, uint32_t offset, LkValue v);

/// The receiver of a method of `type`. LK_EMPTY: it is no instance. Nothing is thrown.
LkValue bindgen_receiver(LkCallFrame *frame, const BindgenClass *type);
/// Each of these throws what a method, a getter or a setter throws for another receiver.
LkValue bindgen_throw_invalid_this(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type);
LkValue bindgen_throw_invalid_this_as_node(JSContext *ctx, const BindgenClass *type);
LkValue bindgen_throw_invalid_this_as_webidl(JSContext *ctx, const BindgenClass *type, const char *member);
LkValue bindgen_throw_incompatible_receiver(JSContext *ctx, const char *member);
LkValue bindgen_throw_invalid_getter_this(JSContext *ctx, const BindgenClass *type, const char *member);
LkValue bindgen_throw_invalid_setter_this(JSContext *ctx, const BindgenClass *type, const char *member);
LkValue bindgen_get_field(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type, const char *member, uint32_t offset, LkValue if_empty);
LkValue bindgen_put_field(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type, const char *member, uint32_t offset);

/// The prototype and the constructor in the realm that has the classes of Bun.
LkValue bindgen_prototype(JSContext *ctx, const BindgenClass *type);
LkValue bindgen_constructor(JSContext *ctx, const BindgenClass *type);
/// The prototype of the class in the realm of the call: `bindgen_create` has the layout for it ready.
#define BINDGEN_OWN_PROTOTYPE LK_NULL
/// Of what `new` makes: BINDGEN_OWN_PROTOTYPE, or the one that a subclass or `Reflect.construct` asks for. LK_EMPTY: it threw.
/// It is only for `bindgen_create`, which has to get the `ctx` of the same call.
LkValue bindgen_prototype_for_new_target(JSContext *ctx, LkCallFrame *frame, const BindgenClass *type);
/// A new instance. LK_EMPTY stands for BINDGEN_OWN_PROTOTYPE. `wrapped` is for a BINDGEN_REF_COUNTED class, which takes over the reference.
LkValue bindgen_create(JSContext *ctx, const BindgenClass *type, LkValue prototype, void *wrapped);
/// Whether `object[Symbol.iterator]` is that function. False if it takes JavaScript to find out.
bool bindgen_is_iterated_by(LkValue object, LkHostFunction *function);
/// Functions that are own properties of an instance.
void bindgen_put_functions(JSContext *ctx, LkValue object, const BindgenProperty *functions, uint32_t count);

/// What `$bindgen` returns for a function.
LkValue bindgen_create_function(JSContext *ctx, const char *name, int length, LkHostFunction *function);
/// An object with those functions, or `call` with them.
LkValue bindgen_create_namespace(JSContext *ctx, const BindgenProperty *functions, uint32_t count, const char *name, const BindgenProperty *call);

struct BufferNative;
/// The native buffer behind an ArrayBuffer, with a reference that is the caller's: a unit `buffer` export.
/// It shares the bytes with JavaScript and holds the ArrayBuffer.
struct BufferNative *lk_array_buffer_ref(JSContext *ctx, LkValue array_buffer);

#endif
