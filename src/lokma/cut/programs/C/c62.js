import { open } from "node:fs/promises";
const file = await open("/etc/passwd");
for await (const line of file.readLines()) {
  console.log(line.length > 0);
  break;
}
