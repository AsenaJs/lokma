import { inspect } from "node:util";
console.log(inspect(new Response("x"), { depth: 3 }));
