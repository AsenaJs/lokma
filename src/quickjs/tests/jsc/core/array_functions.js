(function () {
    function check(actual, expected) {
        if (!Object.is(actual, expected))
            throw new Error("Expected " + expected + ", got " + actual);
    }

    const numbers = [1, -0, 1, NaN, 2.25];
    check(numbers.includes(NaN), true);
    check(numbers.indexOf(NaN), -1);
    check(numbers.lastIndexOf(NaN), -1);
    check(numbers.indexOf(0), 1);
    check(numbers.lastIndexOf(1, undefined), 0);
    check(numbers.lastIndexOf(1), 2);
    check(numbers.indexOf(1, -3), 2);
    check(numbers.at(-4), -0);
    check(numbers.at(-6), undefined);
    const sparse = [1, , 3];
    check(sparse.includes(undefined), true);
    check(sparse.indexOf(undefined), -1);
    Object.setPrototypeOf(sparse, { 1: 4, __proto__: Array.prototype });
    check(sparse.at(1), 4);
    check(sparse.indexOf(4), 1);
    check(sparse.lastIndexOf(4), 1);
    check(sparse.includes(undefined), false);

    const list = [1, 2, 3];
    let calls = 0;
    check(list.indexOf(7, { valueOf() { calls++; list[1] = 7; return 0; } }), 1);
    check(calls, 1);
    const iterator = list.entries();
    check(iterator.next().value.join(), "0,1");
    list[1] = 3.5;
    check(iterator.next().value.join(), "1,3.5");
    list[2] = "end";
    list.push(8);
    check(iterator.next().value.join(), "2,end");
    check(iterator.next().value.join(), "3,8");
    check(iterator.next().done, true);
    list.push(9);
    check(iterator.next().done, true);
    check([...sparse.keys()].join(), "0,1,2");
    check([...sparse.values()].join(), "1,4,3");
})();

(function () {
    function check(actual, expected) {
        if (!Object.is(actual, expected))
            throw new Error("Expected " + expected + ", got " + actual);
    }

    const x = [, 2, 3];
    check(x.unshift(0), 4);
    check(1 in x, false);
    check(x.shift(), 0);
    check(0 in x, false);
    check(x.push(4, 5), 5);
    check(x.pop(), 5);
    check(x.reverse(), x);
    check(3 in x, false);
    check(x.fill(8, -3, -1), x);
    check(x.join("|"), "4|8|8|");
    const removed = x.splice(2, 2, 7, 6, 5);
    check(removed.length, 2);
    check(1 in removed, false);
    check(x.join(), "4,8,7,6,5");
    check(x.splice(1, 3).join(), "8,7,6");
    check(x.join(), "4,5");
    check(x.splice().length, 0);
    check(x.slice(-1).join(), "5");
    const cycle = [1];
    cycle.push(cycle, 2);
    check(cycle.join(), "1,,2");
    const mixed = [undefined, , 3, 10, 2];
    check(mixed.sort(), mixed);
    check(mixed.join(), "10,2,3,,");
    check(3 in mixed, true);
    check(4 in mixed, false);
    check(mixed.sort((a, b) => a - b).join(), "2,3,10,,");
    const iterable = { [Symbol.isConcatSpreadable]: true, length: 2, 1: 9 };
    const joined = x.concat(iterable);
    check(joined.length, 4);
    check(2 in joined, false);
    check(joined[3], 9);
    const large = { length: 4294967298, 4294967297: "target" };
    check(Array.prototype.indexOf.call(large, "target", 4294967297), 4294967297);
    check(Array.prototype.lastIndexOf.call(large, "target"), 4294967297);
    const trace = [];
    const proxy = new Proxy({ length: 2, 1: 8 }, {
        has(target, key) { trace.push("has " + key); return Reflect.has(target, key); },
        get(target, key) { trace.push("get " + key); return Reflect.get(target, key); }
    });
    check(Array.prototype.indexOf.call(proxy, 8), 1);
    check(trace.join(), "get length,has 0,has 1,get 1");
    trace.length = 0;
    check(Array.prototype.includes.call(proxy, undefined), true);
    check(trace.join(), "get length,get 0");
})();

