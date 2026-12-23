/** Rare paths of the streams that a program can still tell apart. The stock bun gives the expected lines. */
"use strict";

(async () => {
  const lines = [];
  const log = (...texts) => lines.push(texts.join(" "));
  const shown = error => `${error.name} ${error.code} ${error.message.split(". Received")[0]}`;
  const caught = run => {
    try {
      return run();
    } catch (error) {
      return shown(error);
    }
  };

  const patched = TextDecoder.prototype.decode;
  TextDecoder.prototype.decode = () => "of the program";
  const bytes = () => {
    const stream = new ReadableStream({
      start(controller) {
        controller.enqueue(new Uint8Array([104]));
        controller.close();
      },
    });
    return stream;
  };
  const chunks = async stream => {
    const seen = [];
    for await (const chunk of stream) seen.push(chunk);
    return seen.join("|");
  };
  log("TextDecoderStream:", await chunks(bytes().pipeThrough(new TextDecoderStream())));
  log("text of a direct stream:", await Bun.readableStreamToText(directOf(new Uint8Array([104]))));
  TextDecoder.prototype.decode = patched;

  function directOf(chunk) {
    return new ReadableStream({
      type: "direct",
      pull(controller) {
        controller.write(chunk);
        controller.end();
      },
    });
  }

  const bind = Function.prototype.bind;
  const bound = [];
  Function.prototype.bind = function (...values) {
    bound.push(this.name);
    return bind.apply(this, values);
  };
  await directOf("a").getReader().read();
  await Bun.readableStreamToArrayBuffer(directOf("a"));
  await Bun.readableStreamToText(directOf("a"));
  Function.prototype.bind = bind;
  log("bound by the program:", bound.join() || "nothing");

  const strategy = { highWaterMark: 1 };
  const classes = [
    ["ReadableStream", () => []],
    ["WritableStream", () => []],
    ["TransformStream", () => []],
    ["ByteLengthQueuingStrategy", () => [strategy]],
    ["CountQueuingStrategy", () => [strategy]],
    ["ReadableStreamDefaultReader", () => [new ReadableStream()]],
    ["ReadableStreamBYOBReader", () => [new ReadableStream({ type: "bytes" })]],
    ["WritableStreamDefaultWriter", () => [new WritableStream()]],
    ["CompressionStream", () => ["gzip"]],
    ["DecompressionStream", () => ["gzip"]],
    ["TextEncoderStream", () => []],
    ["TextDecoderStream", () => []],
  ];
  const spied = (name, object) =>
    new Proxy(object, {
      get(target, key) {
        if (typeof key === "string") log(`  read ${name}.${key}`);
        return target[key];
      },
    });
  const format = name => ({
    toString() {
      log(`  read ${name}`);
      return name === "format" ? "gzip" : "utf-8";
    },
  });
  const spies = {
    ReadableStream: () => [spied("source", {}), spied("strategy", {})],
    WritableStream: () => [spied("sink", {}), spied("strategy", {})],
    TransformStream: () => [spied("transformer", {}), spied("writable", {}), spied("readable", {})],
    ByteLengthQueuingStrategy: () => [spied("init", { highWaterMark: 1 })],
    CountQueuingStrategy: () => [spied("init", { highWaterMark: 1 })],
    CompressionStream: () => [format("format")],
    DecompressionStream: () => [format("format")],
    TextDecoderStream: () => [format("label"), spied("options", {})],
  };
  for (const [name, values] of classes) {
    const Class = globalThis[name];
    log(name, Class.name, Class.length, Reflect.ownKeys(Class).join(), String(Class).includes("[native code]"));
    for (const prototype of [1, undefined, null, "text"]) {
      function NewTarget() {}
      NewTarget.prototype = prototype;
      const object = Reflect.construct(Class, values(), NewTarget);
      log(`  prototype ${typeof prototype}: of the class ${Object.getPrototypeOf(object) === Class.prototype}`);
    }
    class Subclass extends Class {
      own() {}
    }
    const object = new Subclass(...values());
    log("  subclass", object instanceof Subclass, object instanceof Class, typeof object.own);
    const Watched = new Proxy(Class, {
      get(target, key) {
        if (key === "prototype") log("  read prototype");
        return target[key];
      },
    });
    Reflect.construct(Class, spies[name]?.() ?? values(), Watched);
    log("  bad arguments:", caught(() => void Reflect.construct(Class, [1, 2], Watched)) ?? "accepted");
    log("  without new:", caught(() => Class()));
  }

  for (const length of [8, 16]) {
    const stream = new ReadableStream({
      type: "bytes",
      autoAllocateChunkSize: 8,
      pull(controller) {
        const view = new Uint8Array(new SharedArrayBuffer(length), 0, 4);
        log(`shared ${length}:`, caught(() => controller.byobRequest.respondWithNewView(view)) ?? "responded");
        controller.enqueue(new Uint8Array([1]));
      },
    });
    await stream.getReader().read();
  }

  const answers = {
    number: () => 5,
    null: () => null,
    undefined: () => undefined,
    object: () => ({
      get done() {
        log("  read done");
        return false;
      },
      get value() {
        log("  read value");
        return "v";
      },
    }),
  };
  for (const [name, answer] of Object.entries(answers)) {
    let controller;
    const reader = new ReadableStream({ start: given => void (controller = given) }).getReader();
    const many = reader.readMany();
    Object.prototype.then = function (resolve) {
      delete Object.prototype.then;
      resolve(answer());
    };
    controller.enqueue("a");
    try {
      const { value, size, done } = await many;
      log("readMany of", name, JSON.stringify(value), size, done);
    } catch (error) {
      log("readMany of", name, shown(error));
    }
    delete Object.prototype.then;
  }

  for (const count of [1, 2, 3]) {
    for (const cancel of [undefined, () => {}, async () => {}]) {
      const order = [];
      const reader = new ReadableStream({ type: "direct", pull: () => new Promise(() => {}), cancel }).getReader();
      for (let i = 1; i <= count; i++) reader.read().then(({ done }) => order.push(`${i}:${done}`));
      reader.closed.then(() => order.push("closed"));
      await reader.cancel("why").then(() => order.push("cancelled"));
      await new Promise(resolve => setTimeout(resolve, 1));
      log("cancel with", count, "reads:", order.join(" "));
    }
  }

  const codePoints = text => Array.from(text, character => character.codePointAt(0).toString(16)).join(" ");
  for (const [name, between, detach] of [
    ["bytes", [65, 66], false],
    ["detached bytes", [65, 66], true],
    ["no bytes", [], false],
  ]) {
    const view = new Uint8Array(between);
    const stream = new ReadableStream({
      type: "direct",
      pull(controller) {
        controller.write("\ud83d");
        controller.write(view);
        controller.write("\ude00");
        if (detach) view.buffer.transfer();
        controller.end();
      },
    });
    log("halves around", name, codePoints(await Bun.readableStreamToText(stream)));
  }

  console.log(lines.join("\n"));
})();
