import { createReadStream } from "node:fs";
createReadStream(process.argv0 && "/dev/null", { encoding: "utf8" }).on("end", () => console.log("end")).resume();
