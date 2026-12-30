import tls from "node:tls";
const { SAFE_AT, CERT, SAFE_PORT } = process.env as Record<string, string>;
process.env.NODE_TLS_REJECT_UNAUTHORIZED = "1";
tls.setDefaultCACertificates([CERT!]);
console.log(await (await fetch(SAFE_AT!)).text(), tls.getCACertificates("default").length);
const socket = tls.connect({ port: Number(SAFE_PORT), host: "localhost" }, () => (console.log(socket.authorized), process.exit(0)));
