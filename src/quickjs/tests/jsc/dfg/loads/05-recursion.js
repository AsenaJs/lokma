function fib(n){return n<2?n:fib(n-1)+fib(n-2)}
let r=0;for(let q=0;q<TURNS;q++)r=(r+fib(14))|0;
globalThis.out=String(r);