(function () {
    const list = [1, 2];
    list.length = 5;
    if (!list.includes(undefined, 2) || list.indexOf(undefined) !== -1 || list.lastIndexOf(2, -4) !== 1)
        throw new Error("Search lost the trailing holes");

    let conversions = 0;
    [undefined, { toString() { conversions++; return "x"; } }].sort();
    if (conversions !== 1)
        throw new Error("Expected one sort conversion");
    const singleton = Object.freeze([3]);
    if (singleton.sort() !== singleton)
        throw new Error("Unexpected singleton sort result");

    const cyclic = [1];
    cyclic.push(cyclic, 2);
    if (cyclic.toLocaleString() !== "1,,2")
        throw new Error("Locale recursion did not end");
    const marker = new Error("locale");
    cyclic[0] = { toLocaleString() { throw marker; } };
    try {
        cyclic.toLocaleString();
        throw new Error("Locale exception lost");
    } catch (e) {
        if (e !== marker) throw e;
    }
    cyclic[0] = 1;
    if (cyclic.toLocaleString() !== "1,,2")
        throw new Error("Locale recursion guard leaked");

    function message(f, expected) {
        try {
            f();
        } catch (e) {
            if (e instanceof TypeError && e.message === expected) return;
            throw e;
        }
        throw new Error("Expected TypeError");
    }
    message(() => Array.prototype.sort.call(null, 1), "Array.prototype.sort requires the comparator argument to be a function or undefined");
    const large = { length: Number.MAX_SAFE_INTEGER };
    message(() => Array.prototype.push.call(large, 1), "push cannot produce an array of length larger than (2 ** 53) - 1");
    message(() => Array.prototype.unshift.call(large, 1), "unshift cannot produce an array of length larger than (2 ** 53) - 1");
    message(() => Array.prototype.splice.call(large, 0, 0, 1), "Splice cannot produce an array of length larger than (2 ** 53) - 1");
})();

(function () {
    let calls = 0;
    const previous = Object.getOwnPropertyDescriptor(Number.prototype, "length");
    Object.defineProperty(Number.prototype, "length", {
        configurable: true,
        get() {
            if (++calls > 1) throw new Error("Re-entered boxed receiver");
            if (Array.prototype.toLocaleString.call(this) !== "") throw new Error("Unexpected recursive result");
            return 0;
        }
    });
    try {
        if (Array.prototype.toLocaleString.call(3) !== "" || calls !== 1) throw new Error("Unexpected wrapper");
    } finally {
        if (previous) Object.defineProperty(Number.prototype, "length", previous);
        else delete Number.prototype.length;
    }
})();

(function () {
    const marker = {};
    for (const index of [0, 1, 2147483647, 2147483648, 4294967294, 4294967295, 4294967296, 9007199254740990]) {
        const key = String(index);
        const receiver = { length: index + 1, [key]: marker };
        if (Array.prototype.indexOf.call(receiver, marker, index) !== index)
            throw new Error("Incorrect index " + key);
        if (!Array.prototype.includes.call(receiver, marker, index))
            throw new Error("Missing value " + key);
        Array.prototype.fill.call(receiver, 3, index);
        if (receiver[key] !== 3 || Object.keys(receiver).length !== 2)
            throw new Error("Incorrect write " + key);
        Object.defineProperty(receiver, key, { get() { throw marker; } });
        let thrown;
        try {
            Array.prototype.pop.call(receiver);
        } catch (error) {
            thrown = error;
        }
        if (thrown !== marker || receiver.length !== index + 1)
            throw new Error("Lost getter exception " + key);
        Object.defineProperty(receiver, key, { value: marker });
        if (Array.prototype.pop.call(receiver) !== marker || key in receiver || receiver.length !== index)
            throw new Error("Incorrect deletion " + key);
    }
})();

(function () {
    const proxy = new Proxy(new Proxy([3, 4], {}), {});
    const plain = new Proxy({ 0: 9, length: 1 }, {});
    const result = [].concat(proxy, plain);
    if (result.length !== 3 || result[0] !== 3 || result[1] !== 4 || result[2] !== plain)
        throw new Error("Proxy array classification");
    const pair = Proxy.revocable([], {});
    pair.revoke();
    let error;
    try {
        [].concat(new Proxy(pair.proxy, { get() { return undefined; } }));
    } catch (e) {
        error = e;
    }
    if (!(error instanceof TypeError)) throw new Error("Revoked proxy accepted");

    const marker = {};
    const input = [marker];
    const target = new Proxy({}, {
        defineProperty(object, key, descriptor) {
            if (key !== "0" || descriptor.value !== marker || !descriptor.configurable ||
                !descriptor.enumerable || !descriptor.writable)
                throw new Error("Unexpected element descriptor");
            throw marker;
        }
    });
    input.constructor = { [Symbol.species]: function () { return target; } };
    error = undefined;
    try {
        input.map(value => value);
    } catch (e) {
        error = e;
    }
    if (error !== marker) throw new Error("Lost defineProperty exception");
})();
