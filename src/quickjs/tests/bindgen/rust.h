/// `src/jsc/bindgen_test.rs` and what `bun_jsc::bindgen` does around it, in C: the functions that the generated Rust
/// exports for `src/jsc/bindgen_test.bind.ts`.

static LkValue rust_number(double number)
{
    return lk_peek(JS_NewNumber(ctx, number));
}

static LkValue rust_own(JSValue value)
{
    return lk_own(ctx, value);
}

static LkValue rust_text(const void *bytes, size_t length)
{
    return rust_own(lk_new_utf8(ctx, bytes, length));
}

static LkValue rust_take(DynBuf *text)
{
    if (dbuf_error(text))
        abort();
    LkValue made = rust_text(text->buf, text->size);
    dbuf_free(text);
    return made;
}

static LkValue rust_format(const char *format, ...)
{
    DynBuf text;
    dbuf_init(&text);
    va_list arguments, again;
    va_start(arguments, format);
    va_copy(again, arguments);
    int length = vsnprintf(NULL, 0, format, arguments);
    if (dbuf_claim(&text, (size_t)length + 1))
        abort();
    vsnprintf((char *)text.buf, (size_t)length + 1, format, again);
    text.size = length;
    va_end(again);
    va_end(arguments);
    return rust_take(&text);
}

static LkValue rust_text_after(const char *before, BindgenBytes bytes)
{
    size_t length = strlen(before);
    char *text = malloc(length + bytes.length + 1);
    memcpy(text, before, length);
    memcpy(text + length, bytes.data, bytes.length);
    LkValue made = rust_text(text, length + bytes.length);
    free(text);
    return made;
}

static LkValue rust_array(const LkValue *values, size_t count)
{
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < count; i++)
        JS_DefinePropertyValueUint32(ctx, array, i, lk_dup(values[i]), JS_PROP_C_W_E);
    return rust_own(array);
}

static LkValue rust_numbers(const uint8_t *bytes, size_t count)
{
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < count; i++)
        JS_DefinePropertyValueUint32(ctx, array, i, JS_NewInt32(ctx, bytes[i]), JS_PROP_C_W_E);
    return rust_own(array);
}

/// `to_js::object`: the names are at `first` in the table. LK_EMPTY is a member that is absent.
static LkValue rust_object(JSValue object, const char *const *names, const LkValue *values, size_t count)
{
    for (size_t i = 0; i < count; i++)
        if (values[i] != LK_EMPTY)
            JS_DefinePropertyValueStr(ctx, object, names[i], lk_dup(values[i]), JS_PROP_C_W_E);
    return rust_own(object);
}

static LkValue rust_adopted(LkStringImpl *string)
{
    bool is_8_bit = string->hash_and_flags & LK_IMPL_8_BIT;
    JSValue text = is_8_bit ? lk_new_latin1(ctx, string->characters, string->length) : lk_new_utf16(ctx, string->characters, string->length);
    lk_impl_deref(string);
    return rust_own(text);
}

static LkValue rust_call(LkValue function, LkValue this_value, uint32_t argc, const LkValue *argv)
{
    return lk_call(ctx, function, this_value, argc, argv);
}

static uint32_t rust_sum(BindgenBytes bytes)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < bytes.length; i++)
        sum += bytes.data[i];
    return sum;
}

/// `{}` of a `f64`, and `{:?}` if `is_debug`: the shortest digits that read back as the same number.
static void rust_put_double(DynBuf *text, double number, bool is_debug)
{
    if (isnan(number) || isinf(number)) {
        dbuf_putstr(text, isnan(number) ? "NaN" : number < 0 ? "-inf" : "inf");
        return;
    }
    double magnitude = fabs(number);
    bool has_exponent = is_debug && magnitude != 0 && (magnitude < 1e-5 || magnitude >= 1e16);
    int flags = JS_DTOA_FORMAT_FREE | JS_DTOA_MINUS_ZERO | (has_exponent ? JS_DTOA_EXP_ENABLED : JS_DTOA_EXP_DISABLED);
    JSDTOATempMem memory;
    char *digits = malloc(js_dtoa_max_len(number, 10, 0, flags) + 1);
    js_dtoa(digits, number, 10, 0, flags, &memory);
    for (const char *digit = digits; *digit; digit++)
        if (*digit != '+')
            dbuf_putc(text, *digit);
    if (is_debug && !has_exponent && !strchr(digits, '.'))
        dbuf_putstr(text, ".0");
    free(digits);
}

static LkValue rust_doubles(const char *before, const double *numbers, size_t count)
{
    DynBuf text;
    dbuf_init(&text);
    dbuf_putstr(&text, before);
    for (size_t i = 0; i < count; i++) {
        dbuf_putc(&text, ' ');
        rust_put_double(&text, numbers[i], false);
    }
    return rust_take(&text);
}

/// `{:?}` of a `Vec<f64>`.
static LkValue rust_list(const double *numbers, size_t count)
{
    DynBuf text;
    dbuf_init(&text);
    dbuf_putstr(&text, "list [");
    for (size_t i = 0; i < count; i++) {
        dbuf_putstr(&text, i ? ", " : "");
        rust_put_double(&text, numbers[i], true);
    }
    dbuf_putc(&text, ']');
    return rust_take(&text);
}

static int32_t rust_wrapping_add(int32_t a, int32_t b)
{
    return (int32_t)((uint32_t)a + (uint32_t)b);
}

static int32_t rust_wrapping_mul(int32_t a, int32_t b)
{
    return (int32_t)((uint32_t)a * (uint32_t)b);
}

#define RUST(name, ...) LkValue Bun__Bindgen__BindgenTest__##name(JSContext *realm, ##__VA_ARGS__)
#define RUST_VALUE(name) LkValue Bun__Bindgen__BindgenTest__##name(JSContext *realm)

RUST(add, int32_t a, int32_t b)
{
    int32_t sum;
    if (__builtin_add_overflow(a, b, &sum)) {
        JS_ThrowPlainError(ctx, "Integer overflow while adding");
        return LK_EMPTY;
    }
    return rust_number(sum);
}

RUST(requiredAndOptionalArg, bool a, BindgenOptional_uint64_t b, int32_t c, BindgenOptional_uint8_t d)
{
    if (!b.tag)
        return rust_number(123456 + c + (d.tag ? d.data.some : 0));
    uint64_t inner = (b.data.some + (uint64_t)llabs((long long)c)) * (d.tag ? d.data.some : 1);
    int32_t result = (int32_t)(inner & ((1ull << 53) - 1));
    return rust_number(a ? (int32_t)-(uint32_t)result : result);
}

RUST(utf8Echo, BindgenBytes text) { return rust_text(text.data, text.length); }
RUST(utf8EchoLoose, BindgenBytes text) { return rust_text(text.data, text.length); }
RUST(utf8Optional, BindgenBytes text) { return text.data ? rust_text(text.data, text.length) : LK_NULL; }
RUST(utf8Owned, LkStringImpl *text) { return rust_adopted(text); }
RUST(stringEcho, LkStringImpl *text) { return rust_adopted(text); }
RUST(stringOrObjectEcho, LkStringImpl *text) { return rust_adopted(text); }
RUST(keptString, LkStringImpl *text) { return rust_adopted(text); }
RUST(stringViewEcho, EncodedSlice text) { return rust_own(lk_from_slice(ctx, text)); }
RUST(stringViewCloneOutlivesBytes, BindgenBytes text) { return rust_text(text.data, text.length); }
RUST(stringOrObjectViewEcho, BindgenOptional_EncodedSlice *text) { return text->tag ? rust_own(lk_from_slice(ctx, text->data.some)) : LK_UNDEFINED; }
RUST(latin1, BindgenBytes bytes) { return rust_own(lk_new_latin1(ctx, bytes.data, bytes.length)); }

RUST(stringLength, LkStringImpl *text)
{
    uint32_t length = text->length;
    lk_impl_deref(text);
    return rust_number(length);
}

RUST(expectedByNode, LkStringImpl *text, BindgenBytes data, bool flag)
{
    size_t length = text->length + (data.data ? data.length : 0) + flag;
    lk_impl_deref(text);
    return rust_number(length);
}

RUST(expectedMessage, BindgenBytes data, ExternTestFlag options, ExternTestFlag more) { return rust_number(data.length + options.flag + more.flag); }
RUST(looseLocalEcho, LkValue text) { return text; }
RUST(usvLocalEcho, LkValue text) { return text; }
RUST(isSameAtom, LkValue a, LkValue b) { return lk_bool(a == b); }

