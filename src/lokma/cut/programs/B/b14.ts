import { mock } from "bun:test";
mock.module("virtual", () => ({ x: 1 }));
console.log((await import([..."lautriv"].reverse().join(""))).x);
