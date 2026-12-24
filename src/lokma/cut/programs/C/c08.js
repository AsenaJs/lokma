const root = Function("return this")();
console.log(root.crypto.randomUUID().length);
