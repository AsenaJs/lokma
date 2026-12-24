const at = `${process.env.AT}/x`;
const answer = await fetch(...([at] as [string]));
console.log(Bun.inspect(answer).includes("status: 200"));
process.exit(0);
