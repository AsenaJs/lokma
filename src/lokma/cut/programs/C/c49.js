import { randomBytes } from "node:crypto";
randomBytes(4, (error, bytes) => console.log(error, bytes.length));
