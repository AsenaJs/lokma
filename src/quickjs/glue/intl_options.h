/// What the functions of ECMA-402 read: the list of locales (`CanonicalizeLocaleList`) and options (`GetOption`).

#ifndef LOKMA_INTL_OPTIONS_H
#define LOKMA_INTL_OPTIONS_H

#include <locale.h>

/// Other codes of the languages, as the stock Bun reads them.
static const char intl_options_language_aliases[] =
    " iw>he in>id ji>yi mo>ro adp>dz aar>aa afr>af amh>am ara>ar asm>as aze>az bel>be ben>bn bod>bo bos>bs bre>br bul>bg"
    " cat>ca ces>cs cym>cy dan>da deu>de dzo>dz ell>el eng>en epo>eo est>et ewe>ee fao>fo fas>fa fin>fi fra>fr fry>fy"
    " ful>ff gle>ga glg>gl guj>gu hau>ha heb>he hin>hi hrv>hr hun>hu hye>hy ibo>ig ind>id isl>is ita>it jpn>ja kal>kl"
    " kan>kn kat>ka kaz>kk khm>km kir>ky kor>ko kur>ku lao>lo lav>lv lin>ln lit>lt ltz>lb mal>ml mar>mr mkd>mk mlt>mt"
    " mol>ro mon>mn msa>ms mya>my nep>ne nld>nl nno>nn nob>nb nor>no ori>or orm>om pan>pa pol>pl por>pt pus>ps ron>ro"
    " rus>ru san>sa sin>si slk>sk slv>sl sme>se sot>st spa>es sqi>sq srp>sr swa>sw swe>sv tam>ta tel>te tha>th ton>to"
    " tsn>tn tuk>tk tur>tr uig>ug ukr>uk urd>ur uzb>uz vie>vi wol>wo xho>xh yid>yi yor>yo zho>zh zul>zu ";

enum { INTL_OPTIONS_CONSTRUCTORS = 3 };

/// What the unit `intl_object` keeps of `Intl` in a realm. It is here because a list of locales is read with it.
typedef struct IntlOptionsRealm {
    bool is_made;
    JSValue object;
    JSValue constructors[INTL_OPTIONS_CONSTRUCTORS];
    /// `%Intl%.[[FallbackSymbol]]`: where a format called without `new` on an object of its own class stays.
    JSValue fallback;
    /// Our `Intl.DurationFormat`, for `toLocaleString` of a `Temporal.Duration`.
    JSValue duration_format;
} IntlOptionsRealm;

/// What `Intl` keeps for all realms of a runtime.
typedef struct IntlOptionsRuntime {
    const LkClass *classes[INTL_OPTIONS_CONSTRUCTORS];
    /// The private name under which an `Intl.Locale` has its tag, so that each realm knows the ones of all.
    JSAtom locale_tag;
} IntlOptionsRuntime;

size_t Bun__intlLeftOut(uint8_t *out, size_t capacity);

/// Throws the error of a language that was asked for and was left out of the executable, if that is what happened. English
/// is always there, but not each of its forms.
static bool intl_options_throw_left_out(JSContext *ctx)
{
    uint8_t language[16];
    int length = Bun__intlLeftOut(language, sizeof(language));
    if (!length)
        return false;
    if (length == 2 && !memcmp(language, "en", 2)) {
        JS_ThrowRangeError(ctx, "this form of the language \"en\", such as another calendar or numbering system, was left out of this executable. To keep it, build with --keep=locale:en");
        return true;
    }
    JS_ThrowRangeError(ctx, "the language \"%.*s\" was left out of this executable, because nothing in the program names it. To keep it, build with --keep=locale:%.*s", length, (const char *)language, length, (const char *)language);
    return true;
}

static void intl_options_runtime_release(JSRuntime *rt, void *state)
{
    IntlOptionsRuntime *runtime = state;
    JS_FreeAtomRT(rt, runtime->locale_tag);
    runtime->locale_tag = JS_ATOM_NULL;
}

static const LkStateOps intl_options_runtime_ops = {
    .size = sizeof(IntlOptionsRuntime),
    .release = intl_options_runtime_release,
};

static IntlOptionsRuntime *intl_options_runtime(JSRuntime *rt)
{
    return lk_runtime_state(rt, LK_UNIT_INTL, &intl_options_runtime_ops);
}

static void intl_options_mark(JSRuntime *rt, void *state, JS_MarkFunc *mark)
{
    IntlOptionsRealm *realm = state;
    if (!realm->is_made)
        return;
    for (int i = 0; i < INTL_OPTIONS_CONSTRUCTORS; i++)
        JS_MarkValue(rt, realm->constructors[i], mark);
    JS_MarkValue(rt, realm->fallback, mark);
    JS_MarkValue(rt, realm->object, mark);
    JS_MarkValue(rt, realm->duration_format, mark);
}

