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

var orderedArrow = () => {};
orderedArrow.x = 1;
orderedArrow.prototype = {};
if (Object.getOwnPropertyNames(orderedArrow).join(",") !== "length,name,x,prototype")
    throw new Error("user prototype moved before an earlier key");
function orderedFunction() {}
Object.defineProperty(orderedFunction, "name", { configurable: false });
if (Reflect.deleteProperty(orderedFunction, "name") || Object.getOwnPropertyNames(orderedFunction).join(",") !== "length,name,prototype")
    throw new Error("refused deletion moved a function name");
if (!Reflect.deleteProperty(orderedFunction, "length"))
    throw new Error("length was not deleted");
Object.defineProperty(orderedFunction, "length", { value: 1 });
if (Object.getOwnPropertyNames(orderedFunction).join(",") !== "name,prototype,length")
    throw new Error("recreated length kept its old position");
var described = Symbol("key");
var unnamed = Symbol();
var methods = { [described]() {}, [unnamed]() {} };
if (methods[described].name !== "[key]" || methods[unnamed].name !== "")
    throw new Error("unexpected symbol function name");

function checkMapping(first, second) {
    if (Object.keys(arguments).join(",") !== "0,1,2")
        throw new Error("mapped keys");
    Object.defineProperty(arguments, 0, { enumerable: false, configurable: false });
    if (Reflect.deleteProperty(arguments, 0))
        throw new Error("nonconfigurable deletion");
    first = 9;
    if (arguments[0] !== 9)
        throw new Error("failed deletion detached the argument");
    Object.defineProperty(arguments, 1, { writable: false });
    second = 11;
    delete arguments[2];
    arguments[4] = 4;
    if (arguments[1] !== 2 || Object.keys(arguments).join(",") !== "1,4")
        throw new Error("mixed argument descriptors");
}
checkMapping(1, 2, 3);
