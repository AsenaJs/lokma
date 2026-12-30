import vm from "node:vm";
console.log(vm.runInNewContext("Object.keys(globalThis)", { a: 1, z: 2 }));
console.log(vm.runInNewContext("var found = []; for (const key in globalThis) found.push(key); found.join()", { a: 1 }));
