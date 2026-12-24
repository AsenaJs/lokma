const child = Bun.spawn(["echo", "a"]);
console.log(Bun.inspect(child).length > 10, await child.stdout.text());
