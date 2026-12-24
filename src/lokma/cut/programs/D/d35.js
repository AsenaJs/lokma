import { $ } from "bun";
const run = (tag, ...a) => tag`echo ${a[0]} | cat && ls cfg.y*`.nothrow().text();
console.log(await run($, "çay *"), $.escape("a b"), $.braces("a{b,c}"));
const sh = new $.Shell(); sh.env({ X: "1" }); console.log(await sh`echo $X`.text());
try { await $`false`.quiet(); } catch (e) { console.log(e.name, e.exitCode); }
