const show = result => console.log(result.success, result.outputs.map(file => [file.kind, file.loader, file.size > 0].join()).join(" "));
const files = { "/in/a.ts": "export function a() {\n  const x: number = 1;\n  return x;\n}\n" };
show(await Bun.build({ entrypoints: ["/in/a.ts"], files, format: "cjs", target: "bun", bytecode: true }));