static LkValue rust_enumeration_value(const char *text)
{
    LkValue atom;
    return bindgen_to_local_string(ctx, rust_text(text, strlen(text)), NULL, BINDGEN_ATOM, &atom) ? atom : LK_EMPTY;
}

RUST(isBlue, LkValue name) { return lk_bool(name == rust_enumeration_value("blue")); }

static const char *const rust_colors[] = { "red", "green", "blue" };

RUST(nextColor, uint32_t color) { return rust_enumeration_value(rust_colors[(color + 1) % 3]); }
RUST(bracketEcho, uint32_t bracket) { return rust_enumeration_value((const char *const[]){ "rgb", "[rgb]", "{rgb}" }[bracket]); }

RUST(optionsEcho, ExternTestOptions *options)
{
    static const char *const names[] = { "count", "flag", "name", "color", "ratio", "payload", "renamed" };
    const LkValue values[] = {
        rust_number(options->count),
        lk_bool(options->flag),
        options->name.data ? rust_text(options->name.data, options->name.length) : LK_EMPTY,
        rust_enumeration_value(rust_colors[options->color]),
        options->ratio.tag ? rust_number(options->ratio.data.some) : LK_NULL,
        options->payload,
        options->renamed.tag ? rust_number(options->renamed.data.some) : LK_EMPTY,
    };
    return rust_object(JS_NewObject(ctx), names, values, 7);
}

typedef struct RustWords {
    size_t count;
    BindgenBytes words[];
} RustWords;

static RustWords *rust_words(BindgenBytes text)
{
    RustWords *found = calloc(1, sizeof(*found) + sizeof(*found->words) * (text.length / 2 + 1));
    for (size_t i = 0; i < text.length;) {
        while (i < text.length && text.data[i] == ' ')
            i++;
        size_t start = i;
        while (i < text.length && text.data[i] != ' ')
            i++;
        if (i > start)
            found->words[found->count++] = (BindgenBytes){ text.data + start, i - start };
    }
    return found;
}

static LkValue rust_words_array(BindgenBytes text)
{
    RustWords *found = rust_words(text);
    JSValue array = JS_NewArray(ctx);
    for (size_t i = 0; i < found->count; i++)
        JS_DefinePropertyValueUint32(ctx, array, i, lk_new_utf8(ctx, (const char *)found->words[i].data, found->words[i].length), JS_PROP_C_W_E);
    free(found);
    return rust_own(array);
}

RUST(words, BindgenBytes text) { return rust_words_array(text); }

RUST(names, BindgenBytes text)
{
    static const char *const names[] = { "first", "nickname", "all" };
    RustWords *found = rust_words(text);
    const LkValue values[] = {
        found->count > 0 ? rust_text(found->words[0].data, found->words[0].length) : rust_text("", 0),
        found->count > 1 ? rust_text(found->words[1].data, found->words[1].length) : LK_NULL,
        rust_words_array(text),
    };
    free(found);
    return rust_object(JS_NewObject(ctx), names, values, 3);
}

RUST(positions, BindgenBytes text)
{
    RustWords *found = rust_words(text);
    JSValue record = JS_NewObject(ctx);
    for (size_t i = 0; i < found->count; i++) {
        JSAtom name = JS_NewAtomLen(ctx, (const char *)found->words[i].data, found->words[i].length);
        JS_DefinePropertyValue(ctx, record, name, JS_NewInt32(ctx, i), JS_PROP_C_W_E);
        JS_FreeAtom(ctx, name);
    }
    free(found);
    return rust_own(record);
}

RUST(bare, uint32_t id) { return rust_object(JS_NewObjectProto(ctx, JS_NULL), (const char *const[]){ "id" }, (const LkValue[]){ rust_number(id) }, 1); }
RUST(dateOf, double time) { return rust_own(JS_NewDate(ctx, time)); }

RUST(textOrBytes, BindgenBytes text, uint8_t as)
{
    if (as == 0)
        return rust_text(text.data, text.length);
    return as == 1 ? rust_own(JS_NewUint8ArrayCopy(ctx, text.data, text.length)) : LK_NULL;
}

RUST(describeValue, ExternTestValue *value)
{
    switch (value->tag) {
    case 0:
        return rust_format("number %g", value->data.number);
    case 1:
        return rust_format("flag %s", value->data.flag ? "true" : "false");
    case 2:
        return rust_text_after("text ", value->data.text);
    default: {
        DynBuf text;
        dbuf_init(&text);
        dbuf_putstr(&text, "list [");
        const int32_t *numbers = value->data.list.data;
        for (uint32_t i = 0; i < value->data.list.length; i++)
            dbuf_printf(&text, "%s%d", i ? ", " : "", numbers[i]);
        dbuf_putc(&text, ']');
        free(value->data.list.data);
        return rust_take(&text);
    }
    }
}

typedef struct RustLabel {
    char *bytes;
    size_t length;
} RustLabel;

static void rust_label_set(RustLabel *label, BindgenBytes value)
{
    free(label->bytes);
    label->length = value.length;
    label->bytes = malloc(value.length ? value.length : 1);
    if (value.length)
        memcpy(label->bytes, value.data, value.length);
}

static LkValue rust_label_get(const RustLabel *label)
{
    return rust_text(label->length ? label->bytes : "", label->length);
}

typedef struct TestCounter {
    int32_t count;
    RustLabel label;
} TestCounter;
typedef struct TestToken {
    uint32_t id;
} TestToken;

