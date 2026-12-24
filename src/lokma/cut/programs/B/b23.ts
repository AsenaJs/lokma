const transpiler = new Bun.Transpiler({ loader: "tsx", define: { X: "1" } });
console.log(transpiler.transformSync("export const y: number = X; enum E { A }").trim());
console.log(transpiler.scanImports("import a from 'b'; a"), transpiler.scan("export const x = 1").exports);
try {
  transpiler.transformSync("let a = ;");
} catch (error) {
  console.log(error.name, error.message);
}
