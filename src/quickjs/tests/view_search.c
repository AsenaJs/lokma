#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void prepare(void)
{
    js("globalThis.numbers = [0, -0, 1, -1, 2, 127, 128, -128, -129, 255, 256, 257, -255, -256, 32767, 32768, -32768, -32769, 65535, 65536, 2147483647, 2147483648, -2147483648, -2147483649,"
       "  4294967295, 4294967296, 4294967297, 65504, 65505, -65504, 16777216, 16777217, 0.5, -0.5, 0.1, Math.fround(0.1), 1e-10, 5e-324, 3.5e38, 1e300, 2 ** 53, 2 ** 63, 2 ** 64, NaN, Infinity, -Infinity];"
       "globalThis.bigs = [0n, 1n, -1n, 127n, 255n, 2n ** 31n, -(2n ** 31n), 2n ** 53n + 1n, 2n ** 63n - 1n, 2n ** 63n, -(2n ** 63n), -(2n ** 63n) - 1n, 2n ** 64n - 1n, 2n ** 64n, 2n ** 64n + 1n, 2n ** 200n, -(2n ** 200n)];"
       "globalThis.others = ['1', '', null, undefined, true, false, {}, [1], Symbol.iterator];"
       "globalThis.kinds = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float16Array, Float32Array, Float64Array, BigInt64Array, BigUint64Array];"
       "globalThis.valuesOf = Kind => Kind.name.startsWith('Big') ? bigs : numbers;"
       "globalThis.search = (view, value) => { let first = -1, last = -1, there = false;"
       "  for (let i = 0; i < view.length; i++) { if (view[i] === value) { if (first < 0) first = i; last = i } there ||= view[i] === value || (value !== value && view[i] !== view[i]) }"
       "  return [first, last, there].join() };"
       "globalThis.asks = (view, value) => [view.indexOf(value), view.lastIndexOf(value), view.includes(value)].join();"
       "undefined");
}

static void every_kind_finds_what_it_holds(void)
{
    CHECK(holds("new Int8Array([-1]).lastIndexOf(-1) === 0 && new Int8Array([-1, 5, -128, -1, 7]).lastIndexOf(-1) === 3 && new Int8Array([-128, 1]).lastIndexOf(-128, 0) === 0"));
    CHECK(holds("new Int8Array([-1]).lastIndexOf(255) === -1 && new Uint8Array([255]).lastIndexOf(-1) === -1 && new Uint8Array([255]).lastIndexOf(255) === 0 && new Uint8Array([0]).lastIndexOf(256) === -1"));
    CHECK(holds("kinds.every(Kind => { const view = new Kind([...valuesOf(Kind), ...valuesOf(Kind)]); return [...numbers, ...bigs, ...others].every(value => asks(view, value) === search(view, value)) })"));
    CHECK(holds("kinds.every(Kind => valuesOf(Kind).every(held => { const view = new Kind([held, held]); return valuesOf(Kind).every(value => asks(view, value) === search(view, value)) && asks(view, view[0]) === search(view, view[0]) }))"));
    CHECK(holds("kinds.every(Kind => [...numbers, ...bigs, ...others].every(value => asks(new Kind(0), value) === '-1,-1,false'))"));
}

static void a_buffer_that_shrinks_keeps_its_first_elements(void)
{
    js("globalThis.shrink = (Kind, name, value, from, kept) => { const buffer = new ArrayBuffer(64, { maxByteLength: 64 }), view = new Kind(buffer), big = Kind.name.startsWith('Big');"
       "  view.set(big ? [0n, 1n] : [0, 1]); return view[name](big && typeof value === 'number' ? BigInt(value) : value, { valueOf() { buffer.resize(kept); return from } }) }; undefined");
    CHECK(holds("kinds.every(Kind => shrink(Kind, 'indexOf', 1, 0, 16) === 1 && shrink(Kind, 'includes', 1, 0, 16) === true && shrink(Kind, 'lastIndexOf', 1, 7, 16) === 1)"));
    CHECK(holds("kinds.every(Kind => shrink(Kind, 'indexOf', 1, 1, 16) === 1 && shrink(Kind, 'includes', 1, 7, 16) === false && shrink(Kind, 'indexOf', 5, 0, 16) === -1)"));
    CHECK(holds("kinds.every(Kind => shrink(Kind, 'includes', undefined, 0, 16) === true && shrink(Kind, 'includes', undefined, 7, 16) === true && shrink(Kind, 'indexOf', undefined, 0, 16) === -1 && shrink(Kind, 'includes', undefined, 64, 16) === false)"));
    CHECK(holds("kinds.every(Kind => shrink(Kind, 'indexOf', 0, 0, 0) === -1 && shrink(Kind, 'includes', 0, 0, 0) === false && shrink(Kind, 'includes', undefined, 0, 0) === true)"));
    CHECK(holds("['indexOf', 'includes', 'lastIndexOf'].every(name => { const buffer = new ArrayBuffer(8), view = new Uint8Array(buffer); return view[name](0, { valueOf() { buffer.transfer(); return 0 } }) === (name === 'includes' ? false : -1) })"));
    CHECK(holds("shrink(Uint8Array, 'indexOf', 1, -63, 16) === 1 && shrink(Uint8Array, 'includes', 1, -1, 16) === false"));
    CHECK(holds("const b = new ArrayBuffer(8, { maxByteLength: 8 }), fixed = new Uint8Array(b, 0, 8); fixed.includes(undefined, { valueOf() { b.resize(4); return 7 } })"));
    CHECK(holds("const a = new Uint8Array(4); a.includes(undefined, { valueOf() { a.buffer.transfer(); return 3 } })"));
}

int main(void)
{
    static const LkTest tests[] = {
        { "prepare", prepare },
        { "every kind finds what it holds", every_kind_finds_what_it_holds },
        { "a buffer that shrinks keeps its first elements", a_buffer_that_shrinks_keeps_its_first_elements },
    };
    return run_tests(tests, countof(tests), NULL);
}
