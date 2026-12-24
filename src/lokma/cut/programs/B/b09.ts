const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const files = { "/in/a.jsx": "export function A({ a }) { const b = a.map(x => x + 1); return <div>{b}</div> }" };
show(await Bun.build({ entrypoints: ["/in/a.jsx"], files, packages: "external", splitting: true }));
