const part = "st";
const name = "bun:te" + [part][0];
const ways = [() => import(name), () => require(name), () => process.getBuiltinModule(name), () => Bun["je" + [part][0]]];
for (const take of ways)
  try {
    console.log(typeof (await take()));
  } catch (error) {
    const says = /--no-cut/.test(error.message) && /--keep=bun:te/.test(error.message);
    console.log(says ? error.message : "names no way");
  }