static void intl_options_release(JSRuntime *rt, void *state)
{
    IntlOptionsRealm *realm = state;
    if (!realm->is_made)
        return;
    realm->is_made = false;
    for (int i = 0; i < INTL_OPTIONS_CONSTRUCTORS; i++)
        JS_FreeValueRT(rt, realm->constructors[i]);
    JS_FreeValueRT(rt, realm->fallback);
    JS_FreeValueRT(rt, realm->object);
    JS_FreeValueRT(rt, realm->duration_format);
}

static const LkStateOps intl_options_realm_ops = {
    .size = sizeof(IntlOptionsRealm),
    .mark = intl_options_mark,
    .release = intl_options_release,
};

static IntlOptionsRealm *intl_options_realm(JSContext *ctx)
{
    return lk_state(ctx, LK_UNIT_INTL, &intl_options_realm_ops);
}

/// What a tag of the list says.
typedef struct IntlOptionsTag {
    /// Its code of two or three letters, the current one, or empty.
    char language[4];
    /// The whole tag in lower case, as long as the visit lasts.
    const char *text;
    size_t length;
} IntlOptionsTag;

typedef struct IntlOptionsSubtags {
    const char *next;
    const char *end;
    const char *start;
    size_t length;
} IntlOptionsSubtags;

/// Moves to the next subtag. `length` is 0 after the last.
static void intl_options_advance(IntlOptionsSubtags *subtags)
{
    subtags->start = subtags->next;
    subtags->length = 0;
    if (!subtags->next)
        return;
    while (subtags->next < subtags->end && *subtags->next != '-')
        subtags->next++;
    subtags->length = subtags->next - subtags->start;
    subtags->next = subtags->next < subtags->end ? subtags->next + 1 : NULL;
}

static bool intl_options_is_alpha(const IntlOptionsSubtags *s, size_t at_least, size_t at_most)
{
    if (s->length < at_least || s->length > at_most)
        return false;
    for (size_t i = 0; i < s->length; i++)
        if (s->start[i] < 'a' || s->start[i] > 'z')
            return false;
    return true;
}

static bool intl_options_is_alphanumeric(const IntlOptionsSubtags *s, size_t at_least, size_t at_most)
{
    if (s->length < at_least || s->length > at_most)
        return false;
    for (size_t i = 0; i < s->length; i++)
        if (!(s->start[i] >= 'a' && s->start[i] <= 'z') && !is_digit(s->start[i]))
            return false;
    return true;
}

static bool intl_options_is_language(const IntlOptionsSubtags *s)
{
    return intl_options_is_alpha(s, 2, 3) || intl_options_is_alpha(s, 5, 8);
}

static bool intl_options_is_variant(const IntlOptionsSubtags *s)
{
    return intl_options_is_alphanumeric(s, 5, 8) || (intl_options_is_alphanumeric(s, 4, 4) && is_digit(s->start[0]));
}

/// Reads the script, the region and the variants after a language. `false` for a variant that is there twice.
static bool intl_options_parse_language_rest(IntlOptionsSubtags *s)
{
    if (intl_options_is_alpha(s, 4, 4))
        intl_options_advance(s);
    if (intl_options_is_alpha(s, 2, 2) || (s->length == 3 && is_digit(s->start[0]) && is_digit(s->start[1]) && is_digit(s->start[2])))
        intl_options_advance(s);
    IntlOptionsSubtags first = *s;
    while (intl_options_is_variant(s)) {
        for (IntlOptionsSubtags seen = first; seen.start != s->start; intl_options_advance(&seen))
            if (seen.length == s->length && !memcmp(seen.start, s->start, s->length))
                return false;
        intl_options_advance(s);
    }
    return true;
}

/// The extension "u": attributes, then keywords of a key and its types.
static bool intl_options_parse_unicode_extension(IntlOptionsSubtags *s)
{
    size_t subtags = 0;
    for (; intl_options_is_alphanumeric(s, 3, 8); subtags++)
        intl_options_advance(s);
    while (s->length == 2) {
        if (!intl_options_is_alphanumeric(s, 2, 2) || is_digit(s->start[1]))
            return false;
        intl_options_advance(s);
        while (intl_options_is_alphanumeric(s, 3, 8))
            intl_options_advance(s);
        subtags++;
    }
    return subtags > 0;
}

/// The extension "t": the language that a text came from, then fields of a key and its values.
static bool intl_options_parse_transformed_extension(IntlOptionsSubtags *s)
{
    bool has_language = intl_options_is_language(s);
    if (has_language) {
        intl_options_advance(s);
        if (!intl_options_parse_language_rest(s))
            return false;
    }
    size_t fields = 0;
    while (s->length == 2 && s->start[0] >= 'a' && s->start[0] <= 'z' && is_digit(s->start[1])) {
        intl_options_advance(s);
        if (!intl_options_is_alphanumeric(s, 3, 8))
            return false;
        while (intl_options_is_alphanumeric(s, 3, 8))
            intl_options_advance(s);
        fields++;
    }
    return has_language || fields > 0;
}

