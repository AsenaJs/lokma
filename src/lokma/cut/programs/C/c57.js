import http from "node:http";
const server = http.createServer((request, response) => response.end("ok"));
server.listen(0, "127.0.0.1", () => {
  http.get({ port: server.address().port, host: "127.0.0.1", agent: false }, response => {
    response.on("data", data => console.log(String(data)));
    response.on("end", () => server.close());
  });
});
