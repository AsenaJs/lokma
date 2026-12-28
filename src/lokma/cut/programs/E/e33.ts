import * as host from "node:process";
import { argv0, cwd } from "process";
console.log(host.memoryUsage().rss > 0, cwd() === process.cwd(), typeof argv0);
