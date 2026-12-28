const url = URL.createObjectURL(new Blob(["export default 6 as number"], { type: "text/typescript" }));
console.log((await import(url)).default);
