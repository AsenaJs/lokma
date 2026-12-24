import http from "node:http";
http.get(`${process.env.AT}/x`, response => {
  response.setEncoding("utf8");
  response.on("data", text => console.log(response.statusCode, text));
});
