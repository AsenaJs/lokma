import onExit from "./exit-3/index.cjs";
onExit((code: number | null, signal: string | null) => console.log("ends with", code, signal));
setTimeout(() => process.kill(process.pid, "SIGTERM"), 20);
setTimeout(() => {}, 2000);
