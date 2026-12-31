// Проверка Rust в Runix: rusttest
#![no_std]
#![no_main]
use runix::{collections::{BTreeMap, VecDeque}, *};
trait Animal { fn say(&self) -> String; }
struct Cat(u32); struct Dog;
impl Animal for Cat { fn say(&self) -> String { "мяу".repeat(self.0 as usize) } }
impl Animal for Dog { fn say(&self) -> String { "гав".into() } }
struct Bell(Rc<core::cell::Cell<i32>>);
impl Drop for Bell { fn drop(&mut self) { self.0.set(self.0.get() + 1) } }
fn div(a: i64, b: i64) -> Result<i64, String> { if b == 0 { Err("на ноль".to_string()) } else { Ok(a / b) } }
fn main() {
    let (mut ok, mut bad) = (0, 0);
    let mut t = |n: &str, r: bool| if r { ok += 1 } else { bad += 1; println!("BAD {}", n) };
    let mut v: Vec<i64> = (0..20000).map(|x| x * 7919 % 10007).collect(); v.sort(); t("sort", v.windows(2).all(|w| w[0] <= w[1]));
    t("iter", (1..=100).filter(|x| x % 3 == 0).map(|x| x * x).sum::<i32>() == 112761);
    let mut m = BTreeMap::new(); for w in "кот пёс кот рыба кот".split(' ') { *m.entry(w).or_insert(0) += 1; } t("map", m["кот"] == 3 && m.len() == 3);
    let z: Vec<Box<dyn Animal>> = vec![Box::new(Cat(2)), Box::new(Dog)]; t("trait", z.iter().map(|a| a.say()).collect::<Vec<_>>().join("-") == "мяумяу-гав");
    t("result", div(7, 2) == Ok(3) && div(1, 0).unwrap_err() == "на ноль");
    let c = Rc::new(core::cell::Cell::new(0)); { let _a = Bell(c.clone()); let _b = Bell(c.clone()); } t("drop", c.get() == 2);
    t("float", format!("{:.4} {}", 2.0f64 / 3.0, 0.1 + 0.2) == "0.6667 0.30000000000000004" && "3.25".parse::<f64>() == Ok(3.25));
    t("u128", (1u128 << 100).to_string() == "1267650600228229401496703205376");
    let mut q: VecDeque<u8> = VecDeque::new(); for i in 0..100 { q.push_back(i); if i % 2 == 0 { q.pop_front(); } } t("deque", q.len() == 50 && q[0] == 50);
    #[repr(align(64))] struct Big([u8; 100]); let b = Box::new(Big([7; 100])); t("align", &*b as *const Big as usize % 64 == 0 && b.0[99] == 7);
    t("file", fs::write("/rust-тест.txt", "раз\n") && fs::append("/rust-тест.txt", "два\n") && fs::read_to_string("/rust-тест.txt").as_deref() == Some("раз\nдва\n") && fs::remove("/rust-тест.txt") && fs::read("/rust-тест.txt").is_none());
    let a = ms(); sleep(60); let d = ms() - a; t("sleep", (40..1000).contains(&d)); t("time", now() > 1_700_000_000);
    println!("Rust 64: ok {}, bad {}", ok, bad);
    if args().len() > 1 { let v = args(); println!("Привет, {}!", v[1]); if v[1] == "panic" { let e: Vec<i32> = vec![]; println!("{}", e[v.len()]); } }
}
runix::main!(main);
