import { env } from "node:process";
console.log(typeof env.HOME, Object.keys(env).length > 2);
