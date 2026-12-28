import { checkServerIdentity } from "node:tls";
const certificate: any = { subject: { CN: "a" }, subjectaltname: "DNS:xn--tda.example" };
console.log(checkServerIdentity("ü.example", certificate));
