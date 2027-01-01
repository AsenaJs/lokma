(function () {
    function check(condition, message) {
        if (!condition) throw new Error(message);
    }

    for (const method of ["sort", "toSorted"]) {
        const copy = method === "toSorted";
        const marker = {};
        let calls = "";
        let throwing = false;
        function item(name) {
            return {
                toString() {
                    calls += name;
                    if (throwing && name === "a") throw marker;
                    return name;
                }
            };
        }
        const a = item("a");
        const b = item("b");

        for (const first of ["undefined", "hole", "b"]) {
            const input = () => first === "hole" ? [, a] : [first === "b" ? b : undefined, a];
            const expected = first === "b" ? "ba" : "a";
            const original = values => values[1] === a && (0 in values) === (first !== "hole")
                && values[0] === (first === "b" ? b : undefined);
            const label = method + " " + first;
            calls = "";
            throwing = true;
            const failed = input();
            let caught;
            try {
                failed[method]();
            } catch (error) {
                caught = error;
            }
            check(caught === marker && calls === expected, label + " conversion exception");
            check(original(failed), label + " changed before throw");

            calls = "";
            throwing = false;
            const values = input();
            const result = values[method]();
            check(calls === expected, label + " conversion order");
            check(copy ? result !== values && original(values) : result === values, label + " receiver");
            check(result.length === 2 && result[0] === a && result[1] === (first === "b" ? b : undefined), label + " order");
            check((1 in result) === (copy || first !== "hole"), label + " hole");
        }

        calls = "";
        throwing = true;
        const single = Object.freeze([a]);
        const result = single[method]();
        check(result[0] === a && (result === single) === !copy && !calls, method + " singleton");
        const one = [undefined, a][method](() => { throw marker; });
        check(one[0] === a && one[1] === undefined && !calls, method + " undefined comparator");
        let comparisons = 0;
        const pair = [b, a][method]((x, y) => {
            comparisons++;
            return x === y ? 0 : x === a ? -1 : 1;
        });
        check(comparisons > 0 && !calls && pair[0] === a && pair[1] === b, method + " comparator");
    }
})();