#define PAYLOAD(type, self) ((type *)bindgen_payload(self, &bindgen_class_##type))
#define FIELD(type, index) (bindgen_class_##type.fields_offset + 8 * (index))
/// `JsWrapper::create_with_structure`: the object is made, then its struct is written.
#define CREATE(type, prototype, ...) CREATE_IN(ctx, type, prototype, __VA_ARGS__)
#define CREATE_IN(realm, type, prototype, ...)                                             \
    ({                                                                                     \
        LkValue made = Bun__Bindgen__##type##__create(realm, prototype);                   \
        *(type *)((char *)Bun__Bindgen__cellMemory(made) + bindgen_class_##type.payload_offset) = (type)__VA_ARGS__; \
        made;                                                                              \
    })

RUST(describeAnything, ExternTestAnything *value)
{
    switch (value->tag) {
    case 0:
        return rust_format("nothing");
    case 1:
        return rust_format("flag %s", value->data.flag ? "true" : "false");
    case 2:
        return rust_format("integer %d", value->data.integer);
    case 3: {
        LkValue text = rust_adopted(value->data.text);
        BindgenBytes bytes;
        bindgen_to_utf8(ctx, text, NULL, BINDGEN_STRICT, &bytes);
        return rust_text_after("text ", bytes);
    }
    case 4: {
        size_t length = stand_in_buffer_length(value->data.bytes);
        JSC__ArrayBuffer__deref(value->data.bytes);
        return rust_format("bytes %zu", length);
    }
    case 5:
        Blob__deref(value->data.blob);
        return rust_format("blob");
    case 6:
        return rust_format("counter %d", PAYLOAD(TestCounter, value->data.counter)->count);
    case 7:
        return rust_format("token %u", PAYLOAD(TestToken, value->data.token)->id);
    case 8: {
        LkValue text = rust_list(value->data.list.data, value->data.list.length);
        free(value->data.list.data);
        return text;
    }
    default:
        return rust_format("options %d", value->data.options.count);
    }
}

RUST(describeDefaults, ExternTestOuter *options)
{
    DynBuf text;
    dbuf_init(&text);
    dbuf_putstr(&text, "inner: ");
    if (options->inner.tag) {
        ExternTestInner *it = &options->inner.data.some;
        dbuf_printf(&text, "a=%s b=%d name=", it->a ? "true" : "false", it->b);
        dbuf_put(&text, it->name.data, it->name.length);
    } else {
        dbuf_putstr(&text, "none");
    }
    const char *choice = options->choice.tag == 0 ? "none" : options->choice.data.flag ? "true" : "false";
    dbuf_printf(&text, "; value: %s; choice: %s; rest: ", options->value == LK_UNDEFINED ? "undefined" : "given", choice);
    if (options->rest.tag == 0) {
        dbuf_putstr(&text, (const char *const[]){ "Red", "Green", "Blue" }[options->rest.data.color]);
    } else if (options->rest.tag == 1) {
        BindgenBytes bytes = Bun__Bindgen__bytesOfBlobOrBuffer(options->rest.data.bytes);
        dbuf_putc(&text, '[');
        for (size_t i = 0; i < bytes.length; i++)
            dbuf_printf(&text, "%s%d", i ? ", " : "", bytes.data[i]);
        dbuf_putc(&text, ']');
    } else {
        dbuf_putstr(&text, options->rest.data.rest == LK_UNDEFINED ? "undefined" : "given");
    }
    return rust_take(&text);
}

RUST(overloaded1, BindgenBytes text, uint32_t times)
{
    DynBuf result;
    dbuf_init(&result);
    dbuf_putstr(&result, "text times ");
    for (uint32_t i = 0; i < times; i++)
        dbuf_put(&result, text.data, text.length);
    return rust_take(&result);
}

static LkValue rust_text_upper(BindgenBytes text, bool upper)
{
    DynBuf result;
    dbuf_init(&result);
    dbuf_putstr(&result, "text upper ");
    for (size_t i = 0; i < text.length; i++)
        dbuf_putc(&result, upper && text.data[i] >= 'a' && text.data[i] <= 'z' ? text.data[i] - 32 : text.data[i]);
    return rust_take(&result);
}

RUST(overloaded2, BindgenBytes text, bool upper) { return rust_text_upper(text, upper); }
RUST(requiredOverloaded1, BindgenBytes text, bool upper) { return rust_text_upper(text, upper); }
RUST(overloaded3, double number) { return rust_doubles("number", &number, 1); }
RUST(requiredOverloaded2, double number) { return rust_doubles("number", &number, 1); }
RUST(overloaded4, double a, double b) { return rust_doubles("two numbers", (const double[]){ a, b }, 2); }
RUST(requiredPair, double a, double b) { return rust_doubles("two numbers", (const double[]){ a, b }, 2); }

RUST(overloaded5, BindgenVector list)
{
    LkValue text = rust_list(list.data, list.length);
    free(list.data);
    return text;
}

RUST(overloaded6, LkValue counter) { return rust_format("counter %d", PAYLOAD(TestCounter, counter)->count); }

RUST(sumArray, BindgenVector numbers)
{
    double sum = 0;
    for (uint32_t i = 0; i < numbers.length; i++)
        sum += ((int32_t *)numbers.data)[i];
    free(numbers.data);
    return rust_number(sum);
}

RUST(range, uint32_t length)
{
    JSValue array = JS_NewArray(ctx);
    for (uint32_t i = 0; i < length; i++)
        JS_DefinePropertyValueUint32(ctx, array, i, JS_NewInt32(ctx, i), JS_PROP_C_W_E);
    return rust_own(array);
}

RUST(sumBytes, BindgenBytes bytes) { return rust_number(rust_sum(bytes)); }
RUST(sumBytesThenText, BindgenBytes bytes, BindgenBytes text) { return rust_number(rust_sum(bytes) + rust_sum(text)); }
RUST(sumBytesIfAny, BindgenBytes bytes, BindgenBytes text) { return rust_number(bytes.data ? (double)rust_sum(bytes) : -1); }

RUST(sumBeforeAndAfterCallback, LkValue buffer, LkValue callback)
{
    uint32_t before = rust_sum(Bun__Bindgen__bytesOfBlobOrBuffer(buffer));
    if (rust_call(callback, LK_UNDEFINED, 0, NULL) == LK_EMPTY)
        return LK_EMPTY;
    return rust_array((const LkValue[]){ rust_number(before), rust_number(rust_sum(Bun__Bindgen__bytesOfBlobOrBuffer(buffer))) }, 2);
}

RUST(fillBuffer, LkValue buffer, uint8_t value)
{
    BindgenBytes bytes = Bun__Bindgen__bytesOfBlobOrBuffer(buffer);
    if (bytes.length)
        memset((void *)bytes.data, value, bytes.length);
    return rust_number(bytes.length);
}

RUST(callOr, LkValue callback, LkValue fallback) { return callback == LK_EMPTY ? fallback : rust_call(callback, LK_UNDEFINED, 0, NULL); }

#define BYTES_OF(name) \
    RUST(name, BindgenBytes data) { return rust_numbers(data.data, data.length); }
BYTES_OF(bytesOf)
BYTES_OF(bytesOfString)
BYTES_OF(bytesOfRefusingStringObject)
BYTES_OF(bytesOfBufferOrBlob)
BYTES_OF(bytesOfOrToString)
BYTES_OF(bytesOfRefusingUndefined)

RUST(bytesOfThen, BindgenBytes data, double after) { return rust_numbers(data.data, data.length); }
RUST(bytesOfThenCopyingShared, BindgenBytes data, double after) { return rust_numbers(data.data, data.length); }
RUST(bytesOfAreSameMemory, BindgenBytes data, BindgenBytes again) { return lk_bool(data.data == again.data && data.length == again.length); }
RUST(bytesOfAreSameMemoryCopyingShared, BindgenBytes data, BindgenBytes again) { return lk_bool(data.data == again.data && data.length == again.length); }

/// `StringOrJsBytes::into_vec` and `PinnedBytes`: a string as UTF-8, else the bytes of the argument.
static LkValue rust_string_or_bytes(BindgenWithValue_LkStringImplPointer data)
{
    BindgenBytes bytes;
    if (data.converted)
        bindgen_to_utf8(ctx, rust_adopted(data.converted), NULL, BINDGEN_STRICT, &bytes);
    else
        bytes = Bun__Bindgen__bytesOfBlobOrBuffer(data.value);
    return rust_numbers(bytes.data, bytes.length);
}

RUST(bytesOfThenCopied, BindgenWithValue_LkStringImplPointer data, double after) { return rust_string_or_bytes(data); }

static BindgenBytes rust_handle_bytes(const BindgenWithValue_BindgenBytes *data)
{
    return data->converted.data ? data->converted : Bun__Bindgen__bytesOfBlobOrBuffer(data->value);
}

static LkValue rust_before_and_after(const BindgenWithValue_BindgenBytes *data, LkValue callback)
{
    BindgenBytes before = rust_handle_bytes(data);
    LkValue first = rust_numbers(before.data, before.length);
    if (rust_call(callback, LK_UNDEFINED, 0, NULL) == LK_EMPTY)
        return LK_EMPTY;
    BindgenBytes after = rust_handle_bytes(data);
    return rust_array((const LkValue[]){ first, rust_numbers(after.data, after.length) }, 2);
}

RUST(bytesBeforeAndAfterCallback, BindgenWithValue_BindgenBytes *data, LkValue callback) { return rust_before_and_after(data, callback); }
RUST(bytesBeforeAndAfterCallbackCopyingShared, BindgenWithValue_BindgenBytes *data, LkValue callback) { return rust_before_and_after(data, callback); }

RUST(pinnedBytesAfterCallback, BindgenWithValue_LkStringImplPointer data, LkValue callback)
{
    if (rust_call(callback, LK_UNDEFINED, 0, NULL) == LK_EMPTY) {
        bindgen_release_string(data.converted);
        return LK_EMPTY;
    }
    return rust_string_or_bytes(data);
}

RUST(stringAsIsOrBytes, BindgenWithValue_LkStringImplPointer data)
{
    LkStringImpl *text = data.converted;
    BindgenBytes bytes = text ? (BindgenBytes){ text->characters, text->length } : Bun__Bindgen__bytesOfBlobOrBuffer(data.value);
    uint8_t kind = 0;
    if (text) {
        kind = text->hash_and_flags & LK_IMPL_8_BIT ? 1 : 2;
        bytes.length *= kind;
    }
    uint8_t *result = malloc(bytes.length + 1);
    result[0] = kind;
    memcpy(result + 1, bytes.data, bytes.length);
    LkValue made = rust_numbers(result, bytes.length + 1);
    free(result);
    bindgen_release_string(text);
    return made;
}

RUST(stringAsIsOrBytesIfAny, BindgenWithValue_LkStringImplPointer data)
{
    return bindgen_is_nullish(data.value) ? LK_NULL : Bun__Bindgen__BindgenTest__stringAsIsOrBytes(realm, data);
}

RUST(presentUnlessEmptyString, BindgenOptional_double number, LkValue value) { return rust_array((const LkValue[]){ lk_bool(number.tag), lk_bool(value != LK_EMPTY) }, 2); }
RUST(asBigInt, uint64_t value) { return rust_own(JS_NewBigUint64(ctx, value)); }

RUST(fail, uint32_t how, LkValue value)
{
    switch (how) {
    case 0:
        JS_ThrowTypeError(ctx, "a type error");
        break;
    case 1:
        JS_ThrowRangeError(ctx, "a range error");
        break;
    case 2:
        JS_ThrowPlainError(ctx, "an error");
        break;
    case 3:
        stand_in_throw(LK_ERR_INVALID_ARG_VALUE, "an error with a code");
        break;
    case 4: {
        JSValue error = JS_NewError(ctx);
        JS_SetPropertyStr(ctx, error, "code", JS_NewString(ctx, "ENOENT"));
        JS_SetPropertyStr(ctx, error, "syscall", JS_NewString(ctx, "open"));
        JS_Throw(ctx, error);
        break;
    }
    case 5:
        JS_ThrowRangeError(ctx, "Out of memory");
        break;
    default:
        JS_Throw(ctx, lk_dup(value));
    }
    return LK_EMPTY;
}

static int alive_counters;

const size_t Bun__Bindgen__TestCounter__structSize = sizeof(TestCounter);

void Bun__Bindgen__TestCounterClass__finalize(void *payload)
{
    alive_counters--;
    free(((TestCounter *)payload)->label.bytes);
}

static LkValue rust_counter(LkValue prototype, int32_t start)
{
    alive_counters++;
    return CREATE(TestCounter, prototype, { start, { NULL, 0 } });
}

LkValue Bun__Bindgen__TestCounterClass__construct(JSContext *realm, LkValue prototype, int32_t start)
{
    if (start < 0) {
        JS_ThrowRangeError(ctx, "start must not be negative");
        return LK_EMPTY;
    }
    return rust_counter(prototype, start);
}

LkValue Bun__Bindgen__TestCounterClass__starting(JSContext *realm, int32_t at) { return rust_counter(LK_EMPTY, at); }
LkValue Bun__Bindgen__TestCounterClass__alive(JSContext *realm) { return rust_number(alive_counters); }
LkValue Bun__Bindgen__TestCounterClassGetter__count(JSContext *realm, LkValue self, const void *name) { return rust_number(alive_counters); }

LkValue Bun__Bindgen__TestCounterClassGetter__limit(JSContext *realm, LkValue self, const void *name)
{
    JS_ThrowRangeError(ctx, "there is no limit");
    return LK_EMPTY;
}

LkValue Bun__Bindgen__TestCounterPrototypeGetter__count(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestCounter, self)->count); }
LkValue Bun__Bindgen__TestCounterPrototypeGetter__label(JSContext *realm, LkValue self)
{
    return rust_label_get(&PAYLOAD(TestCounter, self)->label);
}

