const EventEmitter = load("node:events");
const { once, on, getEventListeners, errorMonitor, captureRejectionSymbol } = EventEmitter;

const failure = run => {
  try {
    return `returned ${run()}`;
  } catch (error) {
    return `${error.name} ${error.code} ${error.message}`;
  }
};
const noop = () => {};

print(Object.keys(EventEmitter).join());
print(JSON.stringify({ ...Object.getOwnPropertyDescriptor(EventEmitter, "prototype"), value: 0 }));
print(Object.getOwnPropertyNames(EventEmitter.prototype).join());
for (const name of Object.getOwnPropertyNames(EventEmitter.prototype)) {
  const { value, writable, enumerable, configurable } = Object.getOwnPropertyDescriptor(EventEmitter.prototype, name);
  print(`${name} ${typeof value} ${value?.name} ${value?.length} ${[writable, enumerable, configurable].join()}`);
}
print(`${EventEmitter.name} ${EventEmitter.length} ${EventEmitter === EventEmitter.EventEmitter}`);
print(`${EventEmitter.defaultMaxListeners} ${String(errorMonitor)} ${String(captureRejectionSymbol)}`);

print(/^async/.test(EventEmitter.once) + "," + /^async/.test(EventEmitter.on));

const emitter = new EventEmitter();
const log = [];
const record = name =>
  function (...values) {
    log.push(`${name}(${values.join()})${this === emitter}`);
  };
emitter.on("newListener", (name, listener) => log.push(`new ${String(name)} ${listener.name}`));
emitter.on("removeListener", (name, listener) => log.push(`gone ${String(name)} ${listener.name}`));
const a = record("a");
emitter.on("x", a);
emitter.once("x", record("once"));
emitter.prependListener("x", record("first"));
emitter.prependOnceListener("x", record("zero"));
print(emitter.emit("x", 1, 2, 3, 4, 5));
print(emitter.emit("x"));
print(emitter.emit("nothing"));
print(log.join(" "));
print(`${emitter.listenerCount("x")} ${emitter.listenerCount("x", a)} ${emitter.eventNames().map(String).join()}`);
print(emitter.rawListeners("x").length + emitter.listeners("x").length);
emitter.removeListener("x", a).off("x", noop);
emitter.on(Symbol.for("s"), noop).removeAllListeners(Symbol.for("s"));
print(emitter.eventNames().map(String).join());
emitter.removeAllListeners();
print(emitter.eventNames().length);

const holder = new EventEmitter();
holder.once("wrapped", noop);
print(holder.rawListeners("wrapped")[0].listener === noop);
print(holder.listeners("wrapped")[0] === noop);

print(failure(() => new EventEmitter().emit("error", new RangeError("bad"))));
print(failure(() => new EventEmitter().emit("error", { a: 1 })));
print(failure(() => new EventEmitter().emit("error")));
print(failure(() => new EventEmitter().on("x", 5)));
print(failure(() => new EventEmitter().once("x")));
print(failure(() => new EventEmitter().off("x", null)));
print(failure(() => new EventEmitter().setMaxListeners(-1)));
print(failure(() => new EventEmitter().setMaxListeners("5")));
print(failure(() => (EventEmitter.defaultMaxListeners = -1)));
print(failure(() => new EventEmitter({ captureRejections: 5 })));
print(new EventEmitter().setMaxListeners(3).getMaxListeners() + new EventEmitter().getMaxListeners());

const watched = new EventEmitter();
watched.on(errorMonitor, error => print(`monitor ${error.message}`));
watched.on("error", error => print(`error ${error.message}`));
watched.emit("error", new Error("seen"));

class Heir extends EventEmitter {
  constructor() {
    super();
    this.on("ready", value => print(`heir ${value}`));
  }
}
new Heir().emit("ready", 7);
function Old() {
  EventEmitter.call(this);
}
Object.setPrototypeOf(Old.prototype, EventEmitter.prototype);
print(new Old().on("a", noop).listenerCount("a"));

const during = new EventEmitter();
during.on("x", function self() {
  during.off("x", self);
  during.on("x", () => print("added late"));
});
during.on("x", () => print("still called"));
during.emit("x");
during.emit("x");

const captured = new EventEmitter({ captureRejections: true });
captured.on("work", async () => {
  throw new Error("rejected");
});
captured.on("error", error => print(`captured ${error.message}`));
captured.emit("work");

(async () => {
  const source = new EventEmitter();
  const waiting = once(source, "go");
  source.emit("go", 1, 2);
  print(`once ${await waiting}`);
  const failing = once(source, "go");
  source.emit("error", new Error("early"));
  print(await failing.catch(error => `once ${error.message}`));
  print(await once(source, "go", { signal: 5 }).catch(error => `${error.code}`));
  print(getEventListeners(source, "go").length);

  const iterated = on(source, "item", { close: ["end"] });
  source.emit("item", 1);
  source.emit("item", 2, 3);
  source.emit("end");
  const items = [];
  for await (const item of iterated) items.push(item.join("+"));
  print(`on ${items.join()}`);
  const broken = on(source, "item");
  source.emit("error", new Error("stops"));
  print(await broken.next().catch(error => `on ${error.message}`));
  print(JSON.stringify(await broken.next()));
})().then(
  () => print("done"),
  error => print(`failed ${error}`),
);
