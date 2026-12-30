export function message(told: any) {
  console.log("heard", told.told);
  process.exit(0);
}
export function SIGUSR2() {}
