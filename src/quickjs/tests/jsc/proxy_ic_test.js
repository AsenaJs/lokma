(() => {
    function check(ok, name) {
        if (!ok) throw Error(name)
    }
    function throws(fn, expected) {
        try { fn() } catch (e) {
            check(expected === e || (expected === TypeError && e instanceof TypeError), "wrong exception")
            return
        }
        throw Error("missing exception")
    }
    function read(o) { return o.x }
    function load(o, k) { return o[k] }
    function write(o, v) { return o.x = v }
    function store(o, k, v) { return o[k] = v }
    function strict(o, v) { "use strict"; return o.x = v }
    function strictVal(o, k, v) { "use strict"; return o[k] = v }
    function has(o, k) { return k in o }
    function named(o) { return "x" in o }
    let gets = 0, sets = 0, queries = 0
    const symbol = Symbol("x")
    const target = { x: 1, 0: 2, [symbol]: 3, true: 4 }
    const traps = {
        get(t, k, r) {
            check(r === p && this === traps, "get receiver")
            gets++
            return t[k]
        },
        set(t, k, v, r) {
            check(r === p && this === traps, "set receiver")
            sets++
            t[k] = v
            return true
        },
        has(t, k) {
            check(this === traps, "has receiver")
            queries++
            return k in t
        }
    }
    const p = new Proxy(target, traps)
    const keys = [0, "x", symbol, true]
    for (let i = 0; i < 400; i++) {
        const k = keys[i % 4]
        check(write(p, i) === i && read(p) === i, "id")
        check(store(p, k, i + 1) === i + 1 && load(p, k) === i + 1, "val")
        check(strict(p, i) === i && strictVal(p, k, i) === i, "strict")
        check(has(p, k) && named(p), "has")
    }
    check(gets === 800 && sets === 1600 && queries === 800, "trap counts")
    let conversions = 0
    const key = { toString() { conversions++; return "x" } }
    store(p, key, 77)
    check(load(p, key) === 77 && has(p, key) && conversions === 3, "key conversion")
    const plain = { x: 12 }
    check(read(plain) === 12 && !has(plain, "absent"), "ordinary fallback")
    write(plain, 9)
    check(plain.x === 9 && read(p) === 77, "mixed site")
    const inherited = Object.create(new Proxy({}, {
        get(t, k, r) { return r.marker },
        set(t, k, v, r) { r.marker = v; return true },
        has(t, k) { return k === "x" }
    }))
    Object.defineProperty(inherited, "marker", { value: 10, writable: true })
    for (let i = 0; i < 50; i++) {
        write(inherited, i)
        check(read(inherited) === i && named(inherited), "prototype")
    }
    const q = new Proxy(Object.create({ get x() { return this.y } }), {})
    write(q, 7)
    q.y = 23
    check(read(q) === 23 && named(q), "forward")
    const base = new Proxy({}, { get(t, k, r) { return r.marker + (k === "x" ? 1 : 2) } })
    const child = { __proto__: base, marker: 9, sum(k) { return super.x + super[k] } }
    for (let i = 0; i < 200; i++)
        check(child.sum(symbol) === 21, "super receiver")
    const refused = new Proxy({}, { set() { return false } })
    check(write(refused, 4) === 4 && store(refused, "y", 5) === 5, "sloppy refusal")
    throws(() => strict(refused, 3), TypeError)
    throws(() => strictVal(refused, 0, 3), TypeError)
    const rev = Proxy.revocable({ x: 1 }, {})
    check(read(rev.proxy) === 1, "live")
    rev.revoke()
    const token = {}
    function fail() { throw token }
    const broken = new Proxy({}, { get: fail, set: fail, has: fail })
    for (const o of [rev.proxy, broken]) {
        const error = o === broken ? token : TypeError
        throws(() => read(o), error)
        throws(() => load(o, 0), error)
        throws(() => write(o, 2), error)
        throws(() => strictVal(o, symbol, 1), error)
        throws(() => named(o), error)
        throws(() => has(o, 0), error)
    }
    traps.get = () => 84
    check(read(p) === 84 && load(p, symbol) === 84, "trap replacement")
    return "ok"
})()
