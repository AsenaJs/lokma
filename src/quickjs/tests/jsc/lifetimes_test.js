function makeCtor(tag) {
    function C(x) {
        this.x = x;
        this.tag = tag;
    }
    return C;
}

var sum = 0;
for (var i = 0; i < 40; i++) {
    var C = makeCtor(i);
    var original = C.prototype;
    var inst = new C(i);
    sum += inst.x;
    C.prototype = { tag: i + 100 };
    var inst2 = new C(i + 1);
    sum += inst2.x;
    var B = C.bind(null, 3);
    var inst3 = new B();
    if (Object.getPrototypeOf(inst) !== original || Object.getPrototypeOf(inst2) !== C.prototype || Object.getPrototypeOf(inst3) !== C.prototype)
        throw new Error("unexpected constructor prototype");
    sum += inst3.x;
    delete C.name;
    delete C.length;
}

function makeScoped(a, b, c) {
    var capture = function() { return a + b + c; };
    arguments[0] = a + 1;
    delete arguments[1];
    Object.defineProperty(arguments, 2, { value: c + 2, writable: false });
    return capture() + arguments[0] + (arguments[1] === undefined ? 0 : 1000) + arguments[2];
}

for (var j = 0; j < 40; j++) {
    sum += makeScoped(j, j + 1, j + 2, j + 3);
}

function *gen(k) {
    yield k;
    yield k + 1;
}
for (var g = 0; g < 20; g++) {
    var it = gen(g);
    sum += it.next().value + it.next().value;
}

if (sum !== 6460)
    throw new Error("unexpected sum: " + sum);
out = String(sum);
