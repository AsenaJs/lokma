#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void prepare(void)
{
    js("globalThis.whole = [Int8Array, Uint8Array, Uint8ClampedArray, Int16Array, Uint16Array, Int32Array, Uint32Array, Float16Array, Float32Array, Float64Array];"
       "globalThis.big = [BigInt64Array, BigUint64Array];"
       "globalThis.buffers = [() => new ArrayBuffer(96), () => new SharedArrayBuffer(96), () => new ArrayBuffer(96, { maxByteLength: 128 })];"
       "globalThis.bytes = view => new Uint8Array(view.buffer).join();"
       "globalThis.pairs = f => [whole, big].every(kinds => kinds.every(From => kinds.every(To => f(From, To))));"
       "globalThis.places = f => [0, 8, 16, 24].every(from => [0, 8, 16, 24].every(to => f(from, to)));"
       "globalThis.fill = (buffer, From, from) => { new Uint8Array(buffer).forEach((_, i, all) => { all[i] = i * 37 + 11 }); const view = new From(buffer, from, 5);"
       "  if (from % 16) for (let i = 0; i < 5; i++) view[i] = big.includes(From) ? BigInt(i + 1) : i + 1;"
       "  return view };"
       "undefined");
}

/// The judge reads the whole source into a list first, and then assigns.
static void set_reads_everything_before_it_writes(void)
{
    CHECK(holds("(() => { const b = new ArrayBuffer(32), c = new Uint16Array(b, 0, 4), d = new Uint32Array(b, 0, 4); c.set([1, 2, 3, 4]); d.set(c); return d.join() === '1,2,3,4' })()"));
    CHECK(holds("(() => { const b = new ArrayBuffer(8), c = new Uint8Array(b, 0, 4), d = new Int8Array(b, 1, 4); c.set([1, 2, 3, 4]); d.set(c); return new Uint8Array(b).join() === '1,1,2,3,4,0,0,0' })()"));
    CHECK(holds("(() => { const b = new ArrayBuffer(16), c = new Uint32Array(b, 0, 4), d = new Uint8Array(b, 0, 4); c.set([1, 2, 3, 4]); d.set(c); return d.join() === '1,2,3,4' })()"));
    CHECK(holds("buffers.every(make => pairs((From, To) => places((from, to) => [0, 1].every(at => {"
                "  const one = make(), other = make(), source = fill(one, From, from), list = [...fill(other, From, from)];"
                "  const target = new To(one, to, 6), wanted = new To(other, to, 6);"
                "  target.set(source, at);"
                "  list.forEach((value, i) => { wanted[at + i] = value });"
                "  return bytes(target) === bytes(wanted);"
                "}))))"));
}

/// `slice` with a species copies one element after the other, and a program sees that, except between equal kinds, where it copies byte after byte.
static void slice_copies_in_turn(void)
{
    CHECK(holds("pairs((From, To) => From === To || places((from, to) => {"
                "  const one = new ArrayBuffer(96), other = new ArrayBuffer(96), source = fill(one, From, from), read = fill(other, From, from), wanted = new To(other, to, 5);"
                "  source.constructor = { [Symbol.species]: function () { return new To(one, to, 5) } };"
                "  const answer = source.slice(0, 5);"
                "  for (let i = 0; i < 5; i++) wanted[i] = read[i];"
                "  return bytes(answer) === bytes(wanted);"
                "}))"));
    CHECK(holds("(() => { const b = new ArrayBuffer(8), c = new Uint8Array(b, 0, 4); c.set([1, 2, 3, 4]); c.constructor = { [Symbol.species]: function () { return new Uint8Array(b, 1, 4) } };"
                "  c.slice(); return new Uint8Array(b).join() === '1,1,1,1,1,0,0,0' })()"));
}

static void other_copies_are_whole(void)
{
    CHECK(holds("pairs((From, To) => { const source = fill(new ArrayBuffer(96), From, 8), list = [...source]; return bytes(new To(source)) === bytes(new To(list)) })"));
    CHECK(holds("[...whole, ...big].every(Kind => [[1, 0], [0, 1], [2, 0, 3], [0, 2, 4], [-2, 0]].every(([to, start, end]) => {"
                "  const view = fill(new ArrayBuffer(96), Kind, 8), wanted = fill(new ArrayBuffer(96), Kind, 8);"
                "  const list = [...wanted].slice(start, end);"
                "  view.copyWithin(to, start, end);"
                "  list.forEach((value, i) => { const at = (to < 0 ? 5 + to : to) + i; if (at < 5) wanted[at] = value });"
                "  return bytes(view) === bytes(wanted);"
                "}))"));
}

static void nothing_else_has_changed(void)
{
    CHECK(holds("(() => { const b = new ArrayBuffer(16), view = new Uint8Array(b); const name = f => { try { f() } catch (error) { return error.name } };"
                "  return name(() => view.set(new Uint16Array(b), 9)) === 'RangeError' && name(() => view.set(new BigInt64Array(b))) === 'TypeError' && name(() => view.set(new Uint16Array(b), -1)) === 'RangeError' })()"));
    CHECK(holds("(() => { let asked = 0; const b = new ArrayBuffer(16), source = new Uint8Array(b, 0, 4); source.set([1, 2, 3, 4]);"
                "  source.constructor = { get [Symbol.species]() { asked++ } }; Object.defineProperty(source, 'length', { get() { asked++ } });"
                "  new Uint16Array(b).set(source); return asked === 0 && new Uint16Array(b, 0, 4).join() === '1,2,3,4' })()"));
}

static int narrowing_work(JSValue dst, JSValue src, int offset)
{
    int saved = ctx->interrupt_counter;
    ctx->interrupt_counter = 10000;
    JSValue result = js_typed_array_set_internal(ctx, dst, src, JS_NewInt32(ctx, offset));
    int work = 10000 - ctx->interrupt_counter;
    ctx->interrupt_counter = saved;
    CHECK(JS_IsUndefined(result));
    JS_FreeValue(ctx, result);
    return work;
}

static void only_a_snapshot_counts_as_an_extra_pass(void)
{
    JSValue src = lk_decode(js("globalThis.words = new Uint32Array(1024)"));
    JSValue dst = lk_decode(js("new Uint8Array(words.buffer)"));
    int direct = narrowing_work(dst, src, 0);
    CHECK(narrowing_work(dst, src, 3) == direct);
    CHECK(narrowing_work(dst, src, 4) >= direct + 16);
}

int main(void)
{
    static const LkTest tests[] = {
        { "prepare", prepare },
        { "set reads everything before it writes", set_reads_everything_before_it_writes },
        { "snapshot work", only_a_snapshot_counts_as_an_extra_pass },
        { "slice copies in turn", slice_copies_in_turn },
        { "other copies are whole", other_copies_are_whole },
        { "nothing else has changed", nothing_else_has_changed },
    };
    return run_tests(tests, countof(tests), NULL);
}
