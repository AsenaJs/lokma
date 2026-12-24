const code = new Blob(["postMessage({ a: 1 })"], { type: "text/javascript" });
const worker = new Worker(URL.createObjectURL(code));
worker.onmessage = event => {
  console.log(event.data);
  worker.terminate();
};
