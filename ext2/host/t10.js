const mm = {}; for (let i = 0; i < 40000; i++) mm["k" + i] = i; console.log(Object.keys(mm).length, mm.k39999);
let m2 = {}; for (let r = 0; r < 5; r++) { m2 = {}; for (let i = 0; i < 30000; i++) m2["r" + r + "_" + i] = i; } console.log("ok rounds");
