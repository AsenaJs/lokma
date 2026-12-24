if (Bun.isMainThread) {
  const worker = new Worker(import.meta.url, { preload: import.meta.url });
  worker.onmessage = event => {
    console.log(event.data);
    worker.terminate();
  };
} else {
  globalThis.starts = (globalThis.starts ?? 0) + 1;
  postMessage(typeof globalThis.starts);
}
