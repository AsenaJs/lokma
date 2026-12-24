import { ZipFile, zipSync } from "node:zlib"; console.log(typeof ZipFile, Object.getOwnPropertyNames(ZipFile.prototype).length); console.log(ZipFile.prototype);
