import { mock } from "node:test";
const double = mock.fn((n: number) => n * 2);
console.log(double(4), double.mock.calls.length);
