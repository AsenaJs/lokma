#include <pthread.h>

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
    return &js_fields(JS_VALUE_GET_OBJ(lk_decode(cell)), regexp);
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
    if (!js_text_length(pattern))
        return (BunString){ .tag = LK_BUN_STRING_EMPTY };
    LkStringImpl *impl = lk_impl_create(strv(pattern), js_text_length(pattern), js_text_is_wide(pattern));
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
    double first = local + before * 1000.0;
    if (before == after || os_timezone_offset((int64_t)first) == before)
        return first;
    double second = local + after * 1000.0;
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

/// Whether the text has what `WTF::parseDate` needs: the name of a month or a slash. It reads no ISO form and no bare number.
static bool services_is_legacy_date(const uint8_t *text, size_t length)
{
    static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    for (size_t i = 0; i < length; i++) {
        if (text[i] == '/')
            return true;
        for (size_t month = 0; i + 3 <= length && month < 36; month += 3)
            if (!strncasecmp((const char *)text + i, months + month, 3))
                return true;
    }
    return false;
}

double WTF__parseDate(const uint8_t *text, size_t length)
{
    return services_is_legacy_date(text, length) ? services_date(text, length, false) : NAN;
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

#define SERVICES_CYCLE_YEARS 400
#define SERVICES_CYCLE_MS (146097 * 86400000.0)
#define SERVICES_LAST_DATE 8.64e15

double Bun__gregorianDateTimeToMS(JSContext *ctx, int year, int month, int day, int hour, int minute, int second, int millisecond, bool local)
{
    double fields[7] = { year, month - 1.0, day, hour, minute, second, millisecond };
    double time = set_date_fields(ctx, fields, local);
    if (!isnan(time))
        return time;
    int cycles = year > 1970 ? 1 : -1;
    fields[0] -= cycles * SERVICES_CYCLE_YEARS;
    return set_date_fields(ctx, fields, local) + cycles * SERVICES_CYCLE_MS;
}

void Bun__msToGregorianDateTime(JSContext *ctx, double ms, bool local, int *year, int *month, int *day, int *hour, int *minute, int *second, int *weekday)
{
    double fields[9] = { 0 };
    int cycles = ms > SERVICES_LAST_DATE ? 1 : ms < -SERVICES_LAST_DATE ? -1 : 0;
    JSValue date = JS_NewDate(ctx, ms - cycles * SERVICES_CYCLE_MS);
    if (JS_IsException(date) || get_date_fields(ctx, date, fields, local, 1) < 0)
        JS_FreeValue(ctx, JS_GetException(ctx));
    JS_FreeValue(ctx, date);
    *year = (int)fields[0] + cycles * SERVICES_CYCLE_YEARS;
    *month = (int)fields[1] + 1;
    *day = (int)fields[2];
    *hour = (int)fields[3];
    *minute = (int)fields[4];
    *second = (int)fields[5];
    *weekday = (int)fields[7];
}

#define SERVICES_ZONE_LONGEST 64

/// The name of a zone as text: letters, digits and a few signs, in parts that `/` separates. False for anything else, so that
/// it never leads out of the folder of the zones. A `:` is read as `/`, and `colons` then says that the name had one.
static bool services_zone_name(EncodedSlice slice, char name[SERVICES_ZONE_LONGEST], bool *colons)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const uint8_t *text = (const uint8_t *)(bits & LK_SLICE_POINTER);
    const uint16_t *wide = bits & LK_SLICE_UTF16 ? (const uint16_t *)text : NULL;
    if (!slice.len || slice.len >= SERVICES_ZONE_LONGEST)
        return false;
    bool starts_part = true;
    for (size_t i = 0; i < slice.len; i++) {
        unsigned unit = wide ? wide[i] : text[i];
        if (unit == ':') {
            unit = '/';
            *colons = true;
        }
        bool is_letter = (unit >= 'a' && unit <= 'z') || (unit >= 'A' && unit <= 'Z');
        bool is_other = (unit >= '0' && unit <= '9') || unit == '_' || unit == '-' || unit == '+';
        if (starts_part ? !is_letter : !is_letter && !is_other && unit != '/')
            return false;
        starts_part = unit == '/';
        name[i] = (char)unit;
    }
    name[slice.len] = 0;
    return !starts_part;
}

/// `GMT0`, or `GMT` with a sign and an offset as ICU reads it: `h`, `hh`, `hmm`, `hhmm`, `hmmss`, `hhmmss`, `h:mm` or `h:mm:ss`,
/// below a day. No zone of a file, and the stock takes each of them for UTC.
static bool services_is_gmt_offset(EncodedSlice slice)
{
    uintptr_t bits = (uintptr_t)slice.ptr;
    const uint8_t *text = (const uint8_t *)(bits & LK_SLICE_POINTER);
    const uint16_t *wide = bits & LK_SLICE_UTF16 ? (const uint16_t *)text : NULL;
    if (slice.len < 4 || slice.len >= SERVICES_ZONE_LONGEST)
        return false;
    unsigned digits[3] = { 0 }, counts[3] = { 0 }, field = 0;
    for (size_t i = 0; i < slice.len; i++) {
        unsigned unit = wide ? wide[i] : text[i];
        if (i < 3) {
            if (unit != (unsigned char)"GMT"[i])
                return false;
        } else if (i == 3) {
            if (unit == '0' && slice.len == 4)
                return true;
            if (unit != '+' && unit != '-')
                return false;
        } else if (unit == ':' && counts[field] && field < 2) {
            field++;
        } else if (unit >= '0' && unit <= '9' && counts[field] < 6) {
            digits[field] = digits[field] * 10 + (unit - '0');
            counts[field]++;
        } else {
            return false;
        }
    }
    unsigned hours = digits[0], minutes = digits[1], seconds = digits[2];
    if (field) {
        if (counts[0] > 2 || counts[1] != 2 || (field == 2 && counts[2] != 2))
            return false;
    } else if (counts[0] > 4) {
        hours = digits[0] / 10000, minutes = digits[0] / 100 % 100, seconds = digits[0] % 100;
    } else if (counts[0] > 2) {
        hours = digits[0] / 100, minutes = digits[0] % 100;
    }
    return counts[0] && hours <= 23 && minutes <= 59 && seconds <= 59;
}

