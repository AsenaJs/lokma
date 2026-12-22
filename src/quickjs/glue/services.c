static const char services_flag_letters[] = "dgimsuvy";

static const int services_lre_flags[] = {
    LRE_FLAG_INDICES,
    LRE_FLAG_GLOBAL,
    LRE_FLAG_IGNORECASE,
    LRE_FLAG_MULTILINE,
    LRE_FLAG_DOTALL,
    LRE_FLAG_UNICODE,
    LRE_FLAG_UNICODE_SETS,
    LRE_FLAG_STICKY,
};

static JSRegExp *services_regexp(LkValue cell)
{
    return &JS_VALUE_GET_OBJ(lk_decode(cell))->u.regexp;
}

static JSValue services_linear(JSContext *ctx, LkValue string)
{
    JSValue value = lk_decode(string);
    if (JS_VALUE_GET_TAG(value) == JS_TAG_STRING_ROPE)
        return js_linearize_string_rope(ctx, value);
    return js_dup(value);
}

static LkValue services_create(JSContext *ctx, JSValue pattern, JSValue flags)
{
    JSValue bytecode = JS_EXCEPTION;
    if (!JS_IsException(pattern) && !JS_IsException(flags))
        bytecode = js_compile_regexp(ctx, pattern, flags);
    JS_FreeValue(ctx, flags);
    if (JS_IsException(bytecode)) {
        JS_FreeValue(ctx, pattern);
        JS_FreeValue(ctx, JS_GetException(ctx));
        return LK_EMPTY;
    }
    return lk_own(ctx, js_regexp_constructor_internal(ctx, JS_UNDEFINED, pattern, bytecode));
}

LkValue JSC__RegExp__create(JSContext *ctx, const BunString *pattern, uint8_t flags)
{
    char letters[sizeof(services_flag_letters)];
    size_t count = 0;
    for (int i = 0; services_flag_letters[i]; i++) {
        if (flags & (1u << i))
            letters[count++] = services_flag_letters[i];
    }
    return services_create(ctx, lk_from_bun(ctx, pattern), JS_NewStringLen(ctx, letters, count));
}

static int services_match(JSContext *ctx, LkValue cell, const EncodedSlice *input, uint8_t ***captures)
{
    static const uint16_t nothing;
    const uint8_t *bytecode = str8(services_regexp(cell)->bytecode);
    uintptr_t bits = (uintptr_t)input->ptr;
    const void *characters = (const void *)(bits & LK_SLICE_POINTER);
    size_t length = input->len;
    bool is_16_bit = bits & LK_SLICE_UTF16;
    JSValue transcoded = JS_UNDEFINED;
    if (!is_16_bit && (bits & LK_SLICE_UTF8)) {
        transcoded = lk_new_utf8(ctx, characters, length);
        LkStringView view;
        if (JS_IsException(transcoded) || !lk_view(ctx, transcoded, &view))
            return -1;
        characters = view.characters;
        length = view.length;
        is_16_bit = view.is_16_bit;
    }
    if (!length)
        characters = &nothing;
    int result = -1;
    *captures = js_malloc(ctx, lre_get_alloc_count(bytecode) * sizeof(**captures));
    if (*captures && length <= INT32_MAX) {
        result = lre_exec(*captures, bytecode, characters, 0, (int)length, is_16_bit, ctx);
        if (result == LRE_RET_TIMEOUT)
            JS_ThrowInterrupted(ctx);
        else if (result < 0)
            JS_ThrowOutOfMemory(ctx);
        if (result == 1) {
            for (int i = 0; i < 2 * lre_get_capture_count(bytecode); i++) {
                uint8_t *at = (*captures)[i];
                (*captures)[i] = (uint8_t *)(intptr_t)(at ? (at - (const uint8_t *)characters) >> is_16_bit : -1);
            }
        }
    }
    JS_FreeValue(ctx, transcoded);
    return result;
}

bool JSC__RegExp__test(LkValue cell, JSContext *ctx, const EncodedSlice *input)
{
    uint8_t **captures = NULL;
    int result = services_match(ctx, cell, input, &captures);
    js_free(ctx, captures);
    return result == 1;
}

const int32_t *JSC__RegExp__exec(LkValue cell, JSContext *ctx, const EncodedSlice *input, uint32_t *count)
{
    uint8_t **captures = NULL;
    const int32_t *groups = NULL;
    if (services_match(ctx, cell, input, &captures) == 1) {
        uint32_t found = lre_get_capture_count(str8(services_regexp(cell)->bytecode)) - 1;
        size_t bytes = (found ? found : 1) * 2 * sizeof(int32_t);
        JSValue buffer = JS_NewArrayBufferCopy(ctx, NULL, bytes);
        if (!JS_IsException(buffer)) {
            size_t size;
            int32_t *offsets = (int32_t *)JS_GetArrayBuffer(ctx, &size, buffer);
            for (uint32_t i = 0; i < 2 * found; i++)
                offsets[i] = (int32_t)(intptr_t)captures[i + 2];
            lk_own(ctx, buffer);
            *count = found;
            groups = offsets;
        }
    }
    js_free(ctx, captures);
    return groups;
}