/// `tag` is in lower case. Returns whether it is a Unicode BCP 47 locale identifier, and fills `locale` with what it says.
static bool intl_options_parse_tag(const char *tag, size_t length, IntlOptionsTag *locale)
{
    IntlOptionsSubtags s = { .next = tag, .end = tag + length };
    intl_options_advance(&s);
    if (!intl_options_is_language(&s))
        return false;
    *locale = (IntlOptionsTag){ 0 };
    if (s.length <= 3)
        memcpy(locale->language, s.start, s.length);
    intl_options_advance(&s);
    if (!intl_options_parse_language_rest(&s))
        return false;
    uint64_t singletons = 0;
    while (s.length == 1 && intl_options_is_alphanumeric(&s, 1, 1)) {
        char singleton = s.start[0];
        intl_options_advance(&s);
        if (singleton == 'x') {
            size_t subtags = 0;
            for (; intl_options_is_alphanumeric(&s, 1, 8); subtags++)
                intl_options_advance(&s);
            if (!subtags)
                return false;
            break;
        }
        uint64_t bit = 1ull << (is_digit(singleton) ? singleton - '0' : singleton - 'a' + 10);
        if (singletons & bit)
            return false;
        singletons |= bit;
        if (singleton == 'u') {
            if (!intl_options_parse_unicode_extension(&s))
                return false;
        } else if (singleton == 't') {
            if (!intl_options_parse_transformed_extension(&s))
                return false;
        } else {
            if (!intl_options_is_alphanumeric(&s, 2, 8))
                return false;
            while (intl_options_is_alphanumeric(&s, 2, 8))
                intl_options_advance(&s);
        }
    }
    if (s.start)
        return false;
    char spaced[6];
    snprintf(spaced, sizeof(spaced), " %s>", locale->language);
    const char *alias = locale->language[0] ? strstr(intl_options_language_aliases, spaced) : NULL;
    if (alias) {
        memcpy(locale->language, alias + strlen(spaced), 2);
        locale->language[2] = 0;
    }
    return true;
}

/// `ToString`, then the UTF-8 of it. `JS_ToCStringLen` alone would read the `message` of an error whose `toString` throws.
static const char *intl_options_to_utf8(JSContext *ctx, JSValueConst value, size_t *length)
{
    JSValue text = JS_ToString(ctx, value);
    if (JS_IsException(text))
        return NULL;
    const char *utf8 = JS_ToCStringLen(ctx, length, text);
    JS_FreeValue(ctx, text);
    return utf8;
}

/// What is called for each tag of a list of locales, in its order.
typedef void IntlOptionsVisit(void *opaque, const IntlOptionsTag *tag);

/// Checks a tag of the list and shows it to `visit`.
static bool intl_options_add_tag(JSContext *ctx, JSValueConst value, IntlOptionsVisit *visit, void *opaque)
{
    size_t length;
    const char *tag = intl_options_to_utf8(ctx, value, &length);
    if (!tag)
        return false;
    char *lower = js_malloc(ctx, length + 1);
    bool is_valid = false;
    if (lower) {
        for (size_t i = 0; i <= length; i++)
            lower[i] = tag[i] >= 'A' && tag[i] <= 'Z' ? tag[i] - 'A' + 'a' : tag[i];
        IntlOptionsTag parsed;
        is_valid = intl_options_parse_tag(lower, length, &parsed);
        parsed.text = lower;
        parsed.length = length;
        if (is_valid)
            visit(opaque, &parsed);
        else
            JS_ThrowRangeError(ctx, "invalid language tag: %s", tag);
        js_free(ctx, lower);
    }
    JS_FreeCString(ctx, tag);
    return is_valid;
}

/// The tag of an `Intl.Locale`, `undefined` for another value.
static JSValue intl_options_locale_tag(JSContext *ctx, JSValueConst value)
{
    JSAtom name = intl_options_runtime(JS_GetRuntime(ctx))->locale_tag;
    if (name == JS_ATOM_NULL || !JS_IsObject(value))
        return JS_UNDEFINED;
    JSProperty *property;
    return find_own_property(&property, JS_VALUE_GET_OBJ(value), name) ? js_dup(property->u.value) : JS_UNDEFINED;
}

