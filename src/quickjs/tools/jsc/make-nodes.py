"""make-nodes.py: writes nodes.txt, programs of ours by families, so that each kind of node of the DFG stands in one of them. A row: kind | body of f(a,b,c) | arguments that it sees 120 times | arguments afterwards that nobody expected."""
from pathlib import Path

SEE = "const S=v=>{try{return typeof v=='symbol'?'sym':typeof v=='function'?'fn':typeof v=='bigint'?v+'n':Object.is(v,-0)?'-0':v&&typeof v=='object'?(v[Symbol.toStringTag]??'')+(ArrayBuffer.isView(v)&&!(v instanceof DataView)?[...v]+'':v instanceof Map||v instanceof Set?JSON.stringify([...v]):v instanceof RegExp?v+'':JSON.stringify(v)):typeof v+(typeof v=='string'?JSON.stringify(v):v)}catch(e){return 'E'+e.name}};"
NUM = "[1,2,3],[-5,7,0],[1000,3,31]"
FRAC = "[1.5,2.25,3],[-0.5,7,0.1],[1e10,3.75,2]"
ODD = '["7","2","x"],[null,undefined,true],[-0,NaN,1/0],[{valueOf(){return 9}},[4],{}],[2147483647,-2147483648,5]'
TEXT = '["abcabc","b",1],["Hello World","o",3],["é漢字x","字",2]'
rows, whole = [], []


def f(kind, body, args, odd=ODD, before="", turns=120):
    body = body if "return" in body or ";" in body else f"return {body}"
    rows.append(f"{kind}\t{SEE}{before}function f(a,b,c){{{body}}} let r=[],I=[{args}];for(let i=0;i<{turns};i++){{const t=I[i%I.length];r.push(S(f(t[0],t[1],t[2])))}} for(const t of [{odd}])for(let i=0;i<3;i++)try{{r.push(S(f(t[0],t[1],t[2])))}}catch(e){{r.push(e.name)}} r.slice(-40).join()+r.length")


def p(kind, text):
    rows.append(f"{kind}\t{SEE}{text}")


for e in ["Math.clz32(a)", "Math.imul(a,b)", "Math.min(a,b)", "Math.max(a,b,c)", "Math.fround(a)", "Math.f16round(a)", "a**b", "Math.pow(a,2)", "Math.round(a)", "Math.ceil(a)", "Math.trunc(a)", "Math.floor(a)", "Math.sin(a)+Math.cos(b)+Math.log(c)", "Math.sqrt(a)", "Math.abs(a)", "a%b", "a/b|0", "a>>>b", "(a>>>0)<(b>>>0)", "(a>>>0)<=(b>>>0)", "a--", "Math.exp(a)+Math.atan(b)", "isNaN(a)", "Number.isNaN(a)", "isFinite(a)", "Number.isFinite(a)", "Number.isInteger(a)", "Number.isSafeInteger(a)", "typeof a==='number'", "typeof a==='undefined'", "typeof a==='function'", "typeof a==='object'", "typeof a==='boolean'", "!!a", "Boolean(a)", "Number(a)", "Object(a)", "a^b", "a*b+c", "a*4294967296+b", "-a", "a===b||a==c", "[a]=[b],a", "Math.sign(a)", "a!=null&&a<b"]:
    f("numbers", e, NUM)
    f("fractions", e, FRAC)
f("numbers", "let d=a;d--;d++;return d", NUM)
f("int52", "let s=a;for(let i=0;i<5;i++)s+=b*1048576;return s", "[4294967295,4194304],[1e12,3]")
f("int52", "let s=0,v=new Uint32Array(3);v[1]=a;for(let i=0;i<3;i++)s+=v[i]*2;return s", "[4294967295,1],[7,2]")
f("random", "let x=Math.random();return x>=0&&x<1", NUM)
for op in ["^", ">>", "<<", "&", "|", "*", "-", "+", "/", "%", "**"]:
    f("bigint", f"a{op}b", "[12345678901234567890n,3n],[-7n,2n]", "[1n,1],[1,2],[3n,4n],['2','3']")
    f("mixed", f"a{op}b", "[12n,3n],[7,2],['4','1']", "[1n,1],[{},2],[null,true]")
