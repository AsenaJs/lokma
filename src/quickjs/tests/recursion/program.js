/**
 * What only a whole Lokma shows: the host reports errors and makes things for the first time where a script has just
 * overflowed. Every case runs in a process of its own and has to end as with the stock bun.
 *
 *     tools/limited run <lokma or bun> src/quickjs/tests/recursion/program.js
 */
const overflows = body => `const f = () => { try { f() } catch { ${body} } }; f(); console.log("alive")`;
const cases = [
  ["reportError where the stack ended", overflows(`reportError(new Error("lost"))`), 1, "alive", ""],
  ["the same with process made before", `process.nextTick(() => {}); ${overflows(`reportError(new Error("lost"))`)}`, 1, "alive", ""],
  ["a listener that dispatches to itself", `const t = new EventTarget(); t.addEventListener("x", () => t.dispatchEvent(new Event("x"))); t.dispatchEvent(new Event("x")); console.log("alive")`, 1, "alive", ""],
  ["an uncaught overflow", `const f = () => { f(); }; process.on("exit", code => console.log("exit", code)); f()`, 1, "exit 1", "RangeError"],
  ["the error event of a worker", `const w = new Worker(URL.createObjectURL(new Blob([${JSON.stringify(overflows(`reportError(new Error("lost"))`))}]))); w.onerror = () => { console.log("told"); process.exit(0) }`, 0, "told", ""],
  ["a promise settled where the stack ended", overflows(`Promise.resolve(1).then(() => { process.stdout.write("settled ") }); f.done ||= true`), 0, "settled", ""],
  ["a global made where the stack ended", overflows(`f.kept ||= [process.env.HOME !== null, typeof Buffer, typeof performance.now()]`), 0, "alive", ""],
];
let failed = 0;
for (const [name, source, code, out, err] of cases) {
  const child = Bun.spawnSync([process.execPath, "-e", source], { stdout: "pipe", stderr: "pipe" });
  const stdout = child.stdout.toString(), stderr = child.stderr.toString();
  const ok = child.exitCode === code && stdout.includes(out) && stderr.includes(err) && !stderr.includes("panic");
  console.log(ok ? "ok  " : "FAIL", name, ok ? "" : JSON.stringify([child.exitCode, child.signalCode, stdout.slice(-100), stderr.slice(-200)]));
  failed += !ok;
}
process.exit(failed ? 1 : 0);
