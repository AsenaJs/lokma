const response = await fetch(process.env.TWO_AT!);
console.log(response.status, (await response.text()).startsWith("version"));
process.exit(0);