bool Bun__Bindgen__TestCounterPrototypeSetter__label(JSContext *realm, LkValue self, BindgenBytes value)
{
    rust_label_set(&PAYLOAD(TestCounter, self)->label, value);
    return true;
}

LkValue Bun__Bindgen__TestCounterPrototypeGetter__tag(JSContext *realm, LkValue self) { return rust_array((const LkValue[]){ rust_number(PAYLOAD(TestCounter, self)->count) }, 1); }
LkValue Bun__Bindgen__TestCounterPrototypeGetter__sameTag(JSContext *realm, LkValue self) { return Bun__Bindgen__TestCounterPrototypeGetter__tag(realm, self); }

LkValue Bun__Bindgen__TestCounterPrototype__increment(JSContext *realm, LkValue self, int32_t by)
{
    TestCounter *counter = PAYLOAD(TestCounter, self);
    counter->count = rust_wrapping_add(counter->count, by);
    return rust_number(counter->count);
}

LkValue Bun__Bindgen__TestCounterPrototype__add1(JSContext *realm, LkValue self, BindgenBytes text, int32_t times) { return Bun__Bindgen__TestCounterPrototype__increment(realm, self, rust_wrapping_mul(text.length, times)); }
LkValue Bun__Bindgen__TestCounterPrototype__add2(JSContext *realm, LkValue self, int32_t by) { return Bun__Bindgen__TestCounterPrototype__increment(realm, self, by); }
LkValue Bun__Bindgen__TestCounterPrototype__plus(JSContext *realm, LkValue self, LkValue other) { return rust_number(rust_wrapping_add(PAYLOAD(TestCounter, self)->count, PAYLOAD(TestCounter, other)->count)); }

LkValue Bun__Bindgen__TestCounterPrototype__forgetTag(JSContext *realm, LkValue self)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestCounter, 1), LK_EMPTY);
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestCounterPrototype__listen(JSContext *realm, LkValue self, LkValue listener)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestCounter, 0), listener);
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestCounterPrototype__notify(JSContext *realm, LkValue self)
{
    LkValue listener = Bun__Bindgen__internalField(self, FIELD(TestCounter, 0));
    if (listener != LK_EMPTY && bindgen_is_callable(listener) && rust_call(listener, self, 0, NULL) == LK_EMPTY)
        return LK_EMPTY;
    return rust_number(PAYLOAD(TestCounter, self)->count);
}

RUST(counterWithValue, BindgenWithValue_LkValue counter)
{
    TestCounter *counted = PAYLOAD(TestCounter, counter.converted);
    counted->count = rust_wrapping_add(counted->count, 1);
    return counter.value;
}

typedef struct TestMutates {
    int32_t count;
    RustLabel label;
} TestMutates;

const size_t Bun__Bindgen__TestMutates__structSize = sizeof(TestMutates);
void Bun__Bindgen__TestMutatesClass__finalize(void *payload) { free(((TestMutates *)payload)->label.bytes); }
LkValue Bun__Bindgen__TestMutatesClass__construct(JSContext *realm, LkValue prototype, int32_t count) { return CREATE(TestMutates, prototype, { count, { NULL, 0 } }); }
LkValue Bun__Bindgen__TestMutatesPrototypeGetter__count(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestMutates, self)->count); }
LkValue Bun__Bindgen__TestMutatesPrototypeGetter__label(JSContext *realm, LkValue self) { return rust_label_get(&PAYLOAD(TestMutates, self)->label); }
LkValue Bun__Bindgen__TestMutatesPrototype__increment(JSContext *realm, LkValue self, int32_t by) { return rust_number(PAYLOAD(TestMutates, self)->count = rust_wrapping_add(PAYLOAD(TestMutates, self)->count, by)); }

bool Bun__Bindgen__TestMutatesPrototypeSetter__label(JSContext *realm, LkValue self, BindgenBytes value)
{
    rust_label_set(&PAYLOAD(TestMutates, self)->label, value);
    return true;
}

typedef struct TestRefCounted {
    uint32_t ref_count;
    int32_t value;
    bool finalized;
    LkValue this_value;
    uint64_t rest;
} TestRefCounted;
_Static_assert(sizeof(TestRefCounted) == 32, "size_of::<TestRefCounted>()");

static int alive_ref_counted;
static TestRefCounted *kept_ref_counted;

const size_t Bun__Bindgen__TestRefCounted__structSize = sizeof(TestRefCounted);

static void ref_counted_deref(TestRefCounted *object)
{
    if (--object->ref_count)
        return;
    alive_ref_counted--;
    free(object);
}

/// `HasJsRef::finalize_js_ref`, then `finalize`, then the reference of the object.
void Bun__Bindgen__TestRefCountedClass__finalize(void *wrapped)
{
    TestRefCounted *object = wrapped;
    object->this_value = LK_EMPTY;
    object->finalized = true;
    ref_counted_deref(object);
}

void *Bun__Bindgen__TestRefCountedClass__construct(JSContext *realm, int32_t value)
{
    TestRefCounted *object = calloc(1, sizeof(*object));
    object->ref_count = 1;
    object->value = value;
    alive_ref_counted++;
    return object;
}

LkValue Bun__Bindgen__TestRefCountedPrototypeGetter__value(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestRefCounted, self)->value); }

bool Bun__Bindgen__TestRefCountedPrototypeSetter__value(JSContext *realm, LkValue self, int32_t value)
{
    PAYLOAD(TestRefCounted, self)->value = value;
    return true;
}

LkValue Bun__Bindgen__TestRefCountedPrototypeGetter__listener(JSContext *realm, LkValue self)
{
    LkValue listener = Bun__Bindgen__internalField(self, FIELD(TestRefCounted, 0));
    return listener == LK_EMPTY ? LK_UNDEFINED : listener;
}

bool Bun__Bindgen__TestRefCountedPrototypeSetter__listener(JSContext *realm, LkValue self, LkValue value)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestRefCounted, 0), value);
    return true;
}

LkValue Bun__Bindgen__TestRefCountedPrototype__notify(JSContext *realm, LkValue self)
{
    LkValue listener = Bun__Bindgen__internalField(self, FIELD(TestRefCounted, 0));
    if (listener != LK_EMPTY && bindgen_is_callable(listener) && rust_call(listener, self, 0, NULL) == LK_EMPTY)
        return LK_EMPTY;
    return rust_number(PAYLOAD(TestRefCounted, self)->value);
}

