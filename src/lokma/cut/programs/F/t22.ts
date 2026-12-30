const options = JSON.parse(process.env.OPTIONS!);
try {
  console.log(await (await fetch(process.env.AT!, { method: "POST", body: "p".repeat(5000), ...options } as any)).text());
} catch (error: any) {
  console.log(error.code, error.message);
}
