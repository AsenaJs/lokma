#ifndef STABLE_SORT_H
#define STABLE_SORT_H

/// The sort for a comparator that a script brings. It calls the comparator as often, with the same pairs and in the same
/// order as JavaScriptCore, because programs see that: a comparator that never answers 0 (`a < b ? -1 : 1`) keeps equal
/// elements in their order only if it is asked about the later element first.
///
/// The algorithm is the one of WebKit, Source/JavaScriptCore/runtime/StableSort.h, branch main of December 2026: powersort
/// (Munro and Wild, ESA 2018) over runs that a binary insertion sort lengthens, with the galloping merge of CPython's
/// listsort. Copyright (C) 2024-2026 Apple Inc. and (C) 2018-2026 the V8 project authors, BSD-2-Clause; Copyright (c)
/// 2001-2018 Python Software Foundation, PSF License.

/// One call of a sort. `less` says 1, 0 or -1 for an exception, and `gallops` is off for typed arrays.
typedef struct JSStableSort {
    int (*less)(struct JSStableSort *s, JSValueConst a, JSValueConst b);
    JSContext *ctx;
    JSValueConst method;
    size_t min_gallop;
    bool gallops;
} JSStableSort;

/// A run that waits to be merged: its first index and the power of the border behind it.
typedef struct JSSortedRun {
    size_t begin;
    int power;
} JSSortedRun;

enum {
    JS_SORT_SHORT = 8,
    JS_SORT_RUN = 64,
    JS_SORT_GALLOP = 7,
};

/// Sorts `length` elements of which the first `sorted` are in order.
static int js_sort_insert(JSStableSort *s, JSValue *array, size_t length, size_t sorted)
{
    for (size_t i = sorted; i < length; i++) {
        JSValue value = array[i];
        size_t left = 0, right = i;
        while (left < right) {
            size_t middle = left + (right - left) / 2;
            int less = s->less(s, value, array[middle]);
            if (less < 0)
                return -1;
            if (less)
                right = middle;
            else
                left = middle + 1;
        }
        memmove(array + left + 1, array + left, (i - left) * sizeof(*array));
        array[left] = value;
    }
    return 0;
}

/// Gives the end of the run that starts at `begin`: what is in order already, or falls all the way and is turned round,
/// lengthened to JS_SORT_RUN elements if it is short.
static int js_sort_run(JSStableSort *s, JSValue *array, size_t begin, size_t length, size_t *pend)
{
    size_t end = begin + 1;
    int less;

    if (end < length) {
        int falls = s->less(s, array[end], array[end - 1]);
        if (falls < 0)
            return -1;
        for (end++; end < length; end++) {
            less = s->less(s, array[end], array[end - 1]);
            if (less < 0)
                return -1;
            if (less != falls)
                break;
        }
        if (falls) {
            for (size_t i = begin, j = end - 1; i < j; i++, j--) {
                JSValue value = array[i];
                array[i] = array[j];
                array[j] = value;
            }
        }
    }
    if (end - begin <= JS_SORT_SHORT) {
        size_t size = length - begin < JS_SORT_RUN ? length - begin : JS_SORT_RUN;
        if (js_sort_insert(s, array + begin, size, end - begin))
            return -1;
        end = begin + size;
    }
    for (; end < length; end++) {
        less = s->less(s, array[end], array[end - 1]);
        if (less < 0)
            return -1;
        if (less)
            break;
    }
    *pend = end;
    return 0;
}

/// Whether `key` belongs before `element`: with `after_equals` only if it is less, otherwise also if both are equal.
static int js_sort_before(JSStableSort *s, JSValueConst key, JSValueConst element, bool after_equals)
{
    int less = after_equals ? s->less(s, key, element) : s->less(s, element, key);
    return less < 0 ? -1 : after_equals ? less : !less;
}

/// Finds the place of `key` in a run, behind or before the elements that are equal to it, in steps that double from `hint` on.
static int js_sort_gallop(JSStableSort *s, JSValueConst key, const JSValue *run, size_t length, size_t hint, bool after_equals, size_t *pplace)
{
    size_t last = 0, offset = 1, most;
    int before = js_sort_before(s, key, run[hint], after_equals);

    if (before < 0)
        return -1;
    most = before ? hint + 1 : length - hint;
    while (offset < most) {
        int next = js_sort_before(s, key, before ? run[hint - offset] : run[hint + offset], after_equals);
        if (next < 0)
            return -1;
        if (next != before)
            break;
        last = offset;
        offset = offset * 2 + 1 < most ? offset * 2 + 1 : most;
    }
    if (before) {
        size_t nearer = last;
        last = hint + 1 - offset;
        offset = hint - nearer;
    } else {
        last += hint + 1;
        offset += hint;
    }
    while (last < offset) {
        size_t middle = last + (offset - last) / 2;
        int next = js_sort_before(s, key, run[middle], after_equals);
        if (next < 0)
            return -1;
        if (next)
            offset = middle;
        else
            last = middle + 1;
    }
    *pplace = offset;
    return 0;
}