LkValue Bun__Bindgen__TestRefCountedPrototype__keep(JSContext *realm, LkValue self)
{
    TestRefCounted *previous = kept_ref_counted;
    kept_ref_counted = PAYLOAD(TestRefCounted, self);
    kept_ref_counted->this_value = self;
    kept_ref_counted->ref_count++;
    if (previous)
        ref_counted_deref(previous);
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestRefCountedPrototype__dispose(JSContext *realm, LkValue self)
{
    PAYLOAD(TestRefCounted, self)->value = -1;
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestRefCountedPrototype__toPrimitive(JSContext *realm, LkValue self) { return Bun__Bindgen__TestRefCountedPrototypeGetter__value(realm, self); }
LkValue Bun__Bindgen__TestRefCountedPrototype__valueOrUndefined(JSContext *realm, LkValue self) { return Bun__Bindgen__TestRefCountedPrototypeGetter__value(realm, self); }
LkValue Bun__Bindgen__TestRefCountedPrototype__orUndefined(JSContext *realm, LkValue self) { return PAYLOAD(TestRefCounted, self)->value >= 0 ? self : LK_UNDEFINED; }
LkValue Bun__Bindgen__TestRefCountedPrototype__orNull(JSContext *realm, LkValue self) { return PAYLOAD(TestRefCounted, self)->value >= 0 ? self : LK_NULL; }
LkValue Bun__Bindgen__TestRefCountedPrototype__isSame(JSContext *realm, LkValue self, void *other) { return lk_bool(other == PAYLOAD(TestRefCounted, self)); }

LkValue Bun__Bindgen__TestRefCountedClass__kept(JSContext *realm)
{
    if (!kept_ref_counted)
        return rust_array(NULL, 0);
    return rust_array((const LkValue[]){ rust_number(kept_ref_counted->value), rust_number(kept_ref_counted->finalized) }, 2);
}

LkValue Bun__Bindgen__TestRefCountedClass__keptObject(JSContext *realm)
{
    if (!kept_ref_counted)
        return LK_NULL;
    return kept_ref_counted->this_value ? kept_ref_counted->this_value : LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestRefCountedClass__release(JSContext *realm)
{
    if (kept_ref_counted)
        ref_counted_deref(kept_ref_counted);
    kept_ref_counted = NULL;
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestRefCountedClass__alive(JSContext *realm) { return rust_number(alive_ref_counted); }

LkValue Bun__Bindgen__TestRefCountedClass__valueFromJS(JSContext *realm, LkValue object)
{
    TestRefCounted *found = Bun__Bindgen__TestRefCounted__fromJS(object);
    return found ? rust_number(found->value) : LK_NULL;
}

RUST_VALUE(makeNativePromiseContext)
{
    return stand_in_promise_context(Bun__Bindgen__TestRefCountedClass__construct(realm, 42));
}

RUST(readNativePromiseContext, void *context)
{
    if (!context)
        return LK_NULL;
    int32_t value = ((TestRefCounted *)context)->value;
    ref_counted_deref(context);
    return rust_number(value);
}

const size_t Bun__Bindgen__TestToken__structSize = sizeof(TestToken);
static _Thread_local LkValue object_of_last_token, last_token_died_as;

/// The first word of the cell is the object that it was.
void Bun__Bindgen__TestTokenClass__finalize(void *payload)
{
    char *cell = (char *)payload - bindgen_class_TestToken.payload_offset;
    object_of_last_token = *(LkValue *)(void *)cell;
    last_token_died_as = ((const LkInstance *)(const void *)(cell - offsetof(LkInstance, wrapper)))->died_as;
}
LkValue Bun__Bindgen__TestTokenPrototypeGetter__id(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestToken, self)->id); }
RUST(makeToken, uint32_t id) { return CREATE(TestToken, LK_EMPTY, { id }); }

RUST(tokenIdFromJS, LkValue token)
{
    TestToken *found = Bun__Bindgen__TestToken__fromJS(token);
    return found ? rust_number(found->id) : LK_NULL;
}

typedef struct TestNote {
    uint64_t size;
} TestNote;

const size_t Bun__Bindgen__TestNote__structSize = sizeof(TestNote);
void Bun__Bindgen__TestNoteClass__finalize(void *payload) { ((TestNote *)payload)->size = 0; }
size_t Bun__Bindgen__TestNote__estimatedSize(const void *payload) { return ((const TestNote *)payload)->size; }
size_t Bun__Bindgen__TestNote__memoryCost(const void *payload) { return ((const TestNote *)payload)->size + 1; }

LkValue Bun__Bindgen__TestNoteClass__construct(JSContext *realm, LkValue prototype, LkValue text, uint64_t size)
{
    if (text == LK_UNDEFINED) {
        JS_ThrowTypeError(ctx, "text is required");
        return LK_EMPTY;
    }
    LkValue note = CREATE_IN(realm, TestNote, prototype, { size });
    Bun__Bindgen__notifyInitialized(ctx, note, size);
    Bun__Bindgen__setInternalField(ctx, note, FIELD(TestNote, 0), text);
    return note;
}

typedef struct TestRefCountedNote {
    uint32_t ref_count;
    uint64_t size;
} TestRefCountedNote;

const size_t Bun__Bindgen__TestRefCountedNote__structSize = sizeof(TestRefCountedNote);
void Bun__Bindgen__TestRefCountedNoteClass__finalize(void *wrapped) { free(wrapped); }
size_t Bun__Bindgen__TestRefCountedNote__estimatedSize(const void *wrapped) { return ((const TestRefCountedNote *)wrapped)->size; }

LkValue Bun__Bindgen__TestRefCountedNoteClass__construct(JSContext *realm, LkValue prototype, LkValue text, uint64_t size)
{
    if (text == LK_UNDEFINED) {
        JS_ThrowTypeError(ctx, "text is required");
        return LK_EMPTY;
    }
    TestRefCountedNote *wrapped = malloc(sizeof(*wrapped));
    *wrapped = (TestRefCountedNote){ 1, size };
    LkValue note = Bun__Bindgen__TestRefCountedNote__createWithStructure(realm, prototype, wrapped);
    Bun__Bindgen__setInternalField(ctx, note, FIELD(TestRefCountedNote, 0), text);
    return note;
}

RUST(isNoteFromJSDirect, LkValue note) { return lk_bool(Bun__Bindgen__TestNote__fromJSDirect(note) || Bun__Bindgen__TestRefCountedNote__fromJSDirect(note)); }

typedef struct TestBoundThis {
    int32_t value;
    uint32_t labels;
} TestBoundThis;

const size_t Bun__Bindgen__TestBoundThis__structSize = sizeof(TestBoundThis);
void Bun__Bindgen__TestBoundThisClass__finalize(void *payload) { ((TestBoundThis *)payload)->value = 0; }
LkValue Bun__Bindgen__TestBoundThisClass__construct(JSContext *realm, LkValue prototype, int32_t value) { return CREATE(TestBoundThis, prototype, { value, 0 }); }
LkValue Bun__Bindgen__TestBoundThisPrototypeGetter__value(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestBoundThis, self)->value); }
LkValue Bun__Bindgen__TestBoundThisPrototype__plus(JSContext *realm, LkValue self, int32_t other) { return rust_number(rust_wrapping_add(PAYLOAD(TestBoundThis, self)->value, other)); }

LkValue Bun__Bindgen__TestBoundThisPrototypeGetter__label(JSContext *realm, LkValue self)
{
    TestBoundThis *bound = PAYLOAD(TestBoundThis, self);
    bound->labels++;
    return rust_format("label %u of %d", bound->labels, bound->value);
}

typedef struct TestProtoCaller {
    uint32_t calls;
} TestProtoCaller;

const size_t Bun__Bindgen__TestProtoCaller__structSize = sizeof(TestProtoCaller);
void Bun__Bindgen__TestProtoCallerClass__finalize(void *payload) { ((TestProtoCaller *)payload)->calls = 0; }
LkValue Bun__Bindgen__TestProtoCallerClass__construct(JSContext *realm, LkValue prototype) { return CREATE(TestProtoCaller, prototype, { 0 }); }
LkValue Bun__Bindgen__TestProtoCallerPrototypeGetter__calls(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestProtoCaller, self)->calls); }
LkValue Bun__Bindgen__TestProtoCallerClass__second(JSContext *realm, int32_t first, int32_t second) { return rust_number(second); }

static LkValue rust_describe_call(LkValue self, LkValue callee, BindgenArguments arguments, LkValue returned)
{
    PAYLOAD(TestProtoCaller, self)->calls++;
    if (returned == LK_EMPTY)
        return LK_EMPTY;
    return rust_array((const LkValue[]){ self, callee, rust_number(arguments.length), returned }, 4);
}

