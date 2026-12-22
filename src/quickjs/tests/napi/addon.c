/// An addon for `checks.js`, which runs on the stock bun and on the engine: the same functions, the same answers.
#define NAPI_VERSION 10
#include <node_api.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CALL(call)                                                \
    do {                                                          \
        napi_status status_ = (call);                             \
        if (status_ != napi_ok) {                                 \
            bool pending_ = false;                                \
            napi_is_exception_pending(env, &pending_);            \
            if (!pending_)                                        \
                napi_throw_error(env, NULL, #call " failed");     \
            return NULL;                                          \
        }                                                         \
    } while (0)

#define ARGS(count)                                                     \
    size_t argc = count;                                                \
    napi_value argv[count];                                             \
    napi_value self;                                                    \
    void *data;                                                         \
    CALL(napi_get_cb_info(env, info, &argc, argv, &self, &data))

static napi_value text(napi_env env, const char *value)
{
    napi_value result;
    CALL(napi_create_string_utf8(env, value, NAPI_AUTO_LENGTH, &result));
    return result;
}

static napi_value number(napi_env env, double value)
{
    napi_value result;
    CALL(napi_create_double(env, value, &result));
    return result;
}

static napi_value boolean(napi_env env, bool value)
{
    napi_value result;
    CALL(napi_get_boolean(env, value, &result));
    return result;
}

static napi_value undefined(napi_env env)
{
    napi_value result;
    CALL(napi_get_undefined(env, &result));
    return result;
}

static napi_value object(napi_env env)
{
    napi_value result;
    CALL(napi_create_object(env, &result));
    return result;
}

static bool put(napi_env env, napi_value target, const char *name, napi_value value)
{
    return napi_set_named_property(env, target, name, value) == napi_ok;
}

static napi_value list(napi_env env, size_t count, const napi_value *items)
{
    napi_value result;
    CALL(napi_create_array(env, &result));
    for (size_t i = 0; i < count; i++)
        CALL(napi_set_element(env, result, i, items[i]));
    return result;
}

static napi_value echo(napi_env env, napi_callback_info info)
{
    ARGS(1);
    return argv[0];
}

static napi_value argumentsOf(napi_env env, napi_callback_info info)
{
    ARGS(3);
    napi_value items[] = { number(env, argc), argv[0], argv[1], argv[2], self };
    return list(env, 5, items);
}

static napi_value typeOf(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_valuetype type;
    CALL(napi_typeof(env, argv[0], &type));
    return number(env, type);
}

static napi_value numbers(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t signed32 = 0;
    uint32_t unsigned32 = 0;
    int64_t signed64 = 0;
    double real = 0;
    bool truth = false;
    napi_value items[6];
    items[0] = number(env, napi_get_value_int32(env, argv[0], &signed32));
    items[1] = number(env, signed32);
    napi_get_value_uint32(env, argv[0], &unsigned32);
    items[2] = number(env, unsigned32);
    napi_get_value_int64(env, argv[0], &signed64);
    items[3] = number(env, (double)signed64);
    napi_get_value_double(env, argv[0], &real);
    items[4] = number(env, real);
    items[5] = number(env, napi_get_value_bool(env, argv[0], &truth));
    return list(env, 6, items);
}

static napi_value stringLength(napi_env env, napi_callback_info info)
{
    ARGS(1);
    size_t utf8 = 0, latin1 = 0, utf16 = 0;
    CALL(napi_get_value_string_utf8(env, argv[0], NULL, 0, &utf8));
    CALL(napi_get_value_string_latin1(env, argv[0], NULL, 0, &latin1));
    CALL(napi_get_value_string_utf16(env, argv[0], NULL, 0, &utf16));
    napi_value items[] = { number(env, utf8), number(env, latin1), number(env, utf16) };
    return list(env, 3, items);
}

/// What `size` units of a buffer get, as numbers, and what was written.
static napi_value stringInto(napi_env env, napi_callback_info info)
{
    ARGS(3);
    uint32_t size, encoding;
    CALL(napi_get_value_uint32(env, argv[1], &size));
    CALL(napi_get_value_uint32(env, argv[2], &encoding));
    unsigned char bytes[64];
    char16_t units[32];
    memset(bytes, 0x7f, sizeof(bytes));
    memset(units, 0x7f, sizeof(units));
    size_t written = 99;
    if (encoding == 0)
        CALL(napi_get_value_string_utf8(env, argv[0], (char *)bytes, size, &written));
    else if (encoding == 1)
        CALL(napi_get_value_string_latin1(env, argv[0], (char *)bytes, size, &written));
    else
        CALL(napi_get_value_string_utf16(env, argv[0], units, size, &written));
    napi_value items[10];
    items[0] = number(env, written);
    for (size_t i = 0; i < 9; i++)
        items[i + 1] = number(env, encoding == 2 ? units[i] : bytes[i]);
    return list(env, 10, items);
}

static napi_value makeObject(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value result = object(env);
    CALL(napi_set_property(env, result, text(env, "key"), number(env, 1)));
    CALL(napi_set_named_property(env, result, "h\xc3\xa9", number(env, 2)));
    CALL(napi_set_element(env, result, 7, number(env, 3)));
    CALL(napi_set_property(env, result, argv[0], number(env, 4)));
    return result;
}

static napi_value readProperty(napi_env env, napi_callback_info info)
{
    ARGS(2);
    bool has = false, own = false;
    napi_value value = NULL;
    CALL(napi_has_property(env, argv[0], argv[1], &has));
    napi_status ownStatus = napi_has_own_property(env, argv[0], argv[1], &own);
    CALL(napi_get_property(env, argv[0], argv[1], &value));
    napi_value items[] = { boolean(env, has), boolean(env, own), number(env, ownStatus), value };
    return list(env, 4, items);
}

static napi_value readElement(napi_env env, napi_callback_info info)
{
    ARGS(2);
    uint32_t index;
    CALL(napi_get_value_uint32(env, argv[1], &index));
    bool has = false, deleted = false;
    napi_value value;
    CALL(napi_has_element(env, argv[0], index, &has));
    CALL(napi_get_element(env, argv[0], index, &value));
    CALL(napi_delete_element(env, argv[0], index, &deleted));
    napi_value items[] = { boolean(env, has), value, boolean(env, deleted) };
    return list(env, 3, items);
}

static napi_value namedProperty(napi_env env, napi_callback_info info)
{
    ARGS(1);
    bool has = false;
    napi_value value;
    CALL(napi_has_named_property(env, argv[0], "name", &has));
    CALL(napi_get_named_property(env, argv[0], "name", &value));
    napi_value items[] = { boolean(env, has), value };
    return list(env, 2, items);
}

static napi_value deleteProperty(napi_env env, napi_callback_info info)
{
    ARGS(2);
    bool deleted = false;
    CALL(napi_delete_property(env, argv[0], argv[1], &deleted));
    return boolean(env, deleted);
}

static napi_value propertyNames(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value result;
    CALL(napi_get_property_names(env, argv[0], &result));
    return result;
}

static napi_value allPropertyNames(napi_env env, napi_callback_info info)
{
    ARGS(4);
    uint32_t mode, filter, conversion;
    CALL(napi_get_value_uint32(env, argv[1], &mode));
    CALL(napi_get_value_uint32(env, argv[2], &filter));
    CALL(napi_get_value_uint32(env, argv[3], &conversion));
    napi_value result;
    CALL(napi_get_all_property_names(env, argv[0], mode, filter, conversion, &result));
    return result;
}

static napi_value call(napi_env env, napi_callback_info info)
{
    ARGS(4);
    napi_value result = NULL;
    napi_status status = napi_call_function(env, argv[1], argv[0], argc > 2 ? argc - 2 : 0, argv + 2, &result);
    bool pending = false;
    CALL(napi_is_exception_pending(env, &pending));
    napi_value error = undefined(env);
    if (pending)
        CALL(napi_get_and_clear_last_exception(env, &error));
    napi_value items[] = { number(env, status), boolean(env, pending), result ? result : undefined(env), error };
    return list(env, 4, items);
}

static napi_value callAndLetThrow(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value global, result;
    CALL(napi_get_global(env, &global));
    napi_call_function(env, global, argv[0], 0, NULL, &result);
    return text(env, "not seen");
}

static napi_value construct(napi_env env, napi_callback_info info)
{
    ARGS(2);
    napi_value result;
    CALL(napi_new_instance(env, argv[0], 1, argv + 1, &result));
    return result;
}

static napi_value instanceOf(napi_env env, napi_callback_info info)
{
    ARGS(2);
    bool is = false;
    CALL(napi_instanceof(env, argv[0], argv[1], &is));
    return boolean(env, is);
}

static napi_value throwError(napi_env env, napi_callback_info info)
{
    ARGS(1);
    uint32_t kind;
    CALL(napi_get_value_uint32(env, argv[0], &kind));
    if (kind == 0)
        CALL(napi_throw_error(env, "CODE_A", "plain h\xc3\xa9"));
    else if (kind == 1)
        CALL(napi_throw_type_error(env, NULL, "typed"));
    else if (kind == 2)
        CALL(napi_throw_range_error(env, "CODE_C", "ranged"));
    else if (kind == 3)
        CALL(node_api_throw_syntax_error(env, NULL, "syntax"));
    else {
        napi_value value = number(env, 42);
        CALL(napi_throw(env, value));
        napi_value ignored;
        napi_status after = napi_get_property_names(env, value, &ignored);
        if (after != napi_pending_exception) {
            CALL(napi_get_and_clear_last_exception(env, &ignored));
            CALL(napi_throw_error(env, NULL, "another status after a throw"));
        }
    }
    return undefined(env);
}

static napi_value createError(napi_env env, napi_callback_info info)
{
    ARGS(3);
    uint32_t kind;
    CALL(napi_get_value_uint32(env, argv[0], &kind));
    napi_valuetype type;
    CALL(napi_typeof(env, argv[1], &type));
    napi_value code = type == napi_undefined ? NULL : argv[1];
    napi_value result = NULL;
    napi_status status;
    if (kind == 0)
        status = napi_create_error(env, code, argv[2], &result);
    else if (kind == 1)
        status = napi_create_type_error(env, code, argv[2], &result);
    else if (kind == 2)
        status = napi_create_range_error(env, code, argv[2], &result);
    else
        status = node_api_create_syntax_error(env, code, argv[2], &result);
    if (status != napi_ok)
        return number(env, status);
    return result;
}

static napi_value coerce(napi_env env, napi_callback_info info)
{
    ARGS(2);
    uint32_t kind;
    CALL(napi_get_value_uint32(env, argv[1], &kind));
    napi_value result = NULL;
    napi_status status = kind == 0 ? napi_coerce_to_bool(env, argv[0], &result)
        : kind == 1                ? napi_coerce_to_number(env, argv[0], &result)
        : kind == 2                ? napi_coerce_to_string(env, argv[0], &result)
                                   : napi_coerce_to_object(env, argv[0], &result);
    bool pending = false;
    CALL(napi_is_exception_pending(env, &pending));
    napi_value error = undefined(env);
    if (pending)
        CALL(napi_get_and_clear_last_exception(env, &error));
    napi_value items[] = { number(env, status), result ? result : undefined(env), error };
    return list(env, 3, items);
}

static napi_value lastError(napi_env env, napi_callback_info info)
{
    double ignored;
    ARGS(1);
    napi_status status = napi_get_value_double(env, argv[0], &ignored);
    const napi_extended_error_info *error = NULL;
    CALL(napi_get_last_error_info(env, &error));
    napi_status code = error->error_code;
    const char *message = error->error_message ? error->error_message : "";
    napi_value items[] = { number(env, status), number(env, code), text(env, message) };
    return list(env, 3, items);
}

static int finalized;

static void count(napi_env env, void *data, void *hint)
{
    finalized++;
    free(data);
}

static napi_value finalizedCount(napi_env env, napi_callback_info info)
{
    return number(env, finalized);
}

static napi_value counterConstruct(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value target;
    CALL(napi_get_new_target(env, info, &target));
    if (!target) {
        CALL(napi_throw_type_error(env, NULL, "not with new"));
        return NULL;
    }
    int32_t *value = malloc(sizeof(*value));
    *value = 0;
    if (argc > 0)
        napi_get_value_int32(env, argv[0], value);
    CALL(napi_wrap(env, self, value, count, NULL, NULL));
    return self;
}

static int32_t *counterOf(napi_env env, napi_value self)
{
    void *value = NULL;
    if (napi_unwrap(env, self, &value) != napi_ok) {
        napi_throw_error(env, NULL, "not a counter");
        return NULL;
    }
    return value;
}

static napi_value counterIncrement(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *value = counterOf(env, self);
    if (!value)
        return NULL;
    ++*value;
    return number(env, *value);
}

static napi_value counterGet(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *value = counterOf(env, self);
    return value ? number(env, *value) : NULL;
}

static napi_value counterSet(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *value = counterOf(env, self);
    if (value)
        CALL(napi_get_value_int32(env, argv[0], value));
    return NULL;
}

static napi_value describe(napi_env env, napi_callback_info info)
{
    ARGS(1);
    return text(env, data);
}

static napi_value wrapObject(napi_env env, napi_callback_info info)
{
    ARGS(2);
    int32_t *value = malloc(sizeof(*value));
    CALL(napi_get_value_int32(env, argv[1], value));
    napi_status status = napi_wrap(env, argv[0], value, count, NULL, NULL);
    if (status != napi_ok)
        free(value);
    return number(env, status);
}

static napi_value unwrapObject(napi_env env, napi_callback_info info)
{
    ARGS(1);
    void *value = NULL;
    napi_status status = napi_unwrap(env, argv[0], &value);
    return number(env, status == napi_ok ? *(int32_t *)value : -(int)status);
}

static napi_value removeWrap(napi_env env, napi_callback_info info)
{
    ARGS(1);
    void *value = NULL;
    napi_status status = napi_remove_wrap(env, argv[0], &value);
    if (status != napi_ok)
        return number(env, -(int)status);
    int32_t result = *(int32_t *)value;
    free(value);
    return number(env, result);
}

static napi_value newExternal(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *value = malloc(sizeof(*value));
    CALL(napi_get_value_int32(env, argv[0], value));
    napi_value result;
    CALL(napi_create_external(env, value, count, NULL, &result));
    return result;
}

static napi_value readExternal(napi_env env, napi_callback_info info)
{
    ARGS(1);
    void *value = NULL;
    napi_status status = napi_get_value_external(env, argv[0], &value);
    return number(env, status == napi_ok ? *(int32_t *)value : -(int)status);
}

static napi_ref refs[16];
static size_t ref_count;

static napi_value makeRef(napi_env env, napi_callback_info info)
{
    ARGS(2);
    uint32_t initial;
    CALL(napi_get_value_uint32(env, argv[1], &initial));
    CALL(napi_create_reference(env, argv[0], initial, &refs[ref_count]));
    return number(env, ref_count++);
}

static napi_ref refAt(napi_env env, napi_value index)
{
    uint32_t i = 0;
    napi_get_value_uint32(env, index, &i);
    return refs[i];
}

static napi_value refValue(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value result = NULL;
    CALL(napi_get_reference_value(env, refAt(env, argv[0]), &result));
    return result ? result : text(env, "gone");
}

static napi_value refRef(napi_env env, napi_callback_info info)
{
    ARGS(1);
    uint32_t result = 0;
    CALL(napi_reference_ref(env, refAt(env, argv[0]), &result));
    return number(env, result);
}

static napi_value refUnref(napi_env env, napi_callback_info info)
{
    ARGS(1);
    uint32_t result = 0;
    napi_status status = napi_reference_unref(env, refAt(env, argv[0]), &result);
    return number(env, status == napi_ok ? (double)result : -(double)status);
}

static napi_value deleteRef(napi_env env, napi_callback_info info)
{
    ARGS(1);
    CALL(napi_delete_reference(env, refAt(env, argv[0])));
    return NULL;
}

static napi_value addFinalizer(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *value = malloc(sizeof(*value));
    *value = 1;
    CALL(napi_add_finalizer(env, argv[0], value, count, NULL, NULL));
    return NULL;
}

static const napi_type_tag tags[] = { { 1, 2 }, { 0xfedcba9876543210ull, 0x0123456789abcdefull } };

static napi_value tag(napi_env env, napi_callback_info info)
{
    ARGS(2);
    uint32_t which;
    CALL(napi_get_value_uint32(env, argv[1], &which));
    return number(env, napi_type_tag_object(env, argv[0], &tags[which]));
}

static napi_value checkTag(napi_env env, napi_callback_info info)
{
    ARGS(2);
    uint32_t which;
    CALL(napi_get_value_uint32(env, argv[1], &which));
    bool matches = false;
    CALL(napi_check_object_type_tag(env, argv[0], &tags[which], &matches));
    return boolean(env, matches);
}

static napi_value makeArrayBuffer(napi_env env, napi_callback_info info)
{
    ARGS(1);
    uint32_t length;
    CALL(napi_get_value_uint32(env, argv[0], &length));
    void *bytes = NULL;
    napi_value result;
    CALL(napi_create_arraybuffer(env, length, &bytes, &result));
    for (uint32_t i = 0; i < length; i++)
        ((uint8_t *)bytes)[i] = i + 1;
    return result;
}

static napi_value viewOf(napi_env env, napi_callback_info info)
{
    ARGS(4);
    uint32_t type, offset, length;
    CALL(napi_get_value_uint32(env, argv[0], &type));
    CALL(napi_get_value_uint32(env, argv[2], &offset));
    CALL(napi_get_value_uint32(env, argv[3], &length));
    napi_value result;
    CALL(napi_create_typedarray(env, type, length, argv[1], offset, &result));
    return result;
}

static napi_value dataView(napi_env env, napi_callback_info info)
{
    ARGS(3);
    uint32_t offset, length;
    CALL(napi_get_value_uint32(env, argv[1], &offset));
    CALL(napi_get_value_uint32(env, argv[2], &length));
    napi_value result;
    CALL(napi_create_dataview(env, length, argv[0], offset, &result));
    return result;
}

static napi_value makeBuffer(napi_env env, napi_callback_info info)
{
    ARGS(1);
    uint32_t length;
    CALL(napi_get_value_uint32(env, argv[0], &length));
    void *bytes = NULL;
    napi_value result;
    CALL(napi_create_buffer(env, length, &bytes, &result));
    if (length)
        memset(bytes, 'x', length);
    return result;
}

static napi_value copyBuffer(napi_env env, napi_callback_info info)
{
    void *bytes = NULL;
    napi_value result;
    CALL(napi_create_buffer_copy(env, 5, "hello", &bytes, &result));
    return result;
}

static char external_bytes[] = "external";

static void count_external(napi_env env, void *data, void *hint)
{
    finalized++;
}

static napi_value externalBuffer(napi_env env, napi_callback_info info)
{
    ARGS(1);
    bool empty = false;
    CALL(napi_get_value_bool(env, argv[0], &empty));
    napi_value result;
    CALL(napi_create_external_buffer(env, empty ? 0 : 8, empty ? NULL : external_bytes, count_external, NULL, &result));
    return result;
}

static napi_value externalArrayBuffer(napi_env env, napi_callback_info info)
{
    napi_value result;
    CALL(napi_create_external_arraybuffer(env, external_bytes, 8, count_external, NULL, &result));
    return result;
}

static napi_value noBytes(napi_env env, napi_callback_info info)
{
    napi_value result;
    CALL(napi_create_external_arraybuffer(env, NULL, 0, count_external, NULL, &result));
    return result;
}

static napi_value tooManyWords(napi_env env, napi_callback_info info)
{
    uint64_t words[1] = { 0 };
    napi_value result;
    CALL(napi_create_bigint_words(env, 0, INT32_MAX, words, &result));
    return result;
}

static napi_value bufferFrom(napi_env env, napi_callback_info info)
{
    ARGS(3);
    uint32_t offset, length;
    CALL(napi_get_value_uint32(env, argv[1], &offset));
    CALL(napi_get_value_uint32(env, argv[2], &length));
    napi_value result;
    CALL(node_api_create_buffer_from_arraybuffer(env, argv[0], offset, length, &result));
    return result;
}

static napi_value kinds(napi_env env, napi_callback_info info)
{
    ARGS(1);
    bool is_buffer = false, is_typedarray = false, is_detached = false;
    CALL(napi_is_buffer(env, argv[0], &is_buffer));
    CALL(napi_is_typedarray(env, argv[0], &is_typedarray));
    CALL(napi_is_detached_arraybuffer(env, argv[0], &is_detached));
    napi_value items[] = { boolean(env, is_buffer), boolean(env, is_typedarray), boolean(env, is_detached) };
    return list(env, 3, items);
}

static napi_value detach(napi_env env, napi_callback_info info)
{
    ARGS(1);
    return number(env, napi_detach_arraybuffer(env, argv[0]));
}

static napi_value bigInt(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int64_t signed64 = 0;
    uint64_t unsigned64 = 0;
    bool signed_lossless = false, unsigned_lossless = false;
    napi_status status = napi_get_value_bigint_int64(env, argv[0], &signed64, &signed_lossless);
    if (status != napi_ok)
        return number(env, status);
    CALL(napi_get_value_bigint_uint64(env, argv[0], &unsigned64, &unsigned_lossless));
    napi_value items[4];
    CALL(napi_create_bigint_int64(env, signed64, &items[0]));
    items[1] = boolean(env, signed_lossless);
    CALL(napi_create_bigint_uint64(env, unsigned64, &items[2]));
    items[3] = boolean(env, unsigned_lossless);
    return list(env, 4, items);
}

static napi_value bigWords(napi_env env, napi_callback_info info)
{
    ARGS(2);
    size_t needed = 0;
    CALL(napi_get_value_bigint_words(env, argv[0], NULL, &needed, NULL));
    uint32_t capacity;
    CALL(napi_get_value_uint32(env, argv[1], &capacity));
    int sign = -1;
    uint64_t words[8] = { 0 };
    size_t count_of_words = capacity;
    CALL(napi_get_value_bigint_words(env, argv[0], &sign, &count_of_words, words));
    napi_value copy;
    CALL(napi_create_bigint_words(env, sign, count_of_words < capacity ? count_of_words : capacity, words, &copy));
    napi_value items[] = { number(env, needed), number(env, sign), number(env, count_of_words), copy };
    return list(env, 4, items);
}

static napi_value symbol(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_valuetype type;
    CALL(napi_typeof(env, argv[0], &type));
    napi_value result;
    CALL(napi_create_symbol(env, type == napi_undefined ? NULL : argv[0], &result));
    return result;
}

static napi_value symbolFor(napi_env env, napi_callback_info info)
{
    napi_value result;
    CALL(node_api_symbol_for(env, "lokma.h\xc3\xa9", NAPI_AUTO_LENGTH, &result));
    return result;
}

static napi_value dateValue(napi_env env, napi_callback_info info)
{
    ARGS(1);
    double value = 0;
    napi_status status = napi_get_date_value(env, argv[0], &value);
    return number(env, status == napi_ok ? value : -(int)status);
}

static napi_value runScript(napi_env env, napi_callback_info info)
{
    ARGS(1);
    napi_value result = NULL;
    napi_status status = napi_run_script(env, argv[0], &result);
    bool pending = false;
    CALL(napi_is_exception_pending(env, &pending));
    napi_value error = undefined(env);
    if (pending)
        CALL(napi_get_and_clear_last_exception(env, &error));
    napi_value items[] = { number(env, status), result ? result : undefined(env), error };
    return list(env, 3, items);
}

static napi_value seal(napi_env env, napi_callback_info info)
{
    ARGS(2);
    bool freeze = false;
    CALL(napi_get_value_bool(env, argv[1], &freeze));
    CALL(freeze ? napi_object_freeze(env, argv[0]) : napi_object_seal(env, argv[0]));
    return argv[0];
}

static napi_value scopes(napi_env env, napi_callback_info info)
{
    napi_handle_scope scope;
    for (int i = 0; i < 1000; i++) {
        CALL(napi_open_handle_scope(env, &scope));
        napi_value ignored = object(env);
        (void)ignored;
        CALL(napi_close_handle_scope(env, scope));
    }
    napi_escapable_handle_scope escapable;
    CALL(napi_open_escapable_handle_scope(env, &escapable));
    napi_value inner = object(env), outer;
    put(env, inner, "kept", number(env, 1));
    CALL(napi_escape_handle(env, escapable, inner, &outer));
    napi_value again;
    napi_status second = napi_escape_handle(env, escapable, inner, &again);
    CALL(napi_close_escapable_handle_scope(env, escapable));
    put(env, outer, "second", number(env, second));
    return outer;
}

static int32_t instance_value;

static napi_value instanceData(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t *stored = NULL;
    CALL(napi_get_instance_data(env, (void **)&stored));
    CALL(napi_get_value_int32(env, argv[0], &instance_value));
    CALL(napi_set_instance_data(env, &instance_value, NULL, NULL));
    return number(env, stored ? *stored : -1);
}

static napi_value adjustMemory(napi_env env, napi_callback_info info)
{
    ARGS(1);
    int32_t change;
    CALL(napi_get_value_int32(env, argv[0], &change));
    int64_t total = 0;
    CALL(napi_adjust_external_memory(env, change, &total));
    return number(env, (double)total);
}

static napi_value fileName(napi_env env, napi_callback_info info)
{
    const char *result = NULL;
    CALL(node_api_get_module_file_name(env, &result));
    return text(env, result);
}

static char hook_log[64];

static void hook(void *data)
{
    strcat(hook_log, data);
}

static void async_hook(napi_async_cleanup_hook_handle handle, void *data)
{
    strcat(hook_log, data);
    napi_remove_async_cleanup_hook(handle);
}

__attribute__((visibility("default"))) const char *napi_test_hook_log(void)
{
    return hook_log;
}

static napi_value addHooks(napi_env env, napi_callback_info info)
{
    CALL(napi_add_env_cleanup_hook(env, hook, "a"));
    CALL(napi_add_env_cleanup_hook(env, hook, "b"));
    CALL(napi_add_env_cleanup_hook(env, hook, "c"));
    CALL(napi_remove_env_cleanup_hook(env, hook, "b"));
    CALL(napi_add_async_cleanup_hook(env, async_hook, "d", NULL));
    return NULL;
}

#define FUNCTION(name) { #name, NULL, name, NULL, NULL, NULL, napi_default_method, NULL }

NAPI_MODULE_INIT()
{
    napi_property_descriptor functions[] = {
        FUNCTION(echo),
        FUNCTION(argumentsOf),
        FUNCTION(typeOf),
        FUNCTION(numbers),
        FUNCTION(stringLength),
        FUNCTION(stringInto),
        FUNCTION(makeObject),
        FUNCTION(readProperty),
        FUNCTION(readElement),
        FUNCTION(namedProperty),
        FUNCTION(deleteProperty),
        FUNCTION(propertyNames),
        FUNCTION(allPropertyNames),
        FUNCTION(call),
        FUNCTION(callAndLetThrow),
        FUNCTION(construct),
        FUNCTION(instanceOf),
        FUNCTION(throwError),
        FUNCTION(createError),
        FUNCTION(coerce),
        FUNCTION(lastError),
        FUNCTION(finalizedCount),
        FUNCTION(wrapObject),
        FUNCTION(unwrapObject),
        FUNCTION(removeWrap),
        FUNCTION(newExternal),
        FUNCTION(readExternal),
        FUNCTION(makeRef),
        FUNCTION(refValue),
        FUNCTION(refRef),
        FUNCTION(refUnref),
        FUNCTION(deleteRef),
        FUNCTION(addFinalizer),
        FUNCTION(tag),
        FUNCTION(checkTag),
        FUNCTION(makeArrayBuffer),
        FUNCTION(viewOf),
        FUNCTION(dataView),
        FUNCTION(makeBuffer),
        FUNCTION(copyBuffer),
        FUNCTION(externalBuffer),
        FUNCTION(externalArrayBuffer),
        FUNCTION(noBytes),
        FUNCTION(tooManyWords),
        FUNCTION(bufferFrom),
        FUNCTION(kinds),
        FUNCTION(detach),
        FUNCTION(bigInt),
        FUNCTION(bigWords),
        FUNCTION(symbol),
        FUNCTION(symbolFor),
        FUNCTION(dateValue),
        FUNCTION(runScript),
        FUNCTION(seal),
        FUNCTION(scopes),
        FUNCTION(instanceData),
        FUNCTION(adjustMemory),
        FUNCTION(fileName),
        FUNCTION(addHooks),
        { "version", NULL, NULL, NULL, NULL, number(env, 10), napi_enumerable, NULL },
    };
    CALL(napi_define_properties(env, exports, sizeof(functions) / sizeof(functions[0]), functions));
    napi_property_descriptor members[] = {
        { "increment", NULL, counterIncrement, NULL, NULL, NULL, napi_default_method, NULL },
        { "value", NULL, NULL, counterGet, counterSet, NULL, napi_configurable, NULL },
        { "describe", NULL, describe, NULL, NULL, NULL, napi_static | napi_default_method, "a counter" },
        { "start", NULL, NULL, NULL, NULL, number(env, 0), napi_static | napi_enumerable, NULL },
    };
    napi_value counter;
    CALL(napi_define_class(env, "Counter", NAPI_AUTO_LENGTH, counterConstruct, NULL, 4, members, &counter));
    CALL(napi_set_named_property(env, exports, "Counter", counter));
    napi_value plain;
    CALL(napi_create_function(env, "plain", NAPI_AUTO_LENGTH, echo, NULL, &plain));
    CALL(napi_set_named_property(env, exports, "plain", plain));
    return exports;
}
