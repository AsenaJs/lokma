async function f() { return "ja"; } console.log(new Date(0).toLocaleDateString(await f(), { dateStyle: "full" }));