LkValue Bun__Bindgen__TestProtoCallerPrototype__first(JSContext *realm, LkValue self, LkValue callee, BindgenArguments arguments) { return rust_describe_call(self, callee, arguments, arguments.length ? arguments.data[0] : LK_UNDEFINED); }
LkValue Bun__Bindgen__TestProtoCallerPrototype__rest(JSContext *realm, LkValue self, LkValue callee, BindgenArguments arguments) { return rust_describe_call(self, callee, arguments, rust_number(arguments.length ? arguments.length - 1 : 0)); }

LkValue Bun__Bindgen__TestProtoCallerPrototype__fail(JSContext *realm, LkValue self, LkValue callee, BindgenArguments arguments)
{
    JS_ThrowPlainError(ctx, "fail() failed");
    return rust_describe_call(self, callee, arguments, LK_EMPTY);
}

typedef struct TestCallable {
    int32_t value;
} TestCallable;

const size_t Bun__Bindgen__TestCallable__structSize = sizeof(TestCallable);
void Bun__Bindgen__TestCallableClass__finalize(void *payload) { ((TestCallable *)payload)->value = 0; }
LkValue Bun__Bindgen__TestCallableClass__construct(JSContext *realm, LkValue prototype, int32_t value) { return CREATE(TestCallable, prototype, { value }); }
LkValue Bun__Bindgen__TestCallablePrototype__callInstance(JSContext *realm, LkValue self, int32_t other) { return rust_number(rust_wrapping_add(PAYLOAD(TestCallable, self)->value, other)); }
LkValue Bun__Bindgen__TestCallablePrototypeGetter__value(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestCallable, self)->value); }

typedef struct TestNonFinal {
    uint32_t ref_count;
    int32_t value;
} TestNonFinal;

const size_t Bun__Bindgen__TestNonFinal__structSize = sizeof(TestNonFinal);
void Bun__Bindgen__TestNonFinalClass__finalize(void *wrapped) { free(wrapped); }

void *Bun__Bindgen__TestNonFinalClass__construct(JSContext *realm, int32_t value)
{
    TestNonFinal *made = malloc(sizeof(*made));
    *made = (TestNonFinal){ 1, value };
    return made;
}

LkValue Bun__Bindgen__TestNonFinalClass__doubled(JSContext *realm, int32_t value) { return Bun__Bindgen__TestNonFinal__create(ctx, Bun__Bindgen__TestNonFinalClass__construct(realm, rust_wrapping_mul(value, 2))); }
LkValue Bun__Bindgen__TestNonFinalPrototypeGetter__value(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestNonFinal, self)->value); }

typedef struct TestShape {
    uint32_t sides;
    uint32_t side;
} TestShape;

static _Thread_local int dropped_shapes;
const size_t Bun__Bindgen__TestShape__structSize = sizeof(TestShape);
void Bun__Bindgen__TestShapeClass__finalize(void *payload) { dropped_shapes++; }
size_t Bun__Bindgen__TestShape__estimatedSize(const void *payload) { return ((const TestShape *)payload)->sides; }
LkValue Bun__Bindgen__TestShapePrototypeGetter__sides(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestShape, self)->sides); }
LkValue Bun__Bindgen__TestShapePrototype__describe(JSContext *realm, LkValue self) { return rust_format("%u sides", PAYLOAD(TestShape, self)->sides); }
LkValue Bun__Bindgen__TestShapePrototype__hasSidesOf(JSContext *realm, LkValue self, LkValue other) { return lk_bool(PAYLOAD(TestShape, self)->sides == PAYLOAD(TestShape, other)->sides); }

static LkValue rust_square(uint32_t side)
{
    LkValue made = Bun__Bindgen__TestSquare__create(ctx, LK_EMPTY);
    *PAYLOAD(TestShape, made) = (TestShape){ 4, side };
    return made;
}

LkValue Bun__Bindgen__TestSquarePrototypeGetter__area(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestShape, self)->side * PAYLOAD(TestShape, self)->side); }
LkValue Bun__Bindgen__TestSquarePrototype__scale(JSContext *realm, LkValue self, uint32_t by) { return rust_square(PAYLOAD(TestShape, self)->side * by); }
LkValue Bun__Bindgen__TestSquarePrototype__inspectCustom(JSContext *realm, LkValue self) { return rust_format("a square of %u", PAYLOAD(TestShape, self)->side); }
LkValue Bun__Bindgen__TestTriangleClass__construct(JSContext *realm, LkValue prototype, uint32_t side)
{
    LkValue made = Bun__Bindgen__TestTriangle__create(ctx, prototype);
    *PAYLOAD(TestShape, made) = (TestShape){ 3, side };
    return made;
}

LkValue Bun__Bindgen__TestTrianglePrototypeGetter__side(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestShape, self)->side); }
LkValue Bun__Bindgen__TestTrianglePrototypeGetter__receiver(JSContext *realm, LkValue value) { return value; }

RUST(makeShape, uint32_t sides) { return CREATE(TestShape, LK_EMPTY, { sides, 0 }); }
RUST(makeSquare, uint32_t side) { return rust_square(side); }
RUST(makeSquareWrapper, uint32_t side) { return rust_square(side); }
RUST(shapeFromJS, LkValue shape) { return rust_array((const LkValue[]){ lk_bool(Bun__Bindgen__TestShape__fromJS(shape)), lk_bool(Bun__Bindgen__TestSquare__fromJS(shape)), lk_bool(Bun__Bindgen__TestShape__fromJSDirect(shape)) }, 3); }
RUST_VALUE(droppedShapes) { return rust_number(dropped_shapes); }

typedef struct TestAnimal {
    uint32_t legs;
    uint32_t rest[3];
} TestAnimal;
typedef struct TestDog {
    uint32_t *tricks;
} TestDog;

static uint32_t born_animals;
static char dropped_animals[1 << 16];

static void rust_dropped(const char *letter)
{
    if (strlen(dropped_animals) + 2 < sizeof(dropped_animals))
        strcat(dropped_animals, letter);
}

void Bun__Bindgen__TestAnimalClass__finalize(void *payload) { rust_dropped("a"); }

const size_t Bun__Bindgen__TestDog__structSize = sizeof(TestDog);

void Bun__Bindgen__TestDogClass__finalize(void *payload)
{
    rust_dropped("d");
    free(((TestDog *)payload)->tricks);
}

static LkValue rust_dog(LkValue prototype, uint32_t tricks)
{
    LkValue dog = Bun__Bindgen__TestDog__create(ctx, prototype);
    born_animals++;
    *PAYLOAD(TestAnimal, dog) = (TestAnimal){ 4 };
    TestDog *own = PAYLOAD(TestDog, dog);
    own->tricks = malloc(sizeof(uint32_t));
    *own->tricks = tricks;
    return dog;
}

LkValue Bun__Bindgen__TestAnimalClass__construct(JSContext *realm, LkValue prototype, uint32_t legs)
{
    born_animals++;
    return CREATE(TestAnimal, prototype, { legs });
}

LkValue Bun__Bindgen__TestAnimalClassGetter__born(JSContext *realm, LkValue self, const void *name) { return rust_number(born_animals); }
LkValue Bun__Bindgen__TestAnimalPrototypeGetter__isAlive(JSContext *realm, LkValue self) { return LK_TRUE; }
LkValue Bun__Bindgen__TestAnimalPrototypeGetter__legs(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestAnimal, self)->legs); }
LkValue Bun__Bindgen__TestAnimalPrototype__legsOfStandIn(JSContext *realm, LkValue self) { return Bun__Bindgen__TestAnimalPrototypeGetter__legs(realm, self); }
LkValue Bun__Bindgen__TestAnimalStandIn__four_legged_for_number(JSContext *realm, LkValue value) { return bindgen_is_number(value) ? Bun__Bindgen__TestAnimalClass__construct(realm, LK_EMPTY, 4) : LK_EMPTY; }
LkValue Bun__Bindgen__TestAnimalPrototype__receiver(JSContext *realm, LkValue value) { return value; }

LkValue Bun__Bindgen__TestAnimalPrototype__meet(JSContext *realm, LkValue self, LkValue name, LkValue friend, LkValue anything)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestAnimal, 0), name);
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestAnimal, 1), friend);
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestAnimal, 2), anything);
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestAnimalPrototype__fields(JSContext *realm, LkValue self)
{
    LkValue name = Bun__Bindgen__internalField(self, FIELD(TestAnimal, 0));
    LkValue friend = Bun__Bindgen__internalField(self, FIELD(TestAnimal, 1));
    LkValue anything = Bun__Bindgen__internalField(self, FIELD(TestAnimal, 2));
    return rust_array((const LkValue[]){
                          name ? name : LK_FALSE,
                          friend ? rust_number(PAYLOAD(TestAnimal, friend)->legs) : LK_FALSE,
                          anything ? anything : LK_FALSE,
                      },
        3);
}

