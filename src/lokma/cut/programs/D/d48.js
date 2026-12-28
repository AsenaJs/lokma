import path from "node:path"; import { parseArgs, styleText, parseEnv } from "node:util"; import { globSync, readdirSync } from "node:fs"; import qs from "node:querystring"; import os from "node:os"; import assert from "node:assert"; import { EventEmitter } from "node:events";
console.log(path.basename("/a/b.c", ".c"), parseArgs({ args: ["-a"], options: { a: { type: "boolean", short: "a" } } }).values, parseEnv("A=1\nB='x y'"), globSync("cfg.y*"), qs.parse("a=1&b=%20"), os.EOL.length, new EventEmitter().listenerCount("x"), styleText("red", "x"));
try { assert.strictEqual("a\nb", "a\nc"); } catch (e) { console.log(e.message); }
try { assert.throws(() => { throw new Error("abc"); }, { message: "abc" }); console.log("ok"); } catch (e) { console.log(e.message); }
