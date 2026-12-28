console.log(new Bun.Transpiler({ loader: "ts" }).transformSync("const a: number = 1;", { x: 1 } as any));