LkValue Bun__Bindgen__TestDogClass__construct(JSContext *realm, LkValue prototype, uint32_t tricks) { return rust_dog(prototype, tricks); }
LkValue Bun__Bindgen__TestDogPrototypeGetter__tricks(JSContext *realm, LkValue self) { return rust_number(*PAYLOAD(TestDog, self)->tricks); }

LkValue Bun__Bindgen__TestDogPrototype__keep(JSContext *realm, LkValue self, LkValue toy, LkValue on_bark, LkValue pack)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestDog, 0), toy);
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestDog, 1), on_bark);
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestDog, 2), pack);
    return LK_UNDEFINED;
}

LkValue Bun__Bindgen__TestDogPrototype__bark(JSContext *realm, LkValue self)
{
    LkValue on_bark = Bun__Bindgen__internalField(self, FIELD(TestDog, 1));
    LkValue legs = rust_number(PAYLOAD(TestAnimal, self)->legs);
    return on_bark ? rust_call(on_bark, self, 1, &legs) : LK_UNDEFINED;
}

RUST(makeDog, uint32_t tricks) { return rust_dog(LK_EMPTY, tricks); }

RUST(tricksOf, LkValue animal)
{
    TestDog *dog = Bun__Bindgen__TestDog__fromJS(animal);
    return dog ? rust_number(*dog->tricks) : LK_NULL;
}

RUST_VALUE(droppedAnimals)
{
    LkValue letters = rust_text(dropped_animals, strlen(dropped_animals));
    dropped_animals[0] = 0;
    return letters;
}

RUST(privateOptions, ExternTestPrivateOptions options) { return rust_array((const LkValue[]){ lk_bool(options.shown.tag), lk_bool(options.hidden.tag) }, 2); }
RUST_VALUE(errorConstructor) { return Bun__Bindgen__constructorForClass(ctx, bindgen_class_TestError.index); }
RUST(afterFirst, LkValue first, BindgenArguments rest) { return rust_array(rest.data, rest.length); }
RUST(thisAndCallee, LkValue this_value, LkValue callee, LkValue value) { return rust_array((const LkValue[]){ this_value, callee, value }, 3); }
RUST(doubled, int32_t value) { return rust_number(rust_wrapping_mul(value, 2)); }
RUST_VALUE(makeDoubled) { return bindgen_create_function(ctx, "doubled", 1, Bun__BindgenTest__doubled); }

static int32_t promise_context = 42;
RUST_VALUE(promisePtrContext) { return bindgen_double((double)(uintptr_t)&promise_context); }
RUST(readPromisePtr, void *context)
{
    if (context != &promise_context) {
        JS_ThrowRangeError(ctx, "not the context of promisePtrContext");
        return LK_EMPTY;
    }
    return rust_number(promise_context);
}
RUST_VALUE(primes) { return rust_numbers((const uint8_t[]){ 2, 3, 5 }, 3); }
RUST(increment, int32_t value) { return rust_number(rust_wrapping_add(value, 1)); }
RUST(decrement, int32_t value) { return rust_number(rust_wrapping_add(value, -1)); }
RUST(negate1, double value) { return rust_number(-value); }
RUST(negate2, bool value) { return lk_bool(!value); }
RUST(nodeOptionsSize, ExternTestNodeOptions options) { return options.size.tag && !options.flag ? rust_number(options.size.data.some) : LK_UNDEFINED; }
RUST(bareOptionsSize, ExternTestBareOptions options) { return options.size.tag ? rust_number(options.size.data.some) : LK_UNDEFINED; }
RUST(timeValue, double time) { return rust_number(time); }
RUST(finiteDouble, double time) { return rust_number(time); }
RUST(looseFiniteDouble, double time) { return rust_number(time); }
RUST(textIfPassed, BindgenBytes text) { return text.data ? rust_text(text.data, text.length) : rust_format("none"); }
RUST(isPassed, LkValue first, LkValue second) { return lk_bool(second != LK_EMPTY); }
RUST(isPassedAfterRequired, LkValue first, LkValue second) { return lk_bool(second != LK_EMPTY); }
RUST(lengthWithValue, BindgenWithValue_BindgenBytes *text) { return rust_array((const LkValue[]){ rust_number(text->converted.length), text->value }, 2); }

RUST(describeHandle, ExternTestHandle *value)
{
    switch (value->tag) {
    case 4:
        return rust_format("point %g", value->data.point.x);
    case 5:
        return rust_text_after("text ", value->data.text);
    default:
        return rust_format("%s", (const char *const[]){ "missing", "nothing", "callback", "list" }[value->tag]);
    }
}

RUST(isObject, ExternTestObjectOrRest value) { return lk_bool(value.tag == 0); }
RUST(objectEcho, LkValue value) { return value; }
RUST(absenceEcho, ExternTestAbsence value) { return value.tag == 0 ? LK_UNDEFINED : value.tag == 1 ? LK_NULL : rust_number(value.data.number); }

RUST(presentArguments, BindgenOptional_double number, BindgenBytes text, LkValue callback, LkValue object, BindgenOptional_BindgenVector *numbers, LkValue counter, BindgenOptional_ExternTestOtherAsNullOptions *options)
{
    const struct {
        const char *name;
        bool is_present;
    } rows[] = {
        { "number", number.tag },
        { "text", text.data },
        { "callback", callback },
        { "object", object },
        { "numbers", numbers->tag },
        { "counter", counter },
        { "options", options->tag },
        { "options.size", options->tag && options->data.some.size.tag },
        { "options.callback", options->tag && options->data.some.callback },
        { "options.strict", options->tag && options->data.some.strict.tag },
    };
    LkValue found[10];
    size_t count = 0;
    for (size_t i = 0; i < 10; i++)
        if (rows[i].is_present)
            found[count++] = rust_format("%s", rows[i].name);
    if (numbers->tag)
        free(numbers->data.some.data);
    return rust_array(found, count);
}

RUST(callbackOrDelay1, LkValue this_value, LkValue callee, LkValue callback) { return rust_format("callback, this is undefined: %s, given itself: %s", this_value == LK_UNDEFINED ? "true" : "false", callee == callback ? "true" : "false"); }
RUST(callbackOrDelay2, LkValue this_value, LkValue callee, double delay) { return rust_format("delay %g, this is undefined: %s", delay, this_value == LK_UNDEFINED ? "true" : "false"); }

RUST(finiteLater, double value)
{
    if (!isfinite(value))
        return stand_in_throw(bindgen_tables.invalid_arg_type, "value must be finite");
    JSValue number = JS_NewFloat64(ctx, value);
    return rust_own(js_promise_resolve(ctx, ctx->promise_ctor, 1, vc(&number), 0));
}
RUST(requiredFiniteLater, double value) { return Bun__Bindgen__BindgenTest__finiteLater(realm, value); }

RUST(integerOrBigInt, uint32_t value) { return rust_number(value); }
RUST(looseInteger, uint16_t value) { return rust_number(value); }
RUST(clampedInteger, uint16_t value) { return rust_number(value); }
RUST(looseIntegerOrBigInt, uint16_t value) { return rust_number(value); }
RUST(looseDoubleOrBigInt, double value) { return rust_number(value); }
RUST(wideIntegerOrBigInt, uint64_t value) { return rust_format("%" PRIu64, value); }

typedef struct TestReadOnly {
} TestReadOnly;

const size_t Bun__Bindgen__TestReadOnly__structSize = 0;
static int dropped_read_only;
void Bun__Bindgen__TestReadOnlyClass__finalize(void *payload) { dropped_read_only++; }
LkValue Bun__Bindgen__TestReadOnlyClass__construct(JSContext *realm, LkValue prototype) { return Bun__Bindgen__TestReadOnly__create(ctx, prototype); }
LkValue Bun__Bindgen__TestReadOnlyPrototype__answer(JSContext *realm, LkValue self) { return rust_number(42); }
LkValue Bun__Bindgen__TestReadOnlyPrototype__dispose(JSContext *realm, LkValue self) { return LK_UNDEFINED; }

typedef struct TestError {
    int32_t code;
} TestError;

static int32_t error_level;
const size_t Bun__Bindgen__TestError__structSize = sizeof(TestError);
void Bun__Bindgen__TestErrorClass__finalize(void *payload) { ((TestError *)payload)->code = 0; }
LkValue Bun__Bindgen__TestErrorClass__construct(JSContext *realm, LkValue prototype, int32_t code) { return CREATE(TestError, prototype, { code }); }