f("bigint", "a>>>b", "[5,1],[{valueOf(){return 8}},1]", "[1n,1n],[1,2]")
f("bigint", "BigInt.asIntN(8,a)+BigInt.asUintN(8,b)", "[300n,-1n],[127n,5n]", "[1,1],[1n,2n]")
f("texts", "`${a}-${b}${c}`", TEXT)
f("texts", "a+b+c", TEXT)
for e in ["a.at(c)", "a.at(-c)", "a.charCodeAt(c)", "a.codePointAt(c)", "a.charAt(c)", "a[c]", "a.indexOf(b)", "a.lastIndexOf(b)", "a.includes(b)", "a.startsWith(b)", "a.endsWith(b)", "a.slice(c)", "a.slice(c,-1)", "a.substring(c,4)", "a.substr(c,2)", "a.toLowerCase()", "a.toUpperCase()", "a.trim()", "a.trimStart()", "a.split(b)", "a.split('')", "a.split(/b|o/)", "a.replace(b,'Z')", "a.replaceAll(b,'Z')", "a.replace(/[a-m]/g,'Z')", "a.replace(/[a-m]/g,x=>x+x)", "a.replace(b,x=>x+c)", "a.match(/[a-z]/)", "a.match(/[a-z]/g)", "a.search(/b|o/)", "a.localeCompare(b)", "a.concat(b)", "a.padStart(12,b)", "a.repeat(c)", "[...a].length", "a.valueOf()", "a.toString()", "a<b", "a==b", "a===b", "String(a)", "a.normalize()", "/b(.)/.exec(a)", "/b|o/.test(a)", "/B/i.test(a)", "a.length"]:
    f("texts", e, TEXT)
f("texts", "String.fromCharCode(a,b)", "[65,66],[300,97]")
f("texts", "String.fromCharCode(a)", "[65],[300]")
f("texts", "String.fromCodePoint(a)", "[65],[128512]")
f("texts", "parseInt(a,b)", "['12',10],['ff',16]")
f("texts", "parseInt(a)", "['12'],['7x']")
f("texts", "parseFloat(a)", "['1.5'],['7x']")
f("texts", "(a).toString(b)", "[255,16],[7,2]", "[1,99],[null,2],['x',2]")
f("texts", "let s='';for(const x of a)s+=x+'.';return s", TEXT)
f("regexp", "b.lastIndex=0;const x=b.exec(a);return x&&x.index+x[0]+b.lastIndex", "['xab',/a/g],['bba',/a/y]", "[1,/1/],['a',{}]")
f("regexp", "b.lastIndex=1;return b.test(a)+':'+b.lastIndex", "['xab',/a/g],['bba',/a/y]", "[1,/1/],['a',{}]")
f("regexp", "a.flags+a.global+a.ignoreCase+a.sticky+a.unicode+a.multiline+a.dotAll+a.hasIndices", "[/a/g],[/b/iy]", "[{}],[1]")
f("regexp", "new RegExp(a,b)", "['a+','g'],['b','i']", "['(','g'],[/x/,'zz'],[null]")
f("regexp", "const x=/a(b)?/g;return x.source+x.lastIndex", NUM)
f("regexp", "return [...a.matchAll(/a(.)/g)].map(x=>x[1]).join()", "['abac'],['xay']")
f("regexp", "/(\\d+)-(\\d+)/.exec(a);return RegExp.$1+RegExp.lastMatch", "['12-34'],['5-6']", "['x']")
f("regexp", "/a|bc/.test(a)?1:0", "['xbc'],['q']")
L = "[[1,2,3,4],2,1],[[5,6,7],6,0]"
for e in ["a.slice()", "a.slice(c)", "a.slice(c,3)", "a.concat(b)", "a.concat([b,c])", "a.concat(a)", "a.indexOf(b)", "a.includes(b)", "a.indexOf(b,c)", "a.lastIndexOf(b)", "a.join('-')", "a.at(c)", "a.at(-1)", "Array.isArray(a)", "[...a]", "[...a,b,...a]", "a.toSpliced(c,1)", "a.reverse()", "a.map(x=>x+b)", "a.filter(x=>x>b)", "a.reduce((x,y)=>x+y,0)", "a.some(x=>x==b)", "a.every(x=>x<b)", "a.find(x=>x>b)", "a.findIndex(x=>x>b)", "a.flat()", "a.keys().next().value", "[...a.entries()]", "Array.from(a)", "Array.of(a,b)", "a.fill(b)", "a.with(c,b)", "a.toSorted()", "a.sort((x,y)=>y-x)", "a.sort()", "Math.max(...a)", "Math.max.apply(null,a)", "c in a", "b in a", "Object.hasOwn(a,c)", "a.hasOwnProperty(c)"]:
    f("lists", e, L, "[[1.5,,2],1,1],[['a',{}],'a',1],[{length:2,0:1},1,0],[[],1,1],[null,1]")
