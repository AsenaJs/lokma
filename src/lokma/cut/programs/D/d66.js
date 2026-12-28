import { color } from "bun";
console.log(color("red", "hex"), color("hsl(10 50% 50%)", "ansi-16m"), color([1, 2, 3], "css"), color("nope", "hex"));
