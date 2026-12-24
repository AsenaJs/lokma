const stream: any = new ReadableStream({
  start(controller) {
    controller.enqueue(new Uint8Array([97, 98]));
    controller.close();
  },
});
console.log(await stream.text());
