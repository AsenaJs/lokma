function checkConstructor() {
    function C(x) { this.x = x; }
    var count = 0;
    for (var i = 0; i < 20000; i++) {
        if ((i & 255) === 0)
            C.prototype = { tag: i };
        var instance = new C(i);
        if (Object.getPrototypeOf(instance) !== C.prototype || instance.tag !== (i & ~255) || instance.x !== i)
            throw new Error("stale allocation prototype");
        count++;
    }
    return count;
}
out = String(checkConstructor());
