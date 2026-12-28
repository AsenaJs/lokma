const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const files = { "/in/a.jsx": "export function A({ a }) { const b = a.map(x => x + 1); return <div>{b}</div> }" };
const external = ["react", "react/jsx-runtime", "react/jsx-dev-runtime", "react/compiler-runtime"];
show(await Bun.build({ entrypoints: ["/in/a.jsx"], files, external, reactCompiler: true, target: "browser" }));
