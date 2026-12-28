const at = `${process.env.AT}/x`;
const session = new (Bun as any).FetchSession();
const answer = await session.fetch(at);
console.log(Bun.inspect(answer).includes("status: 200"));
process.exit(0);
