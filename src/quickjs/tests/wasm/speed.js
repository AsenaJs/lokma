/**
 * Runs the programs of `programs.c` and prints results and, if `timed` is set in front of it, milliseconds: the best of five.
 * `path` names the module.
 */
globalThis.print ??= (...args) => console.log(args.map(String).join(" "));
globalThis.read ??= path => require("node:fs").readFileSync(path);
globalThis.now ??= () => performance.now();

const programs = new WebAssembly.Instance(new WebAssembly.Module(read(path)), { host: { add_one: x => x + 1 } })
  .exports;
const best = (name, run) => {
  let least = Infinity;
  let result;
  for (let i = 0; i < (timed ? 5 : 1); i++) {
    const start = now();
    result = run();
    least = Math.min(least, now() - start);
  }
  print(name, result, ...(timed ? [least.toFixed(2)] : []));
};
const hash = (text, times) => {
  const at = programs.message_at();
  new Uint8Array(programs.memory.buffer).set(
    Array.from(text, c => c.charCodeAt(0)),
    at,
  );
  programs.sha256(text.length, times);
  return Array.from(new Uint8Array(programs.memory.buffer, programs.digest_at(), 32), b =>
    b.toString(16).padStart(2, "0"),
  ).join("");
};
best("collatz", () => programs.collatz(timed ? 100000 : 1000));
best("mandelbrot", () => programs.mandelbrot(timed ? 200 : 20, 200));
best("sha256", () => hash("a".repeat(timed ? 60000 : 1000), timed ? 8 : 1));
best("abc", () => hash("abc", 1));
best("primes", () => programs.primes(timed ? 2000000 : 100000));
best("fib", () => programs.fib(timed ? 27 : 15));
best("apply", () => {
  let sum = 0;
  for (let i = 0; i < (timed ? 200000 : 100); i++) sum = (sum + programs.apply(i & 3, i)) | 0;
  return sum;
});
print(
  [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, -1].map(programs.choose),
  programs.deep(1000),
  programs.half(3),
  programs.divide(-7n, 2n),
  programs.primes(5000000),
);
for (const call of [
  () => programs.divide(1n, 0n),
  () => programs.divide(-0x8000000000000000n, -1n),
  () => programs.deep(1e9),
]) {
  try {
    print(call());
  } catch (error) {
    print(error.name, error.message.replace(/ \(evaluating '.*'\)$/s, ""));
  }
}