f("lists", "const l=a.slice();l.push(b);l.push(b,c);const x=l.pop(),y=l.shift();l.unshift(b);l.unshift(b,c);const z=l.splice(1,2);const w=l.splice(0,1,c,c);return [l,x,y,z,w]", L, "[[1.5,,2],1,1],[['a',{}],'a',1],[[],1,1]")
f("lists", "const l=[];for(let i=0;i<5;i++)l[i]=a[i]??b;l.length=3;return l", L)
f("lists", "const l=new Array(b);l[0]=a[0];return l.length+S(l)", L, "[[1],-1],[[1],'x'],[[1],1.5]")
f("lists", "const l=Array(4).fill(b);return l", L)
f("lists", "const l=[1,2,3];l[c]=b;return l", L)
f("lists", "const l=[1.5,2.5,3];l[c]=b;return l[0]+l[1]", L)
f("lists", "const [x,...y]=a;return [x,y]", L)
f("lists", "class A extends Array{};const l=new A(3);l[0]=a[0];return l.map(x=>x*2).length+l.constructor.name", L)
f("lists", "let s=0;for(const [i,x] of a.entries())s+=i*x;return s", L)
f("lists", "let s=0;for(const x of a)s+=x;return s", L, "[[1.5,,2]],[new Set([1])],['ab'],[5]")
f("lists", "let s='';for(const k in a)s+=k+a[k]+(k in a)+a.hasOwnProperty(k);return s", L, "[{x:1,y:2}],['ab'],[null]")
O = "[{x:1,y:2},'x',3],[{x:5,y:6},'y',4]"
f("objects", "let s='';for(const k in a){s+=k+a[k]+(k in a)+Object.hasOwn(a,k);a[k]=c}return s", O, "[{__proto__:{q:1},z:2}],[[7]],['ab']")
for e in ["Object.keys(a)", "Object.values(a)", "Object.entries(a)", "Object.getOwnPropertyNames(a)", "Object.getOwnPropertySymbols(a)", "Reflect.ownKeys(a)", "Object.assign({},a)", "Object.assign({z:c},a,{w:b})", "Object.create(a)", "Object.create(null)", "Object.create(a).x", "({...a})", "({...a,z:c})", "const {x,...z}=a;return z", "a.toString()", "Object.prototype.toString.call(a)", "Object.prototype.toString.call(b)", "a.hasOwnProperty(b)", "Object.hasOwn(a,b)", "b in a", "'x' in a", "'q' in a", "a[b]", "a[b]=c", "delete a[b]", "delete a.x,a", "a?.x", "Object.getPrototypeOf(a)===Object.prototype", "Object.is(a,b)", "a instanceof Object", "Object.isFrozen(Object.freeze(a))", "({[b]:c})", "({get x(){return c},set x(v){},[b]:1}).x", "({get [b](){return c},set [b](v){}})[b]", "Object.defineProperty({},b,{value:c,enumerable:true})", "Object.defineProperty({},b,{get(){return c},enumerable:true})", "Object.defineProperty(a,'w',{value:c,configurable:true,writable:true}).w", "Object.fromEntries([[b,c]])", "a.__proto__===Object.prototype", "typeof a", "structuredClone===undefined"]:
    f("objects", e, O, "[[1,2],0,1],[1,'x',2],['str','length',1],[null,'x',1],[{__proto__:null,k:1},'k',2],[()=>1,'name',3]")
