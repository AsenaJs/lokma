import { fork } from "node:child_process";
if (process.send) {
  process.on("message", message => {
    process.send({ twice: message.number * 2, map: new Map([[1, message.text]]) });
    process.disconnect();
  });
} else {
  const child = fork(process.argv[1], [], { serialization: "advanced" });
  child.on("message", message => console.log(message));
  child.on("exit", (code, signal) => console.log("exit", code, signal));
  child.send({ number: 21, text: "x" });
}
