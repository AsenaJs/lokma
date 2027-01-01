(function () {
    function check(condition, message) {
        if (!condition) throw new Error(message);
    }

    const values = [1, , 3];
    const proto = Object.create(Array.prototype);
    let calls = 0;
    Object.defineProperty(proto, 1, {
        set(value) {
            check(this === values && value === 7, "setter arguments");
            calls++;
        },
        configurable: true
    });
    Object.setPrototypeOf(values, proto);
    check(values.fill(7) === values && values[0] === 7 && values[2] === 7, "fill values");
    check(calls === 1 && !Object.hasOwn(values, 1), "fill bypassed setter");
    Object.defineProperty(proto, 1, { value: 4, writable: false });
    let error;
    try {
        values.fill(8);
    } catch (e) {
        error = e;
    }
    check(error instanceof TypeError && values[0] === 8 && values[2] === 7, "fill read-only property");

    const frozen = Object.freeze([1, 2]);
    let trace = "";
    const index = name => ({ valueOf() { trace += name; return 1; } });
    check(frozen.fill({}, index("a"), index("b")) === frozen && trace === "ab", "empty fill coercions");
    check(frozen.fill({}, 2, 1) === frozen, "backwards fill");

    const target = [9, 8, 7, 6];
    const source = [1, ,];
    source.constructor = { [Symbol.species]: function () { return target; } };
    check(source.concat([, 2]) === target && target.join() === "1,8,7,2", "concat species holes");

    const sparse = [13];
    sparse[200000] = 42;
    sparse.length = 200003;
    const copy = sparse.concat();
    check(copy !== sparse && copy.length === sparse.length, "sparse length");
    check(copy[0] === 13 && copy[200000] === 42 && Object.keys(copy).join() === "0,200000", "sparse slots");
    Object.defineProperty(sparse, 3, { get() { delete sparse[200000]; return 10; } });
    const changed = sparse.concat();
    check(changed[3] === 10 && !(200000 in changed) && changed.length === 200003, "sparse getter order");
})();
