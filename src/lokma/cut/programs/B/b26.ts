const transpiler = new Bun.Transpiler({ loader: "jsx", reactCompiler: true });
console.log(transpiler.transformSync("export function A({ a }) { const b = a.map(x => x + 1); return <div>{b}</div> }").length > 50);
