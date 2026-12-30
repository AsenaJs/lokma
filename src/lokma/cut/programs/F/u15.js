import { s3 } from "bun";
console.log((await s3.list()).contents?.[0].key, s3.file("a").name);
