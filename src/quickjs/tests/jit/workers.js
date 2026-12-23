/** Many workers one after the other, each with hot code: memory must not grow with their number, and the last one must be as fast as the first. */
const code = "let n = 0; const add = (a, b) => (a + b) | 0; const began = performance.now(); for (let i = 0; i < 5e5; i++) n = add(n, i); postMessage(performance.now() - began);";
const url = URL.createObjectURL(new Blob([code]));
const run = async () => { const worker = new Worker(url); const took = await new Promise(done => (worker.onmessage = e => done(e.data))); await worker.terminate(); return took; };
const times = [], memory = [];
for (let i = 0; i < 120; i++) { times.push(await run()); memory.push(process.memoryUsage.rss() / 1e6); }
const fastest = from => Math.min(...times.slice(from, from + 10));
const isAsFast = fastest(110) < fastest(0) * 1.5, isAsSmall = memory[119] < memory[19] * 1.3;
console.log(`fastest of ten: ${fastest(0).toFixed(1)} ms at the start, ${fastest(110).toFixed(1)} at the end; memory after 20 workers ${memory[19].toFixed(0)} MB, after 120 ${memory[119].toFixed(0)} MB: ${isAsFast && isAsSmall ? "the same" : "WORSE"}`);
