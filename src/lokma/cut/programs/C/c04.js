import { once } from "node:events";
const [message] = await once(process, "message");
console.log("child got", message);
process.disconnect();
