import { s3 as store } from "bun";
const writer = store.file("a").writer();
writer.write("text");
console.log(await writer.end());
