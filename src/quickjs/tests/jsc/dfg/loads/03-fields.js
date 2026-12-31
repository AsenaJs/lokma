class P{constructor(x,y){this.x=x;this.y=y;this.n=0}}const p=new P(1,2);function f(n){for(let i=0;i<n;i++){p.x=(p.x+p.y)&1023;p.y=p.y^i;p.n++}return p.x+p.y+p.n}
let r=0;for(let q=0;q<TURNS;q++)r=(r+f(1000))|0;
globalThis.out=String(r);