/// `CanonicalizeLocaleList`. False with an exception.
static bool intl_options_read_locales(JSContext *ctx, JSValueConst locales, IntlOptionsVisit *visit, void *opaque)
{
    if (JS_IsUndefined(locales))
        return true;
    if (JS_IsString(locales))
        return intl_options_add_tag(ctx, locales, visit, opaque);
    JSValue locale = intl_options_locale_tag(ctx, locales);
    if (!JS_IsUndefined(locale)) {
        bool is_added = intl_options_add_tag(ctx, locale, visit, opaque);
        JS_FreeValue(ctx, locale);
        return is_added;
    }
    JSValue list = JS_ToObject(ctx, locales);
    if (JS_IsException(list))
        return false;
    int64_t length;
    bool is_done = !JS_GetLength(ctx, list, &length);
    for (int64_t i = 0; is_done && i < length; i++) {
        JSAtom index = JS_NewAtomInt64(ctx, i);
        int has = index == JS_ATOM_NULL ? -1 : JS_HasProperty(ctx, list, index);
        if (has > 0) {
            JSValue value = JS_GetProperty(ctx, list, index);
            if (JS_IsException(value))
                is_done = false;
            else if (!JS_IsString(value) && !JS_IsObject(value)) {
                JS_ThrowTypeError(ctx, "locale value must be a string or object");
                is_done = false;
            } else {
                JSValue tag = intl_options_locale_tag(ctx, value);
                is_done = intl_options_add_tag(ctx, JS_IsUndefined(tag) ? value : tag, visit, opaque);
                JS_FreeValue(ctx, tag);
            }
            JS_FreeValue(ctx, value);
        } else if (has < 0 || js_poll_interrupts(ctx))
            is_done = false;
        JS_FreeAtom(ctx, index);
    }
    JS_FreeValue(ctx, list);
    return is_done;
}

/// Whether a call that names no locale gets `en-US`: unless native code of the program has set another one with `setlocale`.
/// The encoding behind the dot does not count, so `C.UTF-8` is `C`.
static bool intl_options_has_english_default(void)
{
    static const char *const names[] = { "", "C", "POSIX", "en_US" };
    const char *name = setlocale(LC_CTYPE, NULL);
    size_t length = name ? strcspn(name, ".") : 0;
    for (size_t i = 0; i < countof(names); i++) {
        if (strlen(names[i]) == length && !memcmp(names[i], name ? name : "", length))
            return true;
    }
    return false;
}

/// The tags of a list of locales in lower case, each followed by a NUL. It stays empty if the first one is `en-US` and a call
/// gets that anyway.
typedef struct IntlOptionsTags {
    DynBuf tags;
    bool is_american;
} IntlOptionsTags;

static void intl_options_keep_tag(void *opaque, const IntlOptionsTag *tag)
{
    IntlOptionsTags *list = opaque;
    if (list->is_american)
        return;
    if (!list->tags.size && tag->length == 5 && !memcmp(tag->text, "en-us", 5) && intl_options_has_english_default()) {
        list->is_american = true;
        return;
    }
    dbuf_put(&list->tags, (const uint8_t *)tag->text, tag->length);
    dbuf_putc(&list->tags, 0);
}

/// `GetOption` for a text. Returns 1 and the text, which the caller frees, 0 if there is none, -1 with an exception.
static int intl_options_text(JSContext *ctx, JSValueConst options, const char *name, const char **text, size_t *length)
{
    *text = NULL;
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsUndefined(value))
        return 0;
    if (JS_IsException(value))
        return -1;
    *text = intl_options_to_utf8(ctx, value, length);
    JS_FreeValue(ctx, value);
    return *text ? 1 : -1;
}

/// The position of the value of the option in `values`, -1 if there is none, -2 with an exception.
static int intl_options_choice(JSContext *ctx, JSValueConst options, const char *name, const char *const *values, int count, const char *message)
{
    const char *text;
    size_t length;
    int found = intl_options_text(ctx, options, name, &text, &length);
    if (found <= 0)
        return found ? -2 : -1;
    int choice = -2;
    for (int i = 0; i < count; i++)
        if (length == strlen(values[i]) && !memcmp(text, values[i], length))
            choice = i;
    if (choice == -2)
        JS_ThrowRangeError(ctx, "%s", message);
    JS_FreeCString(ctx, text);
    return choice;
}

/// 0 or 1, -1 if there is none, -2 with an exception.
static int intl_options_boolean(JSContext *ctx, JSValueConst options, const char *name)
{
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsUndefined(value))
        return -1;
    if (JS_IsException(value))
        return -2;
    return JS_ToBoolFree(ctx, value);
}

static bool intl_options_is_type(const char *text, size_t length)
{
    IntlOptionsSubtags s = { .next = text, .end = text + length };
    do {
        intl_options_advance(&s);
        for (size_t i = 0; i < s.length; i++)
            if (!((s.start[i] | 0x20) >= 'a' && (s.start[i] | 0x20) <= 'z') && !is_digit(s.start[i]))
                return false;
        if (s.length < 3 || s.length > 8)
            return false;
    } while (s.next);
    return true;
}

#endif