/// Merges the runs [left, right) and [right, right_end) of `from` into `to`, element by element.
static int js_sort_merge_simply(JSStableSort *s, JSValue *to, const JSValue *from, size_t left, size_t right, size_t right_end)
{
    size_t left_end = right;

    for (size_t i = left; i < right_end; i++) {
        int less = 0;
        if (left == left_end)
            less = 1;
        else if (right < right_end)
            less = s->less(s, from[right], from[left]);
        if (less < 0)
            return -1;
        to[i] = less ? from[right++] : from[left++];
    }
    return 0;
}

/// The same with leaps, where one of the runs wins many times in a row.
static int js_sort_merge(JSStableSort *s, JSValue *to, const JSValue *from, size_t left, size_t right, size_t right_end)
{
    size_t left_end = right, at, place, left_wins, right_wins;

    if (js_sort_gallop(s, from[right], from + left, left_end - left, 0, true, &place))
        return -1;
    memcpy(to + left, from + left, place * sizeof(*to));
    left += place;
    if (left == left_end) {
        memcpy(to + right, from + right, (right_end - right) * sizeof(*to));
        return 0;
    }
    if (js_sort_gallop(s, from[left_end - 1], from + right, right_end - right, right_end - right - 1, false, &place))
        return -1;
    memcpy(to + right + place, from + right + place, (right_end - right - place) * sizeof(*to));
    right_end = right + place;
    at = left;
    while (left < left_end && right < right_end) {
        left_wins = right_wins = 0;
        while (left_wins < s->min_gallop && right_wins < s->min_gallop) {
            int less;
            if (left == left_end || right == right_end)
                goto finish;
            less = s->less(s, from[right], from[left]);
            if (less < 0)
                return -1;
            if (less) {
                to[at++] = from[right++];
                right_wins++;
                left_wins = 0;
            } else {
                to[at++] = from[left++];
                left_wins++;
                right_wins = 0;
            }
        }
        s->min_gallop++;
        do {
            if (s->min_gallop > 1)
                s->min_gallop--;
            if (left == left_end || right == right_end)
                goto finish;
            if (js_sort_gallop(s, from[right], from + left, left_end - left, 0, true, &left_wins))
                return -1;
            memcpy(to + at, from + left, left_wins * sizeof(*to));
            at += left_wins;
            left += left_wins;
            to[at++] = from[right++];
            if (left == left_end || right == right_end)
                goto finish;
            if (js_sort_gallop(s, from[left], from + right, right_end - right, 0, false, &right_wins))
                return -1;
            memcpy(to + at, from + right, right_wins * sizeof(*to));
            at += right_wins;
            right += right_wins;
            to[at++] = from[left++];
            if (left == left_end || right == right_end)
                goto finish;
        } while (left_wins >= JS_SORT_GALLOP || right_wins >= JS_SORT_GALLOP);
        s->min_gallop++;
    }
finish:
    memcpy(to + at, from + left, (left_end - left) * sizeof(*to));
    at += left_end - left;
    memcpy(to + at, from + right, (right_end - right) * sizeof(*to));
    return 0;
}

/// How deep the border between the runs [begin, middle) and [middle, end) lies in a balanced tree over all elements.
static int js_sort_power(size_t begin, size_t middle, size_t end, size_t length)
{
    uint64_t a = (uint64_t)begin + middle, b = (uint64_t)middle + end;
    int power = 1;

    while ((a >= length) == (b >= length)) {
        if (a >= length) {
            a -= length;
            b -= length;
        }
        a <<= 1;
        b <<= 1;
        power++;
    }
    return power;
}

/// Sorts the elements in place. After an exception, for which it returns -1, they are all there, in some order.
static int js_stable_sort(JSStableSort *s, JSValue *array, size_t length)
{
    JSSortedRun waiting[66];
    JSValue *room = NULL;
    size_t begin = 0, end, next_end;
    int count = 0, power, result = -1;

    if (length < JS_SORT_SHORT)
        return js_sort_insert(s, array, length, 1);
    s->min_gallop = JS_SORT_GALLOP;
    if (js_sort_run(s, array, 0, length, &end))
        goto done;
    for (;;) {
        power = 0;
        if (end < length) {
            if (js_sort_run(s, array, end, length, &next_end))
                goto done;
            power = js_sort_power(begin, end, next_end, length);
        }
        while (count > 0 && waiting[count - 1].power > power) {
            size_t first = waiting[--count].begin;
            if (!room && !(room = js_malloc(s->ctx, length * sizeof(*room))))
                goto done;
            if ((s->gallops ? js_sort_merge : js_sort_merge_simply)(s, room, array, first, begin, end))
                goto done;
            memcpy(array + first, room + first, (end - first) * sizeof(*array));
            begin = first;
        }
        if (end == length)
            break;
        waiting[count++] = (JSSortedRun){ begin, power };
        begin = end;
        end = next_end;
    }
    result = 0;
done:
    js_free(s->ctx, room);
    return result;
}

#endif
