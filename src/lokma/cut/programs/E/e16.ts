const request: any = new Request("http://a.example/");
for (const name in request) if (typeof request[name] === "object") console.log(name, Bun.inspect(request[name]));