#if !defined(_WIN32)
size_t Bun__timeZoneOfAlias(const char *name, size_t length, char *out, size_t capacity);
bool Bun__isTimeZoneFile(const char *path, size_t length);
bool Bun__isTimeZoneName(const char *name, size_t length);
bool Bun__zoneFilesLack(const char *name, size_t length);
const void *Bun__ownTimeZoneOfProcess(void);
int Bun__offsetInOwnTimeZone(const void *zone, int64_t time);

/// Whether the C library knows the zone. It takes a name that it does not know for UTC and says nothing. With `TZDIR` it looks
/// nowhere else.
static bool services_zone_exists(const char *name)
{
    static const char *const without_file[] = { "UTC", "GMT", "Z", "Etc/UTC", "Etc/GMT", "Etc/UCT", "Etc/Zulu", "Etc/Greenwich" };
    static const char *const folders[] = { "/usr/share/zoneinfo", "/usr/share/lib/zoneinfo", "/etc/zoneinfo", "/var/db/timezone/zoneinfo" };
    for (size_t i = 0; i < countof(without_file); i++)
        if (!strcmp(name, without_file[i]))
            return true;
    const char *given = getenv("TZDIR");
    bool is_given = given && *given;
    for (size_t i = 0; i < (is_given ? 1 : countof(folders)); i++) {
        char path[512];
        int length = snprintf(path, sizeof(path), "%s/%s", is_given ? given : folders[i], name);
        if (length < (int)sizeof(path) && Bun__isTimeZoneFile(path, length))
            return true;
    }
    return false;
}

static pthread_mutex_t services_zone_lock = PTHREAD_MUTEX_INITIALIZER;
/// What `services_own_zone` holds once it is known that the program does not carry the zone of the process.
static const char services_zone_of_library;
/// The zone of the process if the program carries it (`src/jsc/own_zones.rs`). NULL until a local time is asked for.
static const void *_Atomic services_own_zone;

static bool services_own_offset(int64_t time, int *seconds)
{
    const void *zone = atomic_load_explicit(&services_own_zone, memory_order_acquire);
    if (unlikely(!zone)) {
        pthread_mutex_lock(&services_zone_lock);
        zone = atomic_load_explicit(&services_own_zone, memory_order_acquire);
        if (!zone) {
            zone = Bun__ownTimeZoneOfProcess();
            if (!zone)
                zone = &services_zone_of_library;
            atomic_store_explicit(&services_own_zone, zone, memory_order_release);
        }
        pthread_mutex_unlock(&services_zone_lock);
    }
    if (zone == &services_zone_of_library)
        return false;
    *seconds = Bun__offsetInOwnTimeZone(zone, time);
    return true;
}

__attribute__((constructor)) static void services_zone_start(void)
{
    atomic_store_explicit(&lk_offset_of_zone, services_own_offset, memory_order_release);
}
#endif

/// The time zone of the whole process, as in WTF: `TZ` names it, and its history is the one that the program carries, or the
/// C library's for any other (`src/jsc/own_zones.rs`). An empty name goes back to
/// the zone that the process was started with. False for a name that nobody knows, and then nothing changes.
bool JSGlobalObject__setTimeZone(JSContext *ctx, const EncodedSlice *time_zone)
{
#if defined(_WIN32)
    return false;
#else
    static bool is_known;
    static char *at_start;
    char name[SERVICES_ZONE_LONGEST] = "";
    bool colons = false;
    if (services_is_gmt_offset(*time_zone))
        memcpy(name, "UTC", 4);
    else if (time_zone->len && !services_zone_name(*time_zone, name, &colons))
        return false;
    if (colons) {
        char zone[SERVICES_ZONE_LONGEST] = "";
        if (!Bun__timeZoneOfAlias(name, strlen(name), zone, sizeof(zone) - 1))
            return false;
        memcpy(name, zone, sizeof(name));
    }
    const char *bare = !strncmp(name, "posix/", 6) || !strncmp(name, "right/", 6) ? name + 6 : name;
    if (*name && !Bun__isTimeZoneName(bare, strlen(bare)) && !services_zone_exists(name))
        return false;
    if (*name && Bun__zoneFilesLack(bare, strlen(bare)))
        return false;
    pthread_mutex_lock(&services_zone_lock);
    if (!is_known) {
        const char *given = getenv("TZ");
        at_start = given ? strdup(given) : NULL;
        is_known = true;
    }
    const char *wanted = time_zone->len ? name : at_start;
    bool is_changed = !(wanted ? setenv("TZ", wanted, 1) : unsetenv("TZ"));
    tzset();
    atomic_store_explicit(&services_own_zone, NULL, memory_order_relaxed);
    pthread_mutex_unlock(&services_zone_lock);
    return is_changed;
#endif
}
