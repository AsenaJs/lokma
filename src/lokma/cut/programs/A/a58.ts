const at = process.env.AT!;
try {
  console.log(String((await import(at + "/a.json", { with: { type: "file" } })).default).replaceAll(at, "AT"));
} catch (error: any) {
  console.log(error.name, error.message.replaceAll(at, "AT"));
  process.exitCode = 1;
}
