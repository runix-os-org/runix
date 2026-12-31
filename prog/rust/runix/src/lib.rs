//! Rust для Runix (64 бита). Стандартной `std` нет, вместо неё — `alloc` (Vec, String, BTreeMap...) и эта библиотека.
//! Программа: `#![no_std] #![no_main] use runix::*; fn main() { println!("Привет"); } runix::main!(main);`
#![no_std]
pub extern crate alloc;
pub use alloc::{borrow::ToOwned, boxed::Box, collections, format, rc::Rc, string::{String, ToString}, sync::Arc, vec, vec::Vec};
use core::alloc::{GlobalAlloc, Layout};
use core::ffi::{c_char, c_int, c_long, c_uchar, c_uint, c_void};
use core::fmt::{self, Write};

extern "C" {
    fn aligned_alloc(a: usize, n: usize) -> *mut c_void;
    fn malloc(n: usize) -> *mut c_void;
    fn realloc(p: *mut c_void, n: usize) -> *mut c_void;
    fn free(p: *mut c_void);
    fn write(fd: c_int, p: *const c_void, n: usize) -> isize;
    fn read(fd: c_int, p: *mut c_void, n: usize) -> isize;
    fn exit(code: c_int) -> !;
    fn fopen(p: *const c_char, m: *const c_char) -> *mut c_void;
    fn fread(p: *mut c_void, s: usize, n: usize, f: *mut c_void) -> usize;
    fn fwrite(p: *const c_void, s: usize, n: usize, f: *mut c_void) -> usize;
    fn fclose(f: *mut c_void) -> c_int;
    fn remove(p: *const c_char) -> c_int;
    fn time(t: *mut c_long) -> c_long;
    fn rx_ms() -> c_uint;
    fn rx_sleep(ms: c_int);
    fn rx_fb(pix: *const c_uchar, w: c_int, h: c_int, pal: *const c_uchar) -> c_int;
    fn rx_getkey_nowait() -> c_int;
    fn rx_note(freq: c_int, ms: c_int) -> c_int;
    fn rx_mouse_at(x: *mut c_int, y: *mut c_int) -> c_int;
    fn rx_fetch(url: *const c_char, buf: *mut c_void, max: c_int) -> c_int;
    fn rx_charmap(c: c_int) -> c_int;
    fn rx_desk(op: c_int, s: *const c_char) -> c_int;
}

struct Heap;
unsafe impl GlobalAlloc for Heap {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 { (if l.align() <= 16 { malloc(l.size()) } else { aligned_alloc(l.align(), (l.size() + l.align() - 1) & !(l.align() - 1)) }) as *mut u8 }
    unsafe fn dealloc(&self, p: *mut u8, _: Layout) { free(p as *mut c_void) }
    unsafe fn realloc(&self, p: *mut u8, l: Layout, n: usize) -> *mut u8 {
        if l.align() <= 16 { return realloc(p as *mut c_void, n) as *mut u8; }
        let q = self.alloc(Layout::from_size_align_unchecked(n, l.align()));
        if !q.is_null() { core::ptr::copy_nonoverlapping(p, q, l.size().min(n)); self.dealloc(p, l); }
        q
    }
}
#[global_allocator]
static HEAP: Heap = Heap;

#[panic_handler]
fn panic(i: &core::panic::PanicInfo) -> ! { eprintln!("\n{}", i); unsafe { exit(101) } }

/// Текст UTF-8 -> буквы Runix (у него свои однобайтовые коды), в конце ноль
fn codes(s: &str) -> Vec<u8> {
    let mut o = Vec::with_capacity(s.len() + 1);
    for c in s.chars() { if (c as u32) < 128 { o.push(c as u8) } else { let k = unsafe { rx_charmap((0x8000_0000u32 | c as u32) as c_int) }; o.push(if k > 0 && k < 256 { k as u8 } else { b'?' }) } }
    o.push(0); o
}
fn text(b: &[u8]) -> String { b.iter().map(|&c| if c < 128 { c as char } else { char::from_u32(unsafe { rx_charmap(c as c_int) } as u32).unwrap_or('?') }).collect() }

pub struct Out(pub i32);
impl Write for Out {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let b = codes(s); let mut i = 0; let n = b.len() - 1;
        while i < n { let k = unsafe { write(self.0, b.as_ptr().add(i) as *const c_void, n - i) }; if k <= 0 { return Err(fmt::Error); } i += k as usize; }
        Ok(())
    }
}
#[macro_export] macro_rules! print { ($($a:tt)*) => {{ use core::fmt::Write; let _ = $crate::Out(1).write_str(&$crate::format!($($a)*)); }} }
#[macro_export] macro_rules! println { () => { $crate::print!("\n") }; ($($a:tt)*) => {{ use core::fmt::Write; let mut s = $crate::format!($($a)*); s.push('\n'); let _ = $crate::Out(1).write_str(&s); }} }
#[macro_export] macro_rules! eprintln { ($($a:tt)*) => {{ use core::fmt::Write; let mut s = $crate::format!($($a)*); s.push('\n'); let _ = $crate::Out(2).write_str(&s); }} }
/// Точка входа: `runix::main!(main);`
#[macro_export] macro_rules! main { ($f:path) => { #[export_name = "main"] pub extern "C" fn __runix_start(n: i32, v: *const *const core::ffi::c_char) -> i32 { $crate::set_args(n, v); $f(); 0 } } }

