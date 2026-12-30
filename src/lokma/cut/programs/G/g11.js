let value = { big: true };
const weak = new WeakRef(value);
const seen = [];
const registry = new FinalizationRegistry(held => seen.push(held));
registry.register(value, "gone");
console.log(weak.deref() === value);
value = undefined;
for (let round = 0; round < 20 && seen.length === 0; round++) {
  await new Promise(resolve => setTimeout(resolve, 5));
  Bun.gc(true);
}
console.log(weak.deref());
const report = process.report.getReport();
console.log(typeof report, typeof report.header, typeof process.memoryUsage().rss, typeof process.resourceUsage().maxRSS);
