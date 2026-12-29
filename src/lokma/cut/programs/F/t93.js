function load() {
  return require.apply(this, arguments);
}
const { Database } = load("bun:sqlite");
console.log(new Database(":memory:").query("select 1 + 1 as two").get().two);
