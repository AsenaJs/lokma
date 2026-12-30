const held = globalThis["Web" + "Assembly"];
console.log(typeof held, typeof held?.Module, Object.prototype.toString.call(held));
