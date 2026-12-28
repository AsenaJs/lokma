fetch(`${process.env.AT}/x`).then(answer => console.log(Bun.inspect(answer).split("\n")[0]));
