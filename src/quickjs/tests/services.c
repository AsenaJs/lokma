#include "harness.h"
#include "../glue/services.c"
#include <sys/stat.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static BunString ascii(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { .ptr = (const unsigned char *)text, .len = strlen(text) } };
}

static EncodedSlice latin1(const char *text)
{
    return (EncodedSlice){ .ptr = (const unsigned char *)text, .len = strlen(text) };
}

static EncodedSlice utf8(const char *text)
{
    return (EncodedSlice){ .ptr = (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF8), .len = strlen(text) };
}

static EncodedSlice utf16(const uint16_t *text, size_t length)
{
    return (EncodedSlice){ .ptr = (const unsigned char *)((uintptr_t)text | LK_SLICE_UTF16), .len = length };
}

enum { IGNORE_CASE = 4, STICKY = 128 };

static LkValue make(const char *pattern, uint8_t flags)
{
    BunString string = ascii(pattern);
    return JSC__RegExp__create(ctx, &string, flags);
}

static void creates_and_tests(void)
{
    LkValue re = make("b+", 0);
    CHECK(re != LK_EMPTY);
    give("made", re);
    CHECK(holds("made instanceof RegExp && made.source === 'b+' && made.flags === ''"));
    EncodedSlice input = latin1("abbbc");
    CHECK(JSC__RegExp__test(re, ctx, &input));
    input = latin1("xyz");
    CHECK(!JSC__RegExp__test(re, ctx, &input));
    input = latin1("");
    CHECK(!JSC__RegExp__test(re, ctx, &input));
    static const uint16_t wide[] = { 0x3b1, 'b' };
    input = utf16(wide, 2);
    CHECK(JSC__RegExp__test(re, ctx, &input));
    input = utf8("\xce\xb1" "b");
    CHECK(JSC__RegExp__test(re, ctx, &input));
    re = make("B", IGNORE_CASE);
    give("made", re);
    CHECK(holds("made.flags === 'i'"));
    input = latin1("abc");
    CHECK(JSC__RegExp__test(re, ctx, &input));
    re = make("b", STICKY);
    CHECK(!JSC__RegExp__test(re, ctx, &input));
}

