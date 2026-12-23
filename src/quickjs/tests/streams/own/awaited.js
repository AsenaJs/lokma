/** Whose promise an error of a failing stream gets its async frames from, and streams without a SharedArrayBuffer class. */
"use strict";

(async () => {
  let checks = 0;
  const check = (isGood, name) => {
    checks++;
    if (!isGood) print(`FAIL ${name}`);
  };
  const failing = type => {
    let controller;
    const stream = new ReadableStream({ type, start: given => void (controller = given) });
    return { stream, fail: () => controller.error(new Error("failed")) };
  };
  const awaits = (name, type, use) => {
    const { stream, fail } = failing(type);
    const promise = use(stream);
    promise.catch(() => {});
    standins.awaited = undefined;
    fail();
    check(standins.awaited === promise, name);
  };

  awaits("read()", undefined, stream => stream.getReader().read());
  awaits("readMany()", undefined, stream => stream.getReader().readMany());
  awaits("closed", undefined, stream => stream.getReader().closed);
  awaits("closed of a byte stream", "bytes", stream => stream.getReader({ mode: "byob" }).closed);
  awaits("read(view)", "bytes", stream => stream.getReader({ mode: "byob" }).read(new Uint8Array(4)));
  awaits("next()", undefined, stream => stream.values().next());
  awaits("pipeTo()", undefined, stream => stream.pipeTo(new WritableStream()));

  let reached = 0;
  Object.defineProperty(Object.prototype, "awaited", {
    __proto__: null,
    get() {
      reached++;
      throw new Error("of the program");
    },
    configurable: true,
  });
  for (const use of [
    Bun.readableStreamToArray,
    Bun.readableStreamToText,
    stream => stream.tee()[0].getReader().read(),
  ]) {
    const { stream, fail } = failing();
    const result = use(stream).then(
      () => "fulfilled",
      error => error.message,
    );
    fail();
    check((await result) === "failed", `the error of a stream, ${use}`);
  }
  delete Object.prototype.awaited;
  check(reached === 0, "no inherited member is asked");

  check(typeof SharedArrayBuffer === "undefined", "the class is gone");
  const reader = new ReadableStream({
    type: "bytes",
    pull(controller) {
      controller.enqueue(new Uint8Array([7]));
    },
  }).getReader();
  check((await reader.read()).value[0] === 7, "a byte stream without a SharedArrayBuffer class");

  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error.stack}`));
