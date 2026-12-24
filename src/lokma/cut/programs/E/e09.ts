const at = `${process.env.AT}/x`;
const api = { get: fetch };
const answer = await api.get(at);
console.log(Bun.inspect(answer).includes("status: 200"));
process.exit(0);
