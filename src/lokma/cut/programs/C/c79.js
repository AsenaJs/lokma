import { subscribe } from "node:diagnostics_channel";
subscribe("console.error", list => console.log("seen", typeof list, list.length));
process.on("warning", warning => console.log(warning.message));
process.emitWarning("one", { code: "X", detail: "two" });
