import { onExit } from "./exit-4/index.mjs";
onExit(code => console.log("ends with", code));
process.exitCode = 3;
