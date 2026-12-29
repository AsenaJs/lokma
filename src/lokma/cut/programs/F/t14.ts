import https from "node:https";
const { SAFE_AT, CERT } = process.env as Record<string, string>;
const agent = new https.Agent({ keepAlive: true, ca: CERT });
for (const path of ["/a", "/b"]) {
  await new Promise<void>(done => {
    https.get(SAFE_AT + path, { agent, checkServerIdentity: () => undefined }, response => {
      let text = "";
      const socket: any = response.socket;
      console.log(socket.encrypted, socket.getPeerCertificate().subject.CN, socket.authorized);
      response.on("data", data => (text += data)).on("end", () => (console.log(response.statusCode, text), done()));
    }).on("error", error => (console.log((error as any).code), done()));
  });
}
agent.destroy();
