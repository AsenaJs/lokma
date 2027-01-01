function f(n){let a=1,b=7;for(let i=0;i<n;i++){a=(a*31+i)|0;b=b^(a>>>3);if((b&7)===0)a+=b&255}return a^b}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
