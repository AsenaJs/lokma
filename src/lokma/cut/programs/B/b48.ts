import { profile } from "bun:jsc";
let sum = 0;
const result = profile(() => {
  for (let i = 0; i < 1e5; i++) sum += i;
});
console.log(typeof result, sum);
