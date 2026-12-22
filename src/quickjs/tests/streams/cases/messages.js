/** What a program sees of the classes: properties, errors, util.inspect. The stock bun gives the expected lines. */
"use strict";

globalThis.print ??= text => console.log(text);
globalThis.inspectFunction ??= globalThis.load ? load("internal:util/inspect").inspect : require("node:util").inspect;

const names = [
  "ReadableStream",
  "ReadableStreamDefaultReader",
  "ReadableStreamBYOBReader",
  "ReadableStreamDefaultController",
  "ReadableByteStreamController",
  "ReadableStreamBYOBRequest",
  "WritableStream",
  "WritableStreamDefaultWriter",
  "WritableStreamDefaultController",
  "TransformStream",
  "TransformStreamDefaultController",
  "ByteLengthQueuingStrategy",
  "CountQueuingStrategy",
];
const ofUnitStreamsBun = ["blob", "bytes", "json", "text"];

const shape = object =>
  Reflect.ownKeys(object)
    .filter(key => !ofUnitStreamsBun.includes(key))
    .map(key => {
      const { value, get, set, writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(object, key);
      const flags = `${writable ? "w" : "-"}${enumerable ? "e" : "-"}${configurable ? "c" : "-"}`;
      const shown = get ?? value;
      const what = typeof shown === "function" ? `${shown.name}/${shown.length}` : String(shown);
      return `${String(key)} ${get ? "get" : ""}${set ? "set" : ""}${flags} ${what}`;
    })
    .join(", ");

const describe = error =>
  error instanceof Error ? `${error.name} ${error.code} ${error.message}` : `not an error: ${String(error)}`;

let attempts = 0;
async function attempt(what) {
  const text = `attempt ${++attempts}`;
  try {
    const result = what();
    if (!(result instanceof Promise)) return print(`${text} gives ${typeof result}`);
    await result;
    print(`${text} resolves`);
  } catch (error) {
    print(`${text} fails: ${describe(error)}`);
  }
}

const readable = () => new ReadableStream();
let controller;
const bytes = () =>
  new ReadableStream({
    type: "bytes",
    start(it) {
      controller = it;
    },
  });
const accessor = (constructor, name) => Object.getOwnPropertyDescriptor(constructor.prototype, name).get;

(async () => {
  for (const name of names) {
    const constructor = globalThis[name];
    print(`${name}: ${shape(constructor)}`);
    print(`${name}.prototype: ${shape(constructor.prototype)}`);
    print(constructor.toString().replace(/\s+/g, " "));
    print(String(Object.getPrototypeOf(constructor) === Function.prototype));
    try {
      constructor();
    } catch (error) {
      print(describe(error));
    }
    try {
      print(typeof new constructor());
    } catch (error) {
      print(describe(error));
    }
    for (const key of Reflect.ownKeys(constructor.prototype)) {
      if (ofUnitStreamsBun.includes(key) || key === "constructor" || key === Symbol.toStringTag) continue;
      const { value, get } = Object.getOwnPropertyDescriptor(constructor.prototype, key);
      if (typeof (get ?? value) !== "function") continue;
      const label = `${name}.${String(key)}`;
      try {
        const result = (get ?? value).call({});
        if (result instanceof Promise) await result;
        print(`${label} on another object gives ${typeof result}`);
      } catch (error) {
        print(`${label} on another object: ${describe(error)}`);
      }
      try {
        const result = (get ?? value).call(Object.create(constructor.prototype));
        if (result instanceof Promise) await result;
        print(`${label} on an heir gives ${typeof result}`);
      } catch (error) {
        print(`${label} on an heir: ${describe(error)}`);
      }
    }
  }

  await attempt(() => readable().getReader(1));
  await attempt(() => readable().getReader({ mode: "x" }));
  await attempt(() => readable().getReader({ mode: "byob" }));
  await attempt(() => bytes().getReader({ mode: "byob" }));
  await attempt(() => ReadableStream.from(1));
  await attempt(() => ReadableStream.from({ a: 1 }));
  await attempt(() => ReadableStream.from({ [Symbol.iterator]: () => 3 }));
  await attempt(() => ReadableStream.from({ [Symbol.asyncIterator]: () => 3 }));
  await attempt(() => ReadableStream.from("ab"));
  await attempt(() => ReadableStream.from(Object.create(null)));
  await attempt(() => ReadableStream.from(Symbol("x")));
  await attempt(() => ReadableStream.from(() => {}));

  bytes();
  await attempt(() => controller.enqueue());
  await attempt(() => controller.enqueue(1));
  await attempt(() => controller.enqueue({}));
  await attempt(() => controller.enqueue(new Uint8Array(0)));
  await attempt(() => controller.enqueue(new Uint8Array(new SharedArrayBuffer(4))));
  const locked = bytes();
  const reader = locked.getReader({ mode: "byob" });
  const reading = reader.read(new Uint16Array(4));
  await 1;
  await attempt(() => locked.getReader());
  await attempt(() => locked.getReader({ mode: "byob" }));
  await attempt(() => locked.cancel());
  await attempt(() => locked.tee());
  await attempt(() => locked.pipeTo(new WritableStream()));
  await attempt(() => controller.byobRequest.respond());
  await attempt(() => controller.byobRequest.respond(-1));
  await attempt(() => controller.byobRequest.respond("1e400"));
  await attempt(() => controller.byobRequest.respond(2 ** 60));
  await attempt(() => controller.byobRequest.respond(0));
  await attempt(() => controller.byobRequest.respond(100));
  await attempt(() => controller.byobRequest.respondWithNewView({}));
  await attempt(() => controller.byobRequest.respondWithNewView(new Uint8Array(0)));
  await attempt(() => controller.byobRequest.respondWithNewView(new Uint8Array(3)));
  await attempt(() => controller.byobRequest.respondWithNewView(new Uint8Array(new ArrayBuffer(8), 3)));
  const request = controller.byobRequest;
  await attempt(() => request.respond(3));
  await attempt(() => request.respond(3));
  await attempt(() => request.respondWithNewView(new Uint8Array(8)));
  await attempt(() => controller.close());
  await attempt(() => reading);
  await attempt(() => controller.close());
  await attempt(() => controller.enqueue(new Uint8Array(1)));

  const other = bytes().getReader({ mode: "byob" });
  await attempt(() => other.read(new Uint8Array(4), { min: 0 }));
  await attempt(() => other.read(new Uint8Array(4), { min: 5 }));
  await attempt(() => other.read(new Uint8Array(4), { min: -5 }));
  await attempt(() => other.read(new Uint8Array(4), 1));
  await attempt(() => other.read(1));
  await attempt(() => other.read(new Uint8Array(0)));
  other.releaseLock();
  await attempt(() => other.read(new Uint8Array(1)));
  await attempt(() => other.cancel());
  await attempt(() => other.closed);
  await attempt(() => other.releaseLock());

  await attempt(() => new ReadableStream(1));
  await attempt(() => new ReadableStream(null));
  await attempt(() => new ReadableStream({}, 1));
  await attempt(() => new ReadableStream({ type: "bytes", autoAllocateChunkSize: 0 }));
  await attempt(() => new ReadableStream({ type: "bytes", autoAllocateChunkSize: Infinity }));
  await attempt(() => new ReadableStream({ autoAllocateChunkSize: -1 }));
  await attempt(() => new ReadableStream({ type: "zz" }));
  await attempt(() => new ReadableStream({ type: "bytes" }, { size: () => 1 }));
  await attempt(() => new ReadableStream({ pull: 1 }));
  await attempt(() => new ReadableStream({ start: 1 }));
  await attempt(() => new ReadableStream({ cancel: 1 }));
  await attempt(() => new ReadableStream({}, { size: 1 }));
  await attempt(() => new ReadableStream({}, { highWaterMark: -1 }));
  await attempt(() => new ReadableStream({}, { highWaterMark: "x" }));
  await attempt(() => new ReadableStreamDefaultReader({}));
  await attempt(() => new ReadableStreamBYOBReader(readable()));
  await attempt(() => readable().values(1));
  await attempt(() => readable().pipeTo());
  await attempt(() => readable().pipeTo(new WritableStream(), 1));
  await attempt(() => readable().pipeTo(new WritableStream(), { signal: 1 }));
  await attempt(() => readable().pipeThrough());
  await attempt(() => readable().pipeThrough({}));
  await attempt(() => readable().pipeThrough({ readable: readable() }));

  const closed = new ReadableStream({
    start(it) {
      it.close();
      controller = it;
    },
  });
  await attempt(() => controller.enqueue(1));
  await attempt(() => controller.close());
  const done = closed.getReader();
  done.releaseLock();
  await attempt(() => done.read());
  await attempt(() => done.cancel());
  await attempt(() => done.closed);
  await attempt(() => done.readMany());

  await attempt(() => new WritableStream(1));
  await attempt(() => new WritableStream({ type: 1 }));
  await attempt(() => new WritableStream({ write: 1 }));
  await attempt(() => new WritableStream({}, 1));
  await attempt(() => new WritableStream({}, { highWaterMark: NaN }));
  await attempt(() => new WritableStreamDefaultWriter(1));
  const writable = new WritableStream();
  const writer = writable.getWriter();
  await attempt(() => writable.getWriter());
  await attempt(() => writable.abort());
  await attempt(() => writable.close());
  await attempt(() => writer.close());
  await attempt(() => writer.close());
  await attempt(() => writer.write(1));
  writer.releaseLock();
  await attempt(() => writer.write(1));
  await attempt(() => writer.close());
  await attempt(() => writer.abort());
  await attempt(() => writer.desiredSize);
  await attempt(() => writer.ready);
  await attempt(() => writer.closed);
  await attempt(() => writable.close());
  const sized = new WritableStream({}, { size: () => -1 }).getWriter();
  await attempt(() => sized.write(1));

  await attempt(() => new TransformStream(1));
  await attempt(() => new TransformStream({ readableType: 1 }));
  await attempt(() => new TransformStream({ writableType: 1 }));
  await attempt(() => new TransformStream({ transform: 1 }));
  await attempt(() => new TransformStream({ flush: 1 }));
  await attempt(() => new TransformStream({}, 1));
  let transform;
  const stream = new TransformStream({
    start(it) {
      transform = it;
    },
  });
  transform.terminate();
  await attempt(() => transform.enqueue(1));
  await attempt(() => stream.writable.getWriter().write(1));

  await attempt(() => new ByteLengthQueuingStrategy(1));
  await attempt(() => new CountQueuingStrategy({}));
  const strategy = new ByteLengthQueuingStrategy({ highWaterMark: "5" });
  print(`${strategy.highWaterMark} ${strategy.size === new ByteLengthQueuingStrategy({ highWaterMark: 1 }).size}`);
  print(shape(strategy.size));
  print(shape(new CountQueuingStrategy({ highWaterMark: 1 }).size));
  print(String(strategy.size({ byteLength: 7 })));

  const iterator = readable().values();
  const iteratorPrototype = Object.getPrototypeOf(iterator);
  print(`${Object.prototype.toString.call(iterator)} ${shape(iteratorPrototype)}`);
  await attempt(() => iteratorPrototype.next.call({}));
  await attempt(() => iteratorPrototype.return.call({}));

  const show = value => print(inspectFunction(value, { depth: 4 }));
  show(readable());
  show(bytes());
  show(readable().getReader());
  show(bytes().getReader({ mode: "byob" }));
  show(new WritableStream());
  show(new WritableStream().getWriter());
  show(new TransformStream());
  show(strategy);
  show(controller);
  new ReadableStream({ start: show });
  new WritableStream({ start: show });
  new TransformStream({ start: show });
  const view = bytes().getReader({ mode: "byob" });
  view.read(new Uint8Array(4)).catch(() => {});
  show(controller.byobRequest);
  print(inspectFunction({ a: { b: readable() } }, { depth: 0 }));
  print(inspectFunction({ a: { b: readable() } }, { depth: 1 }));
  print(inspectFunction({ a: { b: readable() } }, { depth: 2 }));
  class Child extends ReadableStream {}
  show(new Child());
  print(String(new Child() instanceof ReadableStream));
})();
