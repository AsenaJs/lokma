const root = Function("return this")();
console.log(new root.File(["a"], "b").name);
