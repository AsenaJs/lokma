import { X509Certificate } from "node:crypto";
const read = new X509Certificate(process.env.CERT!);
console.log(read.subject, read.checkHost("localhost"));
