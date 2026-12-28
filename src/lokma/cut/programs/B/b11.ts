const worker = new Worker("./b67.ts", { preload: "./b68.ts" });
worker.onmessage = event => {
  console.log(event.data);
  worker.terminate();
};
