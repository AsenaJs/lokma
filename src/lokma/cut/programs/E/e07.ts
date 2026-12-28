const at = `${process.env.AT}/x`;
const answer = await fetch(at);
console.log(Bun.inspect(answer).includes("status: 200"));
process.exit(0);
