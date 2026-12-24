const root: any = Function("return this;")();
console.log(root === globalThis, (0, eval)("(function() { return this; })()") === globalThis);
