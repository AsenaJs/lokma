if (Bun.isMainThread) {
  const worker = new Worker(import.meta.url);
  worker.onmessage = () => {
    worker.terminate();
    setTimeout(() => {
      console.log("went on");
      process.exit(0);
    }, 300);
  };
} else {
  const build = (Bun as any)[[..."dliub"].reverse().join("")];
  for (let i = 0; i < 20; i++) build({ entrypoints: ["/in/a.ts"], files: { "/in/a.ts": "export const a = 1;" } });
  postMessage(1);
}
