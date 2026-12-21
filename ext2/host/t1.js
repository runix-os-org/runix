console.log("hello", 1+2, [1,2,3], {a:1,b:"x"});
let s = 0; for (let i = 0; i < 10; i++) s += i; console.log("sum", s);
function fib(n){ return n<2?n:fib(n-1)+fib(n-2); } console.log("fib", fib(20));
const add = (a,b=5) => a+b; console.log(add(1), add(1,2));
class A { constructor(x){ this.x=x; } get dbl(){ return this.x*2; } static make(){ return new A(7);} toString(){return `A(${this.x})`;} }
class B extends A { constructor(){ super(3); this.y=1; } hi(){ return "B"+super.toString(); } }
const b = new B(); console.log(b.x, b.dbl, b.hi(), A.make().x, b instanceof A, String(b));
const {x, y:yy, ...rest} = {x:1, y:2, z:3, w:4}; console.log(x, yy, JSON.stringify(rest));
const [p, , q=9, ...r] = [1,2,undefined,4,5]; console.log(p,q,r);
console.log([3,1,2].sort(), [3,1,10,2].sort((a,b)=>a-b), [1,2,3].map(x=>x*2).filter(x=>x>2).reduce((a,b)=>a+b,0));
console.log("abc".toUpperCase(), "a-b-c".split("-"), "Привет".length, "Привет".slice(1,3), "x".padStart(3,"0"));
console.log(JSON.parse('{"a":[1,2,{"b":null}],"c":"\\u0041"}').a[2], JSON.stringify({a:[1,{b:2}]},null,2));
console.log(/(\d+)-(\d+)/.exec("tel 12-345").slice(1), "a1b22c333".replace(/\d+/g, m=>"["+m+"]"), /^[а-я]+$/i.test("ПрИвЕт"));
try { null.x } catch (e) { console.log("caught", e.name, e.message); }
try { throw new RangeError("bad") } catch ({name, message}) { console.log(name, message) } finally { console.log("fin") }
const m = new Map([[1,"a"],["k",2]]); m.set({},3); console.log(m.size, m.get(1), [...m.keys()].length);
const st = new Set([1,2,2,3]); console.log(st.size, [...st]);
let o = {a:{b:{c:5}}}; console.log(o?.a?.b?.c, o?.z?.b?.c, o.z ?? "def", typeof undefinedVar);
label: for (const i of [1,2,3]) { for (const j of [1,2]) { if (j==2) continue label; if (i==3) break label; console.log("ij",i,j); } }
switch (3) { case 1: console.log("one"); case 3: console.log("three"); case 4: console.log("four"); break; default: console.log("def"); }
console.log(0.1+0.2, 1/3, 1e21, 123456789012, -0, (255).toString(16), (3.14159).toFixed(2), parseInt("42px"), Number("0x1f"));
const p1 = new Promise(res => setTimeout(()=>res(42), 10)); p1.then(v => console.log("promise", v));
(async () => { const v = await p1; console.log("await", v); const w = await Promise.all([1, Promise.resolve(2)]); console.log("all", w); })();
console.log([..."héllo"].length, Object.entries({a:1,b:2}), Array.from({length:3},(_, i)=>i*i));
var counter = (function(){ let c=0; return { inc(){ return ++c; } }; })(); counter.inc(); console.log("counter", counter.inc());
console.log(`multi ${1+1} and ${"x".repeat(3)}`, String.raw`a\nb`, [1,[2,[3,[4]]]].flat(Infinity));
console.log(new Date(2024, 0, 31).getMonth(), new Date("2024-03-05T10:20:30Z").toISOString());
function* g(){ yield 1; }
