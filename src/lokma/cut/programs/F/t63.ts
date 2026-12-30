import { onExit } from "./exit-4/index.mjs";
onExit((code: number | null, signal: string | null) => console.log("ends with", code, signal));
setTimeout(() => process.kill(process.pid, "SIGTERM"), 20);
setTimeout(() => {}, 2000);
