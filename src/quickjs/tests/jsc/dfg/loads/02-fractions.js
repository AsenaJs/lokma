function f(n){let x=0.5,y=1.25;for(let i=0;i<n;i++){x=x*0.99+y/(i+1);y=y+x*0.001-Math.sqrt(x+2)*0.0001}return x+y}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