static mut ARGS: (i32, *const *const c_char) = (0, core::ptr::null());
#[doc(hidden)] pub fn set_args(n: i32, v: *const *const c_char) { unsafe { ARGS = (n, v) } }
/// Слова после имени программы (первое — само имя)
pub fn args() -> Vec<String> { unsafe { let (n, v) = ARGS; (0..n as usize).map(|i| text(core::ffi::CStr::from_ptr(*v.add(i)).to_bytes())).collect() } }
/// Прочитать строку с клавиатуры; None — ввод закончился
pub fn input(prompt: &str) -> Option<String> {
    print!("{}", prompt); let mut l = Vec::new(); let mut b = [0u8; 1];
    loop { if unsafe { read(0, b.as_mut_ptr() as *mut c_void, 1) } <= 0 { if l.is_empty() { return None; } break; } if b[0] == b'\n' { break; } if b[0] != b'\r' { l.push(b[0]); } }
    Some(text(&l))
}

pub mod fs {
    use super::*;
    pub fn read(p: &str) -> Option<Vec<u8>> {
        let f = unsafe { fopen(codes(p).as_ptr() as *const c_char, c"rb".as_ptr()) }; if f.is_null() { return None; }
        let mut o = Vec::new(); let mut b = vec![0u8; 4096];
        loop { let n = unsafe { fread(b.as_mut_ptr() as *mut c_void, 1, b.len(), f) }; if n == 0 { break; } o.extend_from_slice(&b[..n]); }
        unsafe { fclose(f); } Some(o)
    }
    pub fn read_to_string(p: &str) -> Option<String> { String::from_utf8(read(p)?).ok() }
    fn put(p: &str, d: &[u8], m: &core::ffi::CStr) -> bool { let f = unsafe { fopen(codes(p).as_ptr() as *const c_char, m.as_ptr()) }; if f.is_null() { return false; } let n = unsafe { fwrite(d.as_ptr() as *const c_void, 1, d.len(), f) }; (unsafe { fclose(f) }) == 0 && n == d.len() }
    pub fn write(p: &str, d: impl AsRef<[u8]>) -> bool { put(p, d.as_ref(), c"wb") }
    pub fn append(p: &str, d: impl AsRef<[u8]>) -> bool { put(p, d.as_ref(), c"ab") }
    pub fn remove(p: &str) -> bool { unsafe { super::remove(codes(p).as_ptr() as *const c_char) == 0 } }
}
/// Кадр в окно: точки по 8 бит и палитра из 256 цветов (3 байта на цвет), не больше 640x480
pub fn frame(pix: &[u8], w: usize, h: usize, palette: &[u8; 768]) -> bool { assert!(pix.len() >= w * h && w <= 640 && h <= 480); unsafe { rx_fb(pix.as_ptr(), w as c_int, h as c_int, palette.as_ptr()) >= 0 } }
/// Нажатая клавиша, не дожидаясь (стрелки 0x80..0x83: вверх, вниз, влево, вправо)
pub fn key() -> Option<u8> { let k = unsafe { rx_getkey_nowait() }; if k < 0 { None } else { Some(k as u8) } }
/// Мышь: x, y, кнопки (1 левая, 2 правая); None — окно не сверху
pub fn mouse() -> Option<(i32, i32, i32)> { let (mut x, mut y) = (0, 0); let b = unsafe { rx_mouse_at(&mut x, &mut y) }; if b < 0 { None } else { Some((x, y, b & 3)) } }
pub fn ms() -> u32 { unsafe { rx_ms() } }
pub fn sleep(ms: u32) { unsafe { rx_sleep(ms as c_int) } }
/// Секунды с 1970 года
pub fn now() -> i64 { unsafe { time(core::ptr::null_mut()) as i64 } }
pub fn note(hz: u32, ms: u32) { unsafe { rx_note(hz as c_int, ms as c_int); } }
/// Скачать http/https адрес
pub fn fetch(url: &str, max: usize) -> Option<Vec<u8>> { let mut b = vec![0u8; max]; let n = unsafe { rx_fetch(codes(url).as_ptr() as *const c_char, b.as_mut_ptr() as *mut c_void, max as c_int) }; if n < 0 { return None; } b.truncate(n as usize); Some(b) }
/// Уведомление на рабочем столе
pub fn notify(s: &str) -> bool { unsafe { rx_desk(0, codes(s).as_ptr() as *const c_char) == 0 } }
/// Открыть программу ("Files"), файл, папку или сайт (сайт — когда эта программа закончится)
pub fn open(s: &str) -> bool { unsafe { rx_desk(1, codes(s).as_ptr() as *const c_char) >= 0 } }
pub fn quit(code: i32) -> ! { unsafe { exit(code) } }
