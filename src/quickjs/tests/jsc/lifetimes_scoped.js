function makeScoped(a) {
    var capture = function() { return a; };
    var total = 0;
    for (var k = 0; k < 1000000; k++) {
        arguments[0] = k & 1;
        total += a;
    }
    if (total !== 500000 || capture() !== 1)
        throw new Error("lost scoped argument mapping");
    return total;
}
out = String(makeScoped(0));
