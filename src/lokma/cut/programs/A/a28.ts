import { createReadStream } from "node:fs";
createReadStream("/dev/stdin").on("data", data => console.log(String(data)));