/// `JSValue::to_int32`: a number out of range becomes the nearest one in range.
static bool rust_to_int32(LkValue value, int32_t *result)
{
    if (!bindgen_is_number(value))
        return JS_ToInt32(ctx, result, lk_decode(value)) == 0;
    double number = bindgen_number(value);
    *result = isnan(number) ? 0 : number >= INT32_MAX ? INT32_MAX : number <= INT32_MIN ? INT32_MIN : (int32_t)number;
    return true;
}

LkValue Bun__Bindgen__TestErrorClass__call(JSContext *realm, BindgenArguments codes)
{
    int32_t code = 0;
    for (size_t i = 0; i < codes.length; i++) {
        int32_t next;
        if (!rust_to_int32(codes.data[i], &next))
            return LK_EMPTY;
        code = rust_wrapping_add(code, next);
    }
    return CREATE(TestError, LK_EMPTY, { code });
}

LkValue Bun__Bindgen__TestErrorPrototypeGetter__code(JSContext *realm, LkValue self) { return rust_number(PAYLOAD(TestError, self)->code); }
LkValue Bun__Bindgen__TestErrorPrototypeGetter__nonConfigurableCode(JSContext *realm, LkValue self) { return Bun__Bindgen__TestErrorPrototypeGetter__code(realm, self); }
LkValue Bun__Bindgen__TestErrorPrototypeGetter__enumerableCode(JSContext *realm, LkValue self) { return Bun__Bindgen__TestErrorPrototypeGetter__code(realm, self); }
LkValue Bun__Bindgen__TestErrorPrototype__describe(JSContext *realm, LkValue self) { return rust_format("error %d", PAYLOAD(TestError, self)->code); }
LkValue Bun__Bindgen__TestErrorPrototypeGetter__message(JSContext *realm, LkValue self) { return Bun__Bindgen__TestErrorPrototype__describe(realm, self); }
LkValue Bun__Bindgen__TestErrorPrototype__countArguments(JSContext *realm, LkValue self, BindgenArguments args) { return rust_number(args.length); }
LkValue Bun__Bindgen__TestErrorPrototypeGetter__detail(JSContext *realm, LkValue self) { return Bun__Bindgen__TestErrorPrototypeGetter__code(realm, self); }

bool Bun__Bindgen__TestErrorPrototypeSetter__detail(JSContext *realm, LkValue self, LkValue value)
{
    Bun__Bindgen__setInternalField(ctx, self, FIELD(TestError, 1), rust_number(bindgen_number(value) * 2));
    return true;
}

LkValue Bun__Bindgen__TestErrorClassGetter__level(JSContext *realm, LkValue self, const void *name) { return rust_number(error_level); }

bool Bun__Bindgen__TestErrorClassSetter__level(JSContext *realm, int32_t value)
{
    error_level = value;
    return true;
}

typedef struct TestMemberFunctions {
    uint32_t call_count;
} TestMemberFunctions;

const size_t Bun__Bindgen__TestMemberFunctions__structSize = sizeof(TestMemberFunctions);
void Bun__Bindgen__TestMemberFunctionsClass__finalize(void *payload) { ((TestMemberFunctions *)payload)->call_count = 0; }
LkValue Bun__Bindgen__TestMemberFunctionsClass__construct(JSContext *realm, LkValue prototype) { return CREATE(TestMemberFunctions, prototype, { 0 }); }

LkValue Bun__Bindgen__TestMemberFunctionsPrototype__twice(JSContext *realm, LkValue self, int32_t n)
{
    PAYLOAD(TestMemberFunctions, self)->call_count++;
    return rust_number(rust_wrapping_mul(n, 2));
}

LkValue Bun__Bindgen__TestMemberFunctionsPrototype__run(JSContext *realm, LkValue self, LkValue n, bool fail) { return Bun__Bindgen__TestMemberFunctionsMemberFunction__runInCpp(ctx, self, n, fail); }

LkValue Bun__Bindgen__TestMemberFunctionsPrototype__setNote(JSContext *realm, LkValue self, LkValue value)
{
    Bun__Bindgen__TestMemberFunctionsMemberFunction__setNoteInCpp(self, value);
    return Bun__Bindgen__TestMemberFunctionsMemberFunction__noteInCpp(self);
}

LkValue Bun__Bindgen__TestMemberFunctionsPrototype__fail(JSContext *realm, LkValue self) { return Bun__Bindgen__TestMemberFunctionsMemberFunction__failInCpp(ctx, self) ? LK_UNDEFINED : LK_EMPTY; }
LkValue Bun__Bindgen__TestMemberFunctionsPrototype__promise(JSContext *realm, LkValue self) { return Bun__Bindgen__TestMemberFunctionsMemberFunction__promiseInCpp(ctx, self); }
LkValue Bun__Bindgen__TestMemberFunctionsPrototype__measure(JSContext *realm, LkValue self, LkValue text) { return Bun__Bindgen__TestMemberFunctionsMemberFunction__measureInCpp(ctx, self, text); }
uint32_t Bun__Bindgen__TestMemberFunctionsMemberFunction__lengthOf(JSContext *realm, LkValue text) { return bindgen_string_length(text); }
LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__self(JSContext *realm, LkValue self) { return self; }
uint32_t Bun__Bindgen__TestMemberFunctionsMemberFunction__callCount(JSContext *realm, LkValue self) { return PAYLOAD(TestMemberFunctions, self)->call_count; }
uint32_t Bun__Bindgen__TestMemberFunctionsMemberFunction__calls(JSContext *realm, LkValue self) { return PAYLOAD(TestMemberFunctions, self)->call_count; }
uint32_t Bun__Bindgen__TestMemberFunctionsMemberFunction__sum(JSContext *realm, LkValue self, BindgenBytes bytes) { return rust_sum(bytes); }

LkValue Bun__Bindgen__TestMemberFunctionsMemberFunction__failInRust(JSContext *realm, LkValue self)
{
    JS_ThrowRangeError(ctx, "thrown in Rust");
    return LK_EMPTY;
}

typedef struct TestNative {
    uint32_t strong;
    uint32_t weak;
    uint32_t length;
} TestNative;

static uint32_t live_natives;

static void rust_native_free(TestNative *native)
{
    if (!native->strong && !native->weak)
        free(native);
}

const void *Bun__Bindgen__TestNativeNative__create(const BunString *text)
{
    TestNative *native = malloc(sizeof(*native));
    *native = (TestNative){ 1, 0, text->tag == LK_BUN_STRING_IMPL ? text->impl.wtf->length : text->impl.encoded.len };
    live_natives++;
    return native;
}

const void *Bun__Bindgen__TestNativeNative__tryCreate(const BunString *text) { return text->tag == LK_BUN_STRING_EMPTY ? NULL : Bun__Bindgen__TestNativeNative__create(text); }
void Bun__Bindgen__TestNativeNative__ref(const void *native) { ((TestNative *)native)->strong++; }

void Bun__Bindgen__TestNativeNative__deref(const void *native)
{
    if (--((TestNative *)native)->strong)
        return;
    live_natives--;
    rust_native_free((TestNative *)native);
}

void Bun__Bindgen__TestNativeNative__weakRef(const void *native) { ((TestNative *)native)->weak++; }

void Bun__Bindgen__TestNativeNative__weakDeref(const void *native)
{
    ((TestNative *)native)->weak--;
    rust_native_free((TestNative *)native);
}

bool Bun__Bindgen__TestNativeNative__isAlive(const void *native) { return ((const TestNative *)native)->strong; }
uint32_t Bun__Bindgen__TestNativeNative__liveCount(void) { return live_natives; }
uint32_t Bun__Bindgen__TestNativeNative__length(const void *native) { return ((const TestNative *)native)->length; }
bool Bun__Bindgen__TestNativeNative__isSame(const void *native, const void *other) { return native == other; }

uint32_t Bun__Bindgen__TestNativeNative__outliveHolder(JSContext *realm, const void *native)
{
    Bun__Bindgen__TestNativeNative__ref(native);
    Bun__Bindgen__TestNativeNative__releaseShared();
    uint32_t live = live_natives;
    Bun__Bindgen__TestNativeNative__deref(native);
    return live;
}

bool Bun__Bindgen__TestNativeNative__isObject(JSContext *realm, LkValue value) { return bindgen_is_object(value); }
JSContext *Bun__Bindgen__TestNativeNative__realm(JSContext *realm) { return realm; }

RUST(exerciseNative, LkValue value)
{
    LkValue result = Bun__Bindgen__TestNativeNative__exercise(ctx, value, (const uint8_t[]){ 1, 2, 3 }, 3);
    return result == LK_EMPTY && !JS_HasException(ctx) ? LK_NULL : result;
}