f("objects", "const o={};for(let i=0;i<12;i++)o['k'+i]=i*c;return o.k11+o.k3", O)
f("objects", "const o={x:c};const g=()=>o.x;o.x=b;if(c==99)return o;return g()", O, "[1,2,99]")
f("objects", "const o={x:c,y:{z:b}};if(a.x==77)return o;return o.x+o.y.z", O, "[{x:77},2,99]")
f("objects", "const o=[c,b];if(a.x==77)return o;return o[0]+o[1]", O, "[{x:77},2,99]")
f("objects", "const o=[c,...[b,c]];if(a.x==77)return o;return o.length", O, "[{x:77},2,99]")
f("objects", "const o=/a/g;if(a.x==77)return o;return o.lastIndex", O, "[{x:77},2,99]")
f("objects", "function g(){return c}if(a.x==77)return g;return g()", O, "[{x:77},2,99]")
f("objects", "function*g(){yield c}if(a.x==77)return g;return 1", O, "[{x:77},2,99]")
f("objects", "async function g(){return c}if(a.x==77)return g;return 1", O, "[{x:77},2,99]")
f("objects", "async function*g(){yield c}if(a.x==77)return g;return 1", O, "[{x:77},2,99]")
f("objects", "let z=c;const g=()=>++z;g();if(a.x==77)return g;return z", O, "[{x:77},2,99]")
f("objects", "const g=function(){return arguments.length+arguments[0]};return g(b,c)", O)
f("objects", "const g=(...z)=>z.length+z[0];return g(b,c)", O)
f("objects", "const g=(...z)=>Math.max(...z);return g(c,c+1)", O)
f("objects", "const h=(...q)=>q.length,g=(...z)=>h(...z,...z);return g(b,c)", O)
f("objects", "const h=function(){return arguments.length},g=function(){return h.apply(null,arguments)};return g(b,c)", O)
f("objects", "class H{constructor(x){this.x=x}};const g=function(){return new H(...arguments)};return g(b,c).x", O)
f("objects", "'use strict';const g=function(){'use strict';return arguments[1]};return g(b,c)", O)
C = "class P{#p;#q=1;static s=2;constructor(v){this.#p=v}get v(){return this.#p}set v(x){this.#p=x}has(o){return #p in o}#m(){return this.#q}m(){return this.#m()+this.#p}static is(o){return #m in o}}class Q extends P{constructor(v){super(v);this.w=v}m(){return super.m()+1}get v(){return super.v}set v(x){super.v=x}}"
f("classes", "const o=new Q(b);o.v=c;return o.v+o.m()+o.has(o)+P.is(o)", NUM, before=C)
f("classes", "return a.m()+a.v", "[new P(1)],[new Q(2)]", "[{}],[1]", before=C)
f("classes", "return a.has(b)", "[new P(1),new P(2)],[new P(1),{}]", "[new P(1),1]", before=C)
f("classes", "new (class{x=a;[b]=c;static y=1})", O)
f("classes", "a instanceof b", "[[],Array],[{},Array],[new Date(0),Date]", "[1,Array],[{},{[Symbol.hasInstance](){return true}}],[{},1],[{},Array.bind()]")
f("classes", "const g=a.bind(b,1);return g(c)", "[function(x,y){return this.q+x+y},{q:1},2]", "[1],[Math.max,null,9]")
f("classes", "a.toString().length", "[function(){}],[()=>1]")
f("getters", "a.k", "[{get k(){return 5}}],[{k:1}]", "[1],[null]")
f("getters", "a.k=b;return a.z", "[{set k(v){this.z=v}},1],[{set k(v){this.z=v}},2]", "[1,2],[null,1]")
f("getters", "a.size+b.size", "[new Map([[1,2]]),new Set([1])]", "[{},1],[new Set,new Map]")
K = "[new Map([[1,'a'],['k',2]]),'k',1],[new Map([[{},'a']]),1,'k']"
for e in ["a.get(b)", "a.has(b)", "a.set(b,c)", "a.delete(b)", "a.size", "let s='';for(const [k,v] of a)s+=k+v;return s", "let s='';a.forEach((v,k)=>{s+=k+v});return s", "[...a.keys()].length+[...a.values()].length", "const i=a.entries();return i.next().value+''+i.next().done", "new Map([[b,c]])", "new Set([b,c,b])", "new Set(a.keys()).size", "a.get(b*1)", "a.get(b+'')", "a.has(-0)"]:
    f("maps", e, K, "[new Set([1]),1],[{},1],[new Map([[NaN,1],[0,2]]),NaN],[1,2]")
for e in ["a.has(b)", "a.add(b)", "a.delete(b)", "a.size", "let s='';for(const x of a)s+=x;return s", "a.union(new Set([b]))", "let s=0;for(const x of a.keys())s+=1;return s"]:
    f("sets", e, "[new Set([1,'k']),1],[new Set(['z']),'z']", "[new Map([[1,1]]),1],[{},1]")
