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
