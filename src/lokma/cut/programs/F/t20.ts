const listener = Bun.listen({ hostname: "127.0.0.1", port: 0, socket: { open: socket => void socket.write("hi"), data: (socket, data) => void (socket.write(data), socket.flush()), end: socket => void socket.end() } });
const socket: any = await new Promise(async done => {
  await Bun.connect({ hostname: "127.0.0.1", port: listener.port, socket: { open() {}, data: (socket, data) => (console.log(String(data)), done(socket)) } });
});
for (const name of ["getPeerCertificate", "getCertificate", "getPeerX509Certificate", "getX509Certificate", "getSession", "getTLSTicket", "getCipher", "getTLSVersion", "getServername", "getEphemeralKeyInfo", "getSharedSigalgs", "getAuthorizationError", "isSessionReused", "getTLSFinishedMessage", "getTLSPeerFinishedMessage", "setVerifyMode", "renegotiate", "disableRenegotiation", "setServername", "setSession", "setMaxSendFragment", "exportKeyingMaterial", "getALPNProtocol", "setKeyCert"]) {
  if (typeof socket[name] !== "function") {
    console.log(name, typeof socket[name]);
    continue;
  }
  try {
    console.log(name, JSON.stringify(socket[name]()) ?? "nothing");
  } catch (error: any) {
    console.log(name, error.code, error.message);
  }
}
console.log(socket.authorized, socket.alpnProtocol, socket.timeout(5), socket.setNoDelay(true), socket.setKeepAlive(true, 10), socket.pause(), socket.resume(), socket.bytesWritten);
socket.reload({ socket: { data: () => (console.log("again"), socket.terminate(), listener.stop(true), process.exit(0)) } });
socket.write("more");
