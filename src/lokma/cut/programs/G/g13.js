import vm from "node:vm";
const context = vm.createContext({ out: [], console });
vm.runInContext("out.push(typeof URL, [3, 1, 2].sort().join(), /a(b)/.exec('ab')[1])", context);
console.log(context.out);
const script = new vm.Script("structuredClone(new Date(0)).getTime() + new Intl.NumberFormat('en').format(1234)");
try {
  console.log(script.runInThisContext());
} catch (error) {
  console.log(error.name);
}
try {
  vm.runInNewContext("while (true) {}", {}, { timeout: 30 });
} catch (error) {
  console.log(error.code);
}
console.log(new Function("a", "return new TextDecoder().decode(new TextEncoder().encode(a))")("ä"));