f("weak", "const m=new WeakMap,s=new WeakSet;m.set(a,b);s.add(a);return [m.get(a),m.has(a),s.has(a),m.get(b),m.delete(a),s.delete(a)]", O, "[1,2],[Symbol(),2]")
f("weak", "const m=new WeakMap;m.set(a,b);return m.get(a)", O, "[1,2]")
for t, v in [("Int8Array", "[1,2,3]"), ("Uint8ClampedArray", "[1,2,300]"), ("Int16Array", "[1,2,3]"), ("Uint32Array", "[1,4294967295,3]"), ("Float16Array", "[1.5,2,3]"), ("Float32Array", "[1.5,2,3]"), ("Float64Array", "[1.5,2,3]"), ("BigInt64Array", "[1n,2n,3n]")]:
    a = f"[new {t}({v}),1,{v}[1]]"
    for e in ["a[b]", "a[b]=c;return a", "a.length+a.byteLength+a.byteOffset", "new a.constructor(b+2)", "a.buffer.byteLength", "let s=a[0];for(let i=1;i<a.length;i++)s+=a[i];return s", "a.set([c],b);return a", "a.subarray(b)", "a.slice(b)", "a.indexOf(c)", "a.includes(c)", "b in a", "a.fill(c)", f"new {t}(a)"]:
        f("views", e, a, "[new Uint8Array(2),7,1],[[1,2],1,3],[{},1,1],[new Uint8Array(new ArrayBuffer(8,{maxByteLength:16}),1),2,5]")
for t, v in [("Int32Array", 7), ("Uint8Array", 7), ("BigInt64Array", "7n")]:
    f("atomics", f"const o=[];for(const k of ['add'])o.push(Atomics.add(a,b,c),Atomics.sub(a,b,c),Atomics.and(a,b,c),Atomics.or(a,b,c),Atomics.xor(a,b,c),Atomics.exchange(a,b,c),Atomics.compareExchange(a,b,c,c),Atomics.store(a,b,c),Atomics.load(a,b));return o.map(String).join()+Atomics.isLockFree(4)", f"[new {t}(4),1,{v}]", "[new Float64Array(1),0,1],[[1],0,1],[new Int32Array(1),5,1]")
for t in ["Int8", "Uint8", "Int16", "Uint16", "Int32", "Uint32", "Float16", "Float32", "Float64", "BigInt64", "BigUint64"]:
    v = "7n" if "Big" in t else "7.5" if "Fl" in t else "77"
    f("dataview", f"a.set{t}(b,c);a.set{t}(b,c,true);return [a.get{t}(b),a.get{t}(b,true),a.get{t}(b,c>1),a.byteLength].map(String).join()", f"[new DataView(new ArrayBuffer(16)),1,{v}],[new DataView(new ArrayBuffer(16)),3,{v}]", f"[new DataView(new ArrayBuffer(2)),9,{v}],[{{}},1,1],[new DataView(new ArrayBuffer(16)),1.5,null]")
f("dates", "[a.getTime(),a.getMilliseconds(),a.getUTCFullYear(),a.getUTCMonth(),a.getUTCDate(),a.getUTCHours(),a.getUTCDay(),a.getUTCSeconds(),a.getUTCMinutes(),a.getUTCMilliseconds(),a.valueOf()].join()", "[new Date(1e12)],[new Date(5)]", "[new Date(NaN)],[{}]")
f("dates", "a.setTime(b);return a.getTime()+(Date.now()>1e12)", "[new Date(1e12),5]", "[{},1],[new Date(1),NaN]")
f("dates", "a.getFullYear()+a.getMonth()+a.getDate()+a.getHours()+a.getMinutes()+a.getSeconds()+a.getDay()+a.getTimezoneOffset()", "[new Date(1e12)]", "[new Date(NaN)],[{}]")
f("symbols", "a.toString()+(a.description)+typeof Symbol(b)", "[Symbol('q'),'z']", "[1,2]")
f("symbols", "const o={[a]:b};return o[a]+(a in o)+Object.getOwnPropertySymbols(o).length", "[Symbol('q'),'z'],[Symbol.iterator,1]", "['x',2]")
for e in ["Promise.resolve(b)", "Promise.reject(b).catch(x=>x)", "new Promise((x,y)=>x(b))", "new Promise((x,y)=>y(b)).then(null,x=>x)", "Promise.resolve(b).then(x=>x+1)", "Promise.resolve(b).then(x=>x,y=>y).finally(()=>0)", "(async()=>await b)()", "(async()=>{try{await Promise.reject(b)}catch(e){return e}})()", "Promise.all([b,c])", "(async()=>{let s=0;for await(const x of [b,c])s+=x;return s})()", "(async()=>{async function*g(){yield b;yield c}let s=0;for await(const x of g())s+=x;return s})()"]:
    p("promises", f"function f(b,c){{return {e}}}globalThis.out='';let n=0;for(let i=0;i<60;i++)f(i,i+1).then(v=>{{n+=typeof v=='number'?v:1;out=String(n)}});for(const w of ['x',null,{{then(g){{g(4)}}}}])for(let i=0;i<4;i++)f(w,1).then(v=>{{out+=S(v)}},e=>{{out+=S(e)}});0")
