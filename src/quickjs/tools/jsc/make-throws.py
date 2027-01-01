"""make-throws.py: writes throws.txt: the k-th call of one operation throws, for each operation that may, with the catch in the same function, in one that is merged, in the caller and in none. The interpreter is the judge: what the variables hold in the catch is in the answer."""
from pathlib import Path

BOMB = "let n=0,K=1e9;const E=x=>{if(++n>=K&&n<K+3)throw new RangeError('b'+n);return x};const B={valueOf(){return E(3)},toString(){return E('k')},get x(){return E(5)},set x(v){E(v)},[Symbol.iterator]:function*(){yield E(1);yield E(2)},get [Symbol.toStringTag](){return E('T')},m(){return E(4)}};const X=new Proxy({x:1,k:2},{get(t,k){return E(t[k])},has(t,k){return E(k in t)},set(t,k,v){E(0);t[k]=v;return true},deleteProperty(t,k){return E(delete t[k])},ownKeys(t){E(0);return Reflect.ownKeys(t)},getPrototypeOf(){return E(null)},apply(t,h,l){return E(l.length)},defineProperty(t,k,d){E(0);return Reflect.defineProperty(t,k,d)}});const F=()=>E(7);const C=class{constructor(){this.v=E(8)}};const Y=new Proxy(function(){},{apply(t,h,l){return E(l.length)},construct(t,l){E(0);return {l:l.length}}});class I{static [Symbol.hasInstance](v){return E(true)}}"
OPERATIONS = """b+i|b-i|b*i|b/i|b%i|b**2|-b|+b|~b|b|0|b&i|b<<1|b>>>1|b<i|b<=i|b==3|`${b}`|b+''|''+b+i|Number(b)|String(b)|Math.max(b,i)|Math.floor(b)|Math.sqrt(b)|Math.imul(b,i)|Math.clz32(b)|parseInt(b)|b.x|b.x=i|b.m()|[...b]|[i,...b,i]|Math.max(...b)|({...X}).x|({...b}).x|X.x|X.k=i|'x' in X|delete X.q|Object.keys(X)|X[b]|[1,2,3][b]|({k:i})[b]|({[b]:i}).k|({})[b]=i|b in {}|({}) instanceof I|({}) instanceof X|F()|F(i,b)|new C|new C().v|Y(i,1)|Y(...[i,2])|new Y(i)|'abc'.charAt(b)|'abc'.indexOf(b)|'akc'.replace('k',F)|'akc'.replace(/k/g,F)|'a,b'.split(b)|[3,1,2].map(F)|[3,1,2].sort(F)|[1,2].forEach(F)|[1,2].reduce(F)|[1,2].indexOf(b)|[b,1].join()|[b]+''|new Array(b)|Array.from(b)|new Set(b)|new Map([[b,i]]).get(b)|new Uint8Array(4).fill(b)|new Int32Array(2)[0]=b|new Float64Array(b)|Object.assign({},X)|Object.assign(b,{x:i})|Object.defineProperty(X,'k',{value:i,writable:true,configurable:true})|JSON.stringify(X)|Reflect.apply(F,null,[])|F.call(null)|F.apply(null,b)|F.bind(null)()|Symbol(b)|new Date(b)|(()=>{for(const x of b)if(x==2)return x})()|(()=>{let s=0;for(const x in X)s++;return s})()|(()=>{const {x,...z}=X;return x})()|(()=>{const [p,q]=b;return p+q})()|i>90?null.x:i|i>90?undefined():i|i>90?q9:i|i>90?new 5:i|BigInt(i)+(i>90?1:1n)""".split("|")
rows, joined = [], []
for piece in OPERATIONS:
    if joined and (joined[-1] == "b" and piece == "0"):
        joined[-1] = "b|0"
    else:
        joined.append(piece)
SHAPES = {
    "same": "function f(b,i){{let a=i*2,d=i+.5,o={{i}},s='u',r;try{{a=a+1;r={0};s='v';a+=d}}catch(e){{s+=e.name;a=-a}}finally{{d*=2}}return [a,d,o.i,s,typeof r]+''}}function g(b,i){{return f(b,i)}}",
    "merged": "function h(b,i){{let q=i*3;const r={0};return typeof r+q}}function f(b,i){{let a=i*2,d=i+.5,o={{i}},s='u';try{{a++;s=h(b,i);a+=d}}catch(e){{s+=e.name;a=-a+o.i}}return [a,d,o.i,s]+''}}function g(b,i){{return f(b,i)}}",
    "caught there": "function h(b,i){{let q=i*3;try{{const r={0};return typeof r+q}}catch(e){{return e.name+q}}}}function f(b,i){{let a=i*2,d=i+.5;const s=h(b,i);return [a,d,s]+''}}function g(b,i){{return f(b,i)}}",
    "caller": "function f(b,i){{let a=i*2;const r={0};return typeof r+a}}function g(b,i){{let s=i,d=i*.5;try{{s=f(b,i);d++}}catch(e){{s=e.name+s+d}}return s+d}}",
    "nobody": "function f(b,i){{const r={0};return typeof r+i}}function g(b,i){{return f(b,i)}}",
}
for operation in joined:
    for shape, text in SHAPES.items():
        turn = "try{r.push(g(B,i))}catch(e){r.push('out '+e.name)}"
        rows.append(f"{shape}\t{BOMB};{text.format(operation)}let r=[];for(let i=0;i<120;i++){{if(i==90)K=n+1;if(i==100)K=n+2;if(i==110)K=n+4;{turn}}}r.slice(-34).join(';')")
Path(__file__).parents[2].joinpath("tests/jsc/programs/throws.txt").write_text("\n".join(rows) + "\n")
print(len(joined), "operations,", len(rows), "programs")
