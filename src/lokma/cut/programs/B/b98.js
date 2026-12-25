const [name, member] = JSON.parse('["bun:te\\u0073t","je\\u0073t"]');
const ways = [() => import(name), () => require(name), () => process.getBuiltinModule(name), () => Bun[member]];
for (const take of ways)
  try {
    console.log(typeof (await take()));
  } catch (error) {
    const says = /--no-cut/.test(error.message) && /--keep=bun:te/.test(error.message);
    console.log(says ? error.message : "names no way");
  }
