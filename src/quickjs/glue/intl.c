#include <stdatomic.h>

/// The ranges of the General_Category M of libunicode, made at the first question. `NULL` until then.
static _Atomic(CharRange *) intl_marks;

static void *intl_realloc(void *opaque, void *memory, size_t size)
{
    if (size == 0) {
        free(memory);
        return NULL;
    }
    return realloc(memory, size);
}

static const CharRange *intl_load_marks(void)
{
    CharRange *marks = malloc(sizeof(*marks));
    if (!marks)
        return NULL;
    cr_init(marks, NULL, intl_realloc);
    CharRange *winner = NULL;
    if (unicode_general_category(marks, "M") == 0 && atomic_compare_exchange_strong(&intl_marks, &winner, marks))
        return marks;
    cr_free(marks);
    free(marks);
    return winner;
}

/// The marks that Unicode 18 adds, which the engine's tables do not have yet.
static const uint32_t intl_new_marks[][2] = {
    { 0x5c8, 0x5c9 }, { 0xb53, 0xb54 }, { 0x1ade, 0x1adf }, { 0x1aec, 0x1af0 }, { 0x10ecb, 0x10ecf },
    { 0x10ef0, 0x10ef9 }, { 0x11df0, 0x11df0 }, { 0x1d127, 0x1d128 }, { 0x1d250, 0x1d252 },
    { 0x1d25b, 0x1d25c }, { 0x1d25f, 0x1d25f }, { 0x1d280, 0x1d281 },
};

bool Bun__isMark(uint32_t code_point)
{
    for (size_t i = 0; i < countof(intl_new_marks) && code_point >= intl_new_marks[i][0]; i++)
        if (code_point <= intl_new_marks[i][1])
            return true;
    const CharRange *marks = atomic_load(&intl_marks);
    if (!marks)
        marks = intl_load_marks();
    if (!marks)
        abort();
    int low = 0;
    int high = marks->len;
    while (low < high) {
        int middle = low + (high - low) / 2;
        if (marks->points[middle] <= code_point)
            low = middle + 1;
        else
            high = middle;
    }
    return low & 1;
}

bool Bun__isIDStart(uint32_t code_point)
{
    return lre_is_id_start(code_point);
}

bool Bun__isIDContinue(uint32_t code_point)
{
    return lre_is_id_continue(code_point);
}

/// `form`: 0 is NFC, 1 is NFD, 2 is NFKC, 3 is NFKD. Returns the length of the normalized text, which is written to `out`
/// if it fits in `capacity`. Returns a negative number on failure.
int32_t Bun__normalizeUTF16(uint8_t form, const uint16_t *text, size_t length, uint16_t *out, size_t capacity)
{
    static const UnicodeNormalizationEnum forms[] = { UNICODE_NFC, UNICODE_NFD, UNICODE_NFKC, UNICODE_NFKD };
    if (length > INT32_MAX / sizeof(uint32_t))
        return -1;
    uint32_t *source = malloc((length ? length : 1) * sizeof(*source));
    if (!source)
        return -1;
    int count = 0;
    for (size_t i = 0; i < length;) {
        uint32_t c = text[i++];
        if (is_hi_surrogate(c) && i < length && is_lo_surrogate(text[i]))
            c = from_surrogate(c, text[i++]);
        source[count++] = c;
    }
    uint32_t *normalized;
    count = unicode_normalize(&normalized, source, count, forms[form & 3], NULL, intl_realloc);
    free(source);
    if (count < 0)
        return -1;
    size_t written = 0;
    for (int i = 0; i < count; i++)
        written += normalized[i] > 0xffff ? 2 : 1;
    if (written <= capacity) {
        for (int i = 0; i < count; i++) {
            uint32_t c = normalized[i];
            if (c > 0xffff) {
                *out++ = get_hi_surrogate(c);
                *out++ = get_lo_surrogate(c);
            } else {
                *out++ = c;
            }
        }
    }
    free(normalized);
    return written > INT32_MAX ? -1 : (int32_t)written;
}
