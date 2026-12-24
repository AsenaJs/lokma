import { ZipFile } from "node:zlib";
for (const name of Object.getOwnPropertyNames(ZipFile.prototype).sort()) console.log(name, Object.getOwnPropertyDescriptor(ZipFile.prototype, name).value?.constructor.name);
