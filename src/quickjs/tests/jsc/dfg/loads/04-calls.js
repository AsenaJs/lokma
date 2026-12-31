function add(a,b){return (a+b)&65535}function twice(a){return add(a,a)}function f(n){let s=1;for(let i=0;i<n;i++)s=twice(add(s,i));return s}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
