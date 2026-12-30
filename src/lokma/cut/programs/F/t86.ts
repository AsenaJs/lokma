const name = [..."egassem"].reverse().join("");
const hear = (...all: any[]) => (process as any).on(...all);
hear(name, (told: any) => {
  console.log("heard", told.told);
  process.exit(0);
});
