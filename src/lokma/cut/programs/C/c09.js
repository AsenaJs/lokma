import vm from "node:vm";
const root = vm.runInThisContext("this");
console.log(root.crypto.randomUUID().length);
