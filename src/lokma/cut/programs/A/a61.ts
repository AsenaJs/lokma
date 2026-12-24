const at = process.env.AT!;
try {
  console.log((await import(at + "/a.json", { with: { type: "json" } })).default, (await import(at + "/a.json")).default);
} catch (error: any) {
  console.log(error.name, error.message.replaceAll(at, "AT"));
  process.exitCode = 1;
}
