const root = Function("return this")();
console.log(root.structuredClone({ a: 1 }));
