const at = process.env.AT!;
try {
  console.log(require(at + "/a.json"), (await import(at + "/a.json?v=1")).default);
} catch (error: any) {
  console.log(error.name, error.message.replaceAll(at, "AT"));
  process.exitCode = 1;
}
