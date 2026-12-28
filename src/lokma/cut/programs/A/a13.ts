import http2 from "node:http2";
const session = http2.connect(process.env.TWO_AT!);
const stream = session.request({ ":path": "/" });
stream.setEncoding("utf8");
stream.on("data", text => console.log(text));
stream.on("end", () => session.close());
