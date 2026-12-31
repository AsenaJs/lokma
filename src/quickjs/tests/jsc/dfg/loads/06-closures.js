function make(k){let c=k;return function(x){c=(c+x)&4095;return c}}const g=make(3),h=make(5);function f(n){let s=0;for(let i=0;i<n;i++)s=(s+g(i)+h(s))&65535;return s}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