f("generators", "let s=0;for(const x of g(b))s+=x;const i=g(c);i.next();i.return(4);return s", NUM, before="function*g(n){for(let i=0;i<4;i++){const x=yield n+i;if(x)return x}}")
f("generators", "return [...g(b)].length", NUM, before="function*g(n){yield*[n,1];try{yield 2}finally{n++}}")
T = "'use strict';function h(x,y){return x+y+(this===undefined?0:1)}function z(){return arguments.length}"
f("tails", "'use strict';return h(b,c)", NUM, before=T.replace("'use strict';", "", 1))
for e in ["h(...a)", "h.apply(null,a)", "z.apply(null,arguments)", "z(...a,...a)", "h.call(null,b,c)"]:
    rows.append(f"tails\t'use strict';{SEE}{T[13:]}function f(a,b,c){{return {e}}}function g(a,b,c){{return f(a,b,c)}}function k(a,b,c){{return 1+f(a,b,c)}}let r=[];for(let i=0;i<120;i++)r.push(f([i,1],i,2),g([i,1],i,2),k([i,1],i,2));for(const t of [[1.5],['x',2],{{length:3}},null])for(let i=0;i<3;i++)try{{r.push(f(t,1,2),g(t,1,2),k(t,1,2))}}catch(e){{r.push(e.name)}}r.slice(-50).join()+r.length")
rows.append(f"tails\t'use strict';function e(n){{return n?o(n-1):'even'}}function o(n){{return n?e(n-1):'odd'}}[e(5000),e(5001),o(20000)].join()")
f("super", "const o={__proto__:{get x(){return this.y},m(){return super.toString===undefined}},y:b,g(){return super.x},s(){super.y=c;return this.y},q(k){return super[k]},w(k){super[k]=c;return this[k]}};return [o.g(),o.s(),o.q('x'),o.w('t'),o.m()].join()", O)
f("evals", "eval('var q=1;function w(){return q+1}');return w()+q", NUM, turns=60)
f("evals", "with(a){x=c;return x+b}", O, turns=60)
f("evals", "globalThis===this?1:typeof globalThis", NUM)
f("holes", "try{let q=()=>w;if(c>50)q();let w=b;return q()}catch(e){return e.name}", NUM, "[1,2,99]")
f("many", "let s=0;for(const o of a)s+=o.x;for(const o of a)o.x=b;for(const o of a)o.n=b;for(const o of a)delete o.n;return s", "[[{x:1},{y:1,x:2},{z:1,x:3},{w:1,q:1,x:4}],2]", "[[{},{x:'a'}],1]")
f("many", "let s=0;for(const o of a)s+=o.x+('x' in o);return s", "[" + "[" + ",".join(f"{{k{i}:1,x:{i}}}" for i in range(14)) + "],2]", "[[{},{x:'a'}],1]")
f("many", "for(const o of a)o.x=b;for(const o of a)o.fresh=b;return a.length+a[3].x+a[4].fresh", "[" + "[" + ",".join(f"{{k{i}:1,x:{i}}}" for i in range(14)) + "],2]", "[[{},{x:'a'}],1]")
f("many", "let s='';for(const l of a)s+=l[b];for(const l of a)l[b]=c;return s", "[[[1,2],[1.5,2.5],['a','b'],new Int8Array(3),new Float64Array(3)],1,3]", "[[{},{x:'a'}],1]")
f("sinks", "let o={x:b,y:0};for(let i=0;i<20;i++){o={x:o.x+i,y:i}}return o.x+o.y", NUM)
f("sinks", "let o;if(b>2)o={x:b};else o={x:c};return o.x", NUM)
f("sinks", "const o={x:b,p:null};o.p=o;if(c==99)return o.p.p.x;return o.x", NUM, "[1,2,99]")
f("sinks", "let l=[b,c,1.5];if(c==99)return l;return l[0]+l[2]", NUM, "[1,2,99]")
f("sinks", "const l=new Array(4);l[0]=b;if(c==99)return l;return l[0]", NUM, "[1,2,99]")
f("sinks", "const m=new Map;m.set(b,c);const it=m.entries();if(c==99)return it.next().value;return m.get(b)", NUM, "[1,2,99]")
Path(__file__).parents[2].joinpath("tests/jsc/programs/nodes.txt").write_text("\n".join(rows) + "\n")
print(len(rows), "programs")