static void refuses_a_pattern_that_is_not_valid(void)
{
    CHECK(make("(", 0) == LK_EMPTY);
    CHECK(make("a", 32 | 64) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
}

static void gives_the_groups(void)
{
    LkValue re = make("(b)(x)?(?<n>c)", 0);
    EncodedSlice input = latin1("abc");
    uint32_t count = 0;
    const int32_t *groups = JSC__RegExp__exec(re, ctx, &input, &count);
    CHECK(groups && count == 3);
    CHECK(groups && groups[0] == 1 && groups[1] == 2 && groups[2] == -1 && groups[4] == 2 && groups[5] == 3);
    static const uint16_t wide[] = { 0x3b1, 'b', 'c' };
    input = utf16(wide, 3);
    groups = JSC__RegExp__exec(re, ctx, &input, &count);
    CHECK(groups && groups[0] == 1 && groups[5] == 3);
    input = utf8("\xf0\x9f\x98\x80" "bc");
    groups = JSC__RegExp__exec(re, ctx, &input, &count);
    CHECK(groups && groups[0] == 2 && groups[5] == 4);
    input = latin1("zzz");
    CHECK(!JSC__RegExp__exec(re, ctx, &input, &count));
    re = make("z", 0);
    CHECK(JSC__RegExp__exec(re, ctx, &input, &count) != NULL);
    CHECK(count == 0);
}

static void zone(const char *name)
{
    setenv("TZ", name, 1);
    tzset();
}

static double parsed(const char *text)
{
    return WTF__parseDate((const uint8_t *)text, strlen(text));
}

static double parsed_as_utc(const char *text)
{
    return Bun__parseDateTimeString((const uint8_t *)text, strlen(text));
}

static double local_ms(int year, int month, int day, int hour, int minute)
{
    return Bun__gregorianDateTimeToMS(ctx, year, month, day, hour, minute, 0, 0, true);
}

static void reads_dates(void)
{
    zone("America/New_York");
    CHECK(parsed("Wed, 21 Oct 2015 07:28:00 GMT") == 1445412480000.0);
    CHECK(parsed("Wednesday, 21-Oct-15 07:28:00 GMT") == 1445412480000.0);
    CHECK(parsed("Sun Nov  6 08:49:37 1994") == 784129777000.0);
    CHECK(parsed("Wed, 09-Jun-2021 10:18:14 GMT") == 1623233894000.0);
    static const char *const not_legacy[] = { "2015-10-21T07:28:00.000Z", "2015-10-21T07:28:00", "2015-10-21", "0", "1 2", "2015" };
    for (size_t i = 0; i < sizeof(not_legacy) / sizeof(not_legacy[0]); i++)
        CHECK(isnan(parsed(not_legacy[i])));
    CHECK(parsed_as_utc("2015-10-21T07:28:00.000Z") == 1445412480000.0);
    CHECK(parsed("December 17, 1995 03:24:00") == 819188640000.0);
    CHECK(parsed("12/17/1995") == 819176400000.0);
    CHECK(parsed("Tue Mar 01 2022 10:00:00 GMT+0000") == 1646128800000.0);
    CHECK(parsed("Sun, 10 Mar 2024 03:00:00") == 1710054000000.0);
    CHECK(parsed_as_utc("2015-10-21T07:28:00") == 1445412480000.0);
    CHECK(parsed_as_utc("2015-10-21T07:28:00+03:00") == 1445401680000.0);
    static const char *const none[] = { "", "abc", "2015-13-01", "2015-10-21T25:00:00Z", "2015-10-21T24:00:01Z" };
    for (size_t i = 0; i < sizeof(none) / sizeof(none[0]); i++) {
        CHECK(isnan(parsed(none[i])));
        CHECK(isnan(parsed_as_utc(none[i])));
    }
    CHECK(parsed_as_utc("+275760-09-13T01:00:00+01:00") == 8.64e15);
    CHECK(parsed_as_utc("-271821-04-19T23:00:00-01:00") == -8.64e15);
    CHECK(isnan(parsed_as_utc("+275760-09-13T00:00:00-01:00")));
    CHECK(isnan(parsed_as_utc("+275760-09-13T00:00:01")));
    zone("Etc/GMT-3");
    CHECK(local_ms(275760, 9, 13, 3, 0) == 8.64e15);
    CHECK(local_ms(275760, 9, 13, 3, 1) == 8.64e15 + 60000);
    zone("America/New_York");
    char spaces[300];
    memset(spaces, ' ', sizeof(spaces));
    CHECK(isnan(WTF__parseDate((const uint8_t *)spaces, sizeof(spaces))));
}

static void reads_a_date_as_date_parse_does(void)
{
    zone("America/New_York");
    BunString text = ascii("Wed, 21 Oct 2015 07:28:00 GMT");
    CHECK(Bun__parseDate(ctx, &text) == 1445412480000.0);
    static const uint16_t wide[] = { '2', '0', '1', '5', '-', '1', '0', '-', '2', '1' };
    text = (BunString){ .tag = LK_BUN_STRING_SLICE, .impl.encoded = { .ptr = (const unsigned char *)((uintptr_t)wide | LK_SLICE_UTF16), .len = 10 } };
    CHECK(Bun__parseDate(ctx, &text) == 1445385600000.0);
    text = ascii("never");
    CHECK(isnan(Bun__parseDate(ctx, &text)));
    text = (BunString){ .tag = LK_BUN_STRING_EMPTY };
    CHECK(isnan(Bun__parseDate(ctx, &text)));
}

static void turns_fields_into_time(void)
{
    zone("America/New_York");
    CHECK(Bun__gregorianDateTimeToMS(ctx, 2024, 1, 1, 0, 0, 0, 0, false) == 1704067200000.0);
    CHECK(Bun__gregorianDateTimeToMS(ctx, 2024, 13, 1, 0, 0, 0, 7, false) == 1735689600007.0);
    CHECK(Bun__gregorianDateTimeToMS(ctx, 275760, 9, 13, 0, 0, 0, 0, false) == 8.64e15);
    CHECK(Bun__gregorianDateTimeToMS(ctx, 275760, 9, 13, 0, 1, 0, 0, false) == 8.64e15 + 60000);
    CHECK(Bun__gregorianDateTimeToMS(ctx, -271821, 4, 19, 0, 0, 0, 0, false) == -8.64e15 - 86400000);
    {
        int got[7];
        Bun__msToGregorianDateTime(ctx, 8.64e15 + 60000, false, &got[0], &got[1], &got[2], &got[3], &got[4], &got[5], &got[6]);
        CHECK(got[0] == 275760 && got[1] == 9 && got[2] == 13 && got[3] == 0 && got[4] == 1 && got[6] == 6);
    }
    CHECK(local_ms(2024, 1, 1, 0, 0) == 1704085200000.0);
    CHECK(local_ms(2024, 7, 15, 12, 30) == 1721061000000.0);
    CHECK(local_ms(1969, 12, 31, 23, 59) == 17940000.0);
    CHECK(local_ms(2024, 3, 10, 1, 59) == 1710053940000.0);
    CHECK(local_ms(2024, 3, 10, 2, 30) == 1710055800000.0);
    CHECK(local_ms(2024, 3, 10, 3, 0) == 1710054000000.0);
    CHECK(local_ms(2024, 3, 10, 3, 30) == 1710055800000.0);
    CHECK(local_ms(2024, 3, 10, 5, 0) == 1710061200000.0);
    CHECK(local_ms(2024, 11, 3, 0, 30) == 1730608200000.0);
    CHECK(local_ms(2024, 11, 3, 1, 30) == 1730611800000.0);
    CHECK(local_ms(2024, 11, 3, 2, 30) == 1730619000000.0);
    CHECK(isnan(local_ms(400000, 1, 1, 0, 0)));
    zone("UTC");
    CHECK(local_ms(2024, 7, 15, 12, 30) == 1721046600000.0);
}

static int got[7];

static void fields_of(double ms, bool local)
{
    Bun__msToGregorianDateTime(ctx, ms, local, &got[0], &got[1], &got[2], &got[3], &got[4], &got[5], &got[6]);
}

static bool are(int year, int month, int day, int hour, int minute, int second, int weekday)
{
    int expected[7] = { year, month, day, hour, minute, second, weekday };
    return !memcmp(got, expected, sizeof(got));
}

static void turns_time_into_fields(void)
{
    zone("America/New_York");
    fields_of(0, true);
    CHECK(are(1969, 12, 31, 19, 0, 0, 3));
    fields_of(0, false);
    CHECK(are(1970, 1, 1, 0, 0, 0, 4));
    fields_of(1700000000123.0, true);
    CHECK(are(2023, 11, 14, 17, 13, 20, 2));
    fields_of(-1, false);
    CHECK(are(1969, 12, 31, 23, 59, 59, 3));
    fields_of(NAN, false);
    CHECK(are(1970, 1, 1, 0, 0, 0, 4));
    CHECK(!JS_HasException(ctx));
}

static LkStringImpl *pattern_of(LkValue object, BunString *string)
{
    *string = JSC__RegExpObject__pattern(object);
    return string->tag == LK_BUN_STRING_IMPL ? string->impl.wtf : NULL;
}

static void reads_a_regexp_object(void)
{
    LkValue object = js("const source = /a\\/b/gimsuyd; source.lastIndex = 3; source");
    BunString string;
    LkStringImpl *impl = pattern_of(object, &string);
    CHECK(impl && impl->length == 4 && !memcmp(impl->characters, "a\\/b", 4));
    lk_impl_deref(impl);
    uint8_t letters[16];
    size_t count = JSC__RegExpObject__flags(object, letters);
    CHECK(count == 7 && !memcmp(letters, "dgimsuy", 7));
    CHECK(JSC__RegExpObject__flags(js("/(?:)/v"), letters) == 1 && letters[0] == 'v');
    impl = pattern_of(js("/\\u03b1|é/"), &string);
    CHECK(impl && impl->length == 8);
    lk_impl_deref(impl);
    impl = pattern_of(js("new RegExp('\\u03b1')"), &string);
    CHECK(impl && impl->length == 1 && *(const uint16_t *)impl->characters == 0x3b1);
    lk_impl_deref(impl);
    pattern_of(js("new RegExp('')"), &string);
    CHECK(string.tag == LK_BUN_STRING_EMPTY);
}

static void copies_a_regexp_object(void)
{
    LkValue object = js("const original = /a(b)/gi; original.lastIndex = 5; original.extra = 1; original");
    LkValue copy = JSC__RegExpObject__copy(object, ctx);
    give("copy", copy);
    CHECK(holds("copy !== original && copy.source === 'a(b)' && copy.flags === 'gi' && copy.lastIndex === 0 && !('extra' in copy)"));
    CHECK(holds("Object.getPrototypeOf(copy) === RegExp.prototype && copy.exec('xAB')[1] === 'B'"));
}

static void makes_a_regexp_object_from_strings(void)
{
    LkValue made = JSC__RegExpObject__tryCreate(ctx, js("'a+'"), js("'g'"));
    give("made", made);
    CHECK(holds("made instanceof RegExp && made.source === 'a+' && made.flags === 'g'"));
    made = JSC__RegExpObject__tryCreate(ctx, js("'x'.repeat(9000) + 'y'.repeat(9000)"), js("'i'"));
    give("made", made);
    CHECK(holds("made.source.length === 18000 && made.test('X'.repeat(9000) + 'Y'.repeat(9000))"));
    CHECK(JSC__RegExpObject__tryCreate(ctx, js("'('"), js("''")) == LK_EMPTY);
    CHECK(JSC__RegExpObject__tryCreate(ctx, js("'a'"), js("'gg'")) == LK_EMPTY);
    CHECK(JSC__RegExpObject__tryCreate(ctx, js("'a'"), js("'q'")) == LK_EMPTY);
    CHECK(!JS_HasException(ctx));
    js("made = undefined");
}

static const char own_zone[] = "one hour and 40 seconds";
static int own_zone_asked;

/// A whole file ends with its rule and a line feed.
bool Bun__isTimeZoneFile(const char *path, size_t length)
{
    char magic[4];
    FILE *file = strlen(path) == length ? fopen(path, "rb") : NULL;
    if (!file)
        return false;
    bool is_whole = fread(magic, 1, sizeof(magic), file) == sizeof(magic) && !memcmp(magic, "TZif", sizeof(magic))
        && !fseek(file, -1, SEEK_END) && fgetc(file) == '\n';
    fclose(file);
    return is_whole;
}

size_t Bun__timeZoneOfAlias(const char *name, size_t length, char *out, size_t capacity)
{
    static const char zone[] = "America/Los_Angeles";
    if (length != 10 || memcmp(name, "US/Pacific", 10) || capacity < sizeof(zone))
        return 0;
    memcpy(out, zone, sizeof(zone) - 1);
    return sizeof(zone) - 1;
}

bool Bun__isTimeZoneName(const char *name, size_t length)
{
    return length == 8 && !strncasecmp(name, "Own/Zone", length);
}

static const char *lacking_zone = "";

bool Bun__zoneFilesLack(const char *name, size_t length)
{
    return length == strlen(lacking_zone) && !memcmp(name, lacking_zone, length);
}

const void *Bun__ownTimeZoneOfProcess(void)
{
    const char *given = getenv("TZ");
    if (!given || strcasecmp(given, "Own/Zone"))
        return NULL;
    own_zone_asked++;
    return own_zone;
}

int Bun__offsetInOwnTimeZone(const void *zone, int64_t time)
{
    return zone == own_zone ? time < 0 ? 3640 : 7200 : 0;
}

static bool uses_zone(const char *name)
{
    EncodedSlice slice = latin1(name);
    return JSGlobalObject__setTimeZone(ctx, &slice);
}

static void changes_the_time_zone(void)
{
    char at_start[64];
    snprintf(at_start, sizeof(at_start), "%s", getenv("TZ"));
    CHECK(uses_zone("Asia/Tokyo") && holds("new Date(0).getHours() === 9 && new Date(0).getTimezoneOffset() === -540"));
    CHECK(uses_zone("America/New_York") && holds("new Date(0).getHours() === 19 && new Date(2024, 6, 1).getTimezoneOffset() === 240"));
    CHECK(uses_zone("Etc/UTC") && holds("new Date(0).getHours() === 0"));
    CHECK(uses_zone("Asia/Tokyo") && uses_zone("Z") && holds("new Date(0).getHours() === 0"));
    static const uint16_t wide[] = { 'E', 'u', 'r', 'o', 'p', 'e', '/', 'P', 'a', 'r', 'i', 's' };
    EncodedSlice slice = { (const unsigned char *)((uintptr_t)wide | LK_SLICE_UTF16), 12 };
    CHECK(JSGlobalObject__setTimeZone(ctx, &slice) && holds("new Date(2024, 0, 1).getTimezoneOffset() === -60"));
    static const char *const refused[] = {
        "Nowhere/City",
#ifndef __APPLE__
        "america/new_york",
#endif
        "../etc/passwd", "/etc/localtime", ":/etc/localtime", "Europe/", "Europe", "a b", "Asia/../UTC" };
    for (size_t i = 0; i < countof(refused); i++)
        CHECK(!uses_zone(refused[i]) && holds("new Date(2024, 0, 1).getTimezoneOffset() === -60"));
    CHECK(uses_zone("US:Pacific") && !strcmp(getenv("TZ"), "America/Los_Angeles"));
    CHECK(!uses_zone("Europe:Paris") && !strcmp(getenv("TZ"), "America/Los_Angeles"));
    CHECK(JSGlobalObject__setTimeZone(ctx, &slice));
    setenv("TZDIR", "/nowhere", 1);
    CHECK(!uses_zone("Asia/Tokyo") && holds("new Date(2024, 0, 1).getTimezoneOffset() === -60"));
    setenv("TZDIR", "", 1);
    CHECK(uses_zone("Asia/Tokyo") && holds("new Date(0).getHours() === 9"));
    unsetenv("TZDIR");
    static const char *const offsets[] = { "GMT+5", "GMT0", "GMT-05:30", "GMT+5:30:00", "GMT+2359", "GMT+235959" };
    for (size_t i = 0; i < countof(offsets); i++) {
        CHECK(uses_zone("Asia/Tokyo") && uses_zone(offsets[i]) && !strcmp(getenv("TZ"), "UTC"));
        CHECK(holds("new Date(0).getTimezoneOffset() === 0"));
    }
    static const char *const malformed[] = { "GMT+", "GMT+5:", "GMT+5::30", "GMT+99", "GMT+24", "GMT+005:30", "GMT+5:60", "GMT+1260",
        "GMT+5:30:0", "GMT+5:30:00:00", "GMT+1234567" };
    for (size_t i = 0; i < countof(malformed); i++)
        CHECK(uses_zone("Asia/Tokyo") && !uses_zone(malformed[i]) && holds("new Date(0).getHours() === 9"));
    lacking_zone = "Europe/Paris";
    CHECK(uses_zone("Asia/Tokyo") && !uses_zone("Europe/Paris") && !strcmp(getenv("TZ"), "Asia/Tokyo"));
    lacking_zone = "";
    CHECK(uses_zone("") && !strcmp(getenv("TZ"), at_start));
}

static void keeps_the_seconds_of_an_old_zone(void)
{
    zone("Europe/Berlin");
    CHECK(holds("new Date(-2524521600000).getMinutes() === 53 && new Date(-2524521600000).getSeconds() === 28"));
    CHECK(holds("new Date(-2524521600000).getTimezoneOffset() === -53"));
    CHECK(holds("new Date(1890, 0, 1).getTime() === -2524524808000"));
    CHECK(holds("Date.parse('1890-01-01T00:00:00') === -2524524808000"));
    CHECK(parsed("January 1, 1890 00:00:00") == -2524524808000.0);
    CHECK(local_ms(1890, 1, 1, 0, 0) == -2524524808000.0);
}

static void *hours_in_thread(void *hours)
{
    time_t time = 86400;
    struct tm fields;
    *(long *)hours = localtime_r(&time, &fields)->tm_gmtoff / 3600;
    return NULL;
}

static void uses_a_zone_that_the_system_has_no_file_for(void)
{
    own_zone_asked = 0;
    CHECK(uses_zone("Own/Zone") && !strcmp(getenv("TZ"), "Own/Zone") && own_zone_asked == 0);
    CHECK(holds("new Date(0).getHours() === 2 && new Date(0).getTimezoneOffset() === -120") && own_zone_asked == 1);
    CHECK(holds("new Date(-7200000).getHours() === 23 && new Date(-7200000).getTimezoneOffset() === -60"));
    CHECK(holds("new Date(2024, 0, 1, 12).getTime() === Date.UTC(2024, 0, 1, 10)") && own_zone_asked == 1);
    CHECK(services_utc_of_local(86400000) == 86400000 - 7200000);
    long hours = 0;
    pthread_t thread;
    CHECK(!pthread_create(&thread, NULL, hours_in_thread, &hours) && !pthread_join(thread, NULL) && hours == 2);
    CHECK(!uses_zone("Nowhere/City") && holds("new Date(0).getHours() === 2"));
    CHECK(uses_zone("Asia/Tokyo") && holds("new Date(0).getHours() === 9") && own_zone_asked == 1);
    CHECK(uses_zone("own/zone") && holds("new Date(0).getHours() === 2") && own_zone_asked == 2);
    CHECK(uses_zone("") && uses_zone("Asia/Tokyo") && holds("new Date(0).getHours() === 9"));
}

static void does_not_trust_a_zone_file_that_is_cut_off(void)
{
    char folder[] = "/tmp/lokma-zones-XXXXXX", part[64], path[64], bytes[300];
    CHECK(mkdtemp(folder));
    snprintf(part, sizeof(part), "%s/Own", folder);
    snprintf(path, sizeof(path), "%s/Own/Zone", folder);
    FILE *whole = fopen("/usr/share/zoneinfo/Europe/Berlin", "rb");
    CHECK(whole && fread(bytes, 1, sizeof(bytes), whole) == sizeof(bytes) && !fclose(whole));
    FILE *cut = mkdir(part, 0700) ? NULL : fopen(path, "wb");
    CHECK(cut && fwrite(bytes, 1, sizeof(bytes), cut) == sizeof(bytes) && !fclose(cut));
    setenv("TZDIR", folder, 1);
    own_zone_asked = 0;
    CHECK(uses_zone("Own/Zone") && holds("new Date(0).getHours() === 2") && own_zone_asked == 1);
    unsetenv("TZDIR");
    CHECK(uses_zone(""));
    CHECK(!unlink(path) && !rmdir(part) && !rmdir(folder));
}

static void goes_by_its_own_zone_and_not_by_a_file_of_the_system(void)
{
    char folder[] = "/tmp/lokma-zones-XXXXXX", part[64], path[64], bytes[8192];
    CHECK(mkdtemp(folder));
    snprintf(part, sizeof(part), "%s/Own", folder);
    snprintf(path, sizeof(path), "%s/Own/Zone", folder);
    FILE *other = fopen("/usr/share/zoneinfo/Europe/Berlin", "rb");
    size_t length = other ? fread(bytes, 1, sizeof(bytes), other) : 0;
    CHECK(length && length < sizeof(bytes) && !fclose(other));
    FILE *false_file = mkdir(part, 0700) ? NULL : fopen(path, "wb");
    CHECK(false_file && fwrite(bytes, 1, length, false_file) == length && !fclose(false_file));
    setenv("TZDIR", folder, 1);
    CHECK(uses_zone("Own/Zone") && holds("new Date(0).getTimezoneOffset() === -120"));
    CHECK(uses_zone("right/Own/Zone") && uses_zone("posix/Own/Zone") && !uses_zone("right/Nowhere/City"));
    CHECK(uses_zone(""));
    zone("Own/Zone");
    atomic_store(&services_own_zone, NULL);
    CHECK(holds("new Date(0).getTimezoneOffset() === -120"));
    unsetenv("TZDIR");
    CHECK(uses_zone(""));
    CHECK(!unlink(path) && !rmdir(part) && !rmdir(folder));
}

RUN_TESTS(
    { "creates and tests", creates_and_tests },
    { "refuses a pattern that is not valid", refuses_a_pattern_that_is_not_valid },
    { "gives the groups", gives_the_groups },
    { "reads a RegExp object", reads_a_regexp_object },
    { "copies a RegExp object", copies_a_regexp_object },
    { "makes a RegExp object from strings", makes_a_regexp_object_from_strings },
    { "reads dates", reads_dates },
    { "reads a date as Date.parse does", reads_a_date_as_date_parse_does },
    { "turns fields into time", turns_fields_into_time },
    { "turns time into fields", turns_time_into_fields },
    { "changes the time zone", changes_the_time_zone },
    { "keeps the seconds of an old zone", keeps_the_seconds_of_an_old_zone },
    { "uses a zone that the system has no file for", uses_a_zone_that_the_system_has_no_file_for },
    { "does not trust a zone file that is cut off", does_not_trust_a_zone_file_that_is_cut_off },
    { "goes by its own zone and not by a file of the system", goes_by_its_own_zone_and_not_by_a_file_of_the_system })
