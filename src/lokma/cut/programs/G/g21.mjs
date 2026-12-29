const held = await import(process.argv[2]);
console.log(held.one);
try {
  console.log(held.two);
} catch (error) {
  console.log(error.message);
}
