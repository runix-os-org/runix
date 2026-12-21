let m2 = {}; 
try { for (let r = 0; r < 5; r++) { m2 = {}; for (let i = 0; i < 30000; i++) m2["r" + r + "_" + i] = i; console.log("round", r); } } catch (e) { console.log("ERR", e.message); }
