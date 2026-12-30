import { s3 } from "bun";
console.log(await s3.write("a", "text"), String((await s3.file("a").stat()).lastModified));
