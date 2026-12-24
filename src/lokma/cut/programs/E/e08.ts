const at = `${process.env.AT}/x`;
const get = fetch;
const answer = await get(at);
console.log(Bun.inspect(answer).includes("status: 200"));
process.exit(0);