BunString JSC__RegExpObject__pattern(LkValue object)
{
    JSString *pattern = services_regexp(object)->pattern;
    if (!pattern->len)
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    LkStringImpl *impl = lk_impl_create(strv(pattern), pattern->len, pattern->is_wide_char);
    if (!impl)
        return (BunString){ .tag = LK_BUN_STRING_OUT_OF_MEMORY };
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = impl };
}

size_t JSC__RegExpObject__flags(LkValue object, uint8_t flags[16])
{
    int set = lre_get_flags(str8(services_regexp(object)->bytecode));
    size_t count = 0;
    for (int i = 0; services_flag_letters[i]; i++) {
        if (set & services_lre_flags[i])
            flags[count++] = services_flag_letters[i];
    }
    return count;
}

LkValue JSC__RegExpObject__copy(LkValue object, JSContext *ctx)
{
    JSRegExp *regexp = services_regexp(object);
    JSValue pattern = js_dup(JS_MKPTR(JS_TAG_STRING, regexp->pattern));
    JSValue bytecode = js_dup(JS_MKPTR(JS_TAG_STRING, regexp->bytecode));
    return lk_own(ctx, js_regexp_constructor_internal(ctx, JS_UNDEFINED, pattern, bytecode));
}

LkValue JSC__RegExpObject__tryCreate(JSContext *ctx, LkValue pattern, LkValue flags)
{
    return services_create(ctx, services_linear(ctx, pattern), services_linear(ctx, flags));
}

static double services_utc_of_local(double local)
{
    if (!(local >= -8.7e15 && local <= 8.7e15))
        return NAN;
    int before = os_timezone_offset((int64_t)(local - 86400000));
    int after = os_timezone_offset((int64_t)(local + 86400000));
    double first = local + before * 60000.0;
    if (before == after || os_timezone_offset((int64_t)first) == before)
        return first;
    double second = local + after * 60000.0;
    return os_timezone_offset((int64_t)second) == after ? second : first;
}

static double services_wall_time(double fields[7])
{
    double day = fields[0] > 1970 ? 1 : -1;
    fields[2] -= day;
    return set_date_fields(NULL, fields, 0) + day * 86400000;
}

static double services_date(const uint8_t *text, size_t length, bool without_zone_is_utc)
{
    uint8_t line[128];
    size_t at = 0;
    while (at < length && at < sizeof(line) - 1) {
        line[at] = lre_is_space(text[at]) ? ' ' : text[at];
        at++;
    }
    line[at] = 0;
    int parsed[9];
    bool is_local;
    if (!js_date_parse_isostring(line, parsed, &is_local) && !js_date_parse_otherstring(line, parsed, &is_local))
        return NAN;
    static const int most[6] = { 0, 11, 31, 24, 59, 59 };
    for (int i = 1; i < 6; i++) {
        if (parsed[i] > most[i])
            return NAN;
    }
    if (parsed[3] == 24 && (parsed[4] | parsed[5] | parsed[6]))
        return NAN;
    double fields[7];
    for (int i = 0; i < 7; i++)
        fields[i] = parsed[i];
    double time = services_wall_time(fields);
    if (is_local && !without_zone_is_utc)
        time = services_utc_of_local(time);
    return time_clip(time - parsed[8] * 60000.0);
}

double WTF__parseDate(const uint8_t *text, size_t length)
{
    return services_date(text, length, false);
}

double Bun__parseDateTimeString(const uint8_t *text, size_t length)
{
    return services_date(text, length, true);
}

double Bun__parseDate(JSContext *ctx, const BunString *string)
{
    double time = NAN;
    JSValue text = lk_from_bun(ctx, string);
    if (JS_IsException(text))
        return time;
    JSValue parsed = js_Date_parse(ctx, JS_UNDEFINED, 1, &text);
    if (!JS_IsException(parsed))
        JS_ToFloat64(ctx, &time, parsed);
    JS_FreeValue(ctx, parsed);
    JS_FreeValue(ctx, text);
    return time;
}

double Bun__gregorianDateTimeToMS(JSContext *ctx, int year, int month, int day, int hour, int minute, int second, int millisecond, bool local)
{
    double fields[7] = { year, month - 1.0, day, hour, minute, second, millisecond };
    return local ? time_clip(services_utc_of_local(services_wall_time(fields))) : set_date_fields(ctx, fields, 0);
}

void Bun__msToGregorianDateTime(JSContext *ctx, double ms, bool local, int *year, int *month, int *day, int *hour, int *minute, int *second, int *weekday)
{
    double fields[9] = { 0 };
    JSValue date = JS_NewDate(ctx, ms);
    if (JS_IsException(date) || get_date_fields(ctx, date, fields, local, 1) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, date);
    *year = (int)fields[0];
    *month = (int)fields[1] + 1;
    *day = (int)fields[2];
    *hour = (int)fields[3];
    *minute = (int)fields[4];
    *second = (int)fields[5];
    *weekday = (int)fields[7];
}
