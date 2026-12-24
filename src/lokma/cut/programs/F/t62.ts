import onExit from "./exit-3/index.cjs";
onExit((code: number) => console.log("ends with", code));
process.exitCode = 3;
