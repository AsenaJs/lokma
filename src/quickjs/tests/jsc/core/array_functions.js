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
