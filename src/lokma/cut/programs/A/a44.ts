const stream = new ReadableStream({
  start(controller) {
    controller.enqueue("a=1");
    controller.close();
  },
});
console.log((await Bun.readableStreamToFormData(stream)).get("a"));
