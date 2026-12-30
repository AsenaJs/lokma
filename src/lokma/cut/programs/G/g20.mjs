import { Serializer } from "node:v8";
import { EventEmitter } from "node:events";
const names = work => {
  try {
    work();
  } catch (error) {
    return error.stack.match(/::\w+::|validateFunction|notimpl/g);
  }
};
console.log(names(() => new EventEmitter().on("a", 1)));
console.log(names(() => process.nextTick(5)));
console.log(names(() => new Serializer()));
console.log(Serializer.name);
const { prototype } = (await import("node:async_hooks")).AsyncLocalStorage;
for (const name of Object.getOwnPropertyNames(prototype))
  if (name.length === 9) console.log(name, prototype[name].length);
