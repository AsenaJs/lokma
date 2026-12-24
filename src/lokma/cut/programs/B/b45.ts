import repl from "node:repl";
import { PassThrough } from "node:stream";
const input = new PassThrough();
const output = new PassThrough();
let text = "";
output.on("data", chunk => (text += chunk));
repl.start({ input, output, terminal: false }).on("exit", () => {
  console.log(text);
  process.exit(0);
});
input.write("1+1\n.exit\n");
