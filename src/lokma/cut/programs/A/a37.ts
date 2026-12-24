const stream = new ReadableStream({
  start(controller) {
    controller.enqueue("abc");
    controller.close();
  },
});
console.log((await Bun.readableStreamToBlob(stream)).size);
