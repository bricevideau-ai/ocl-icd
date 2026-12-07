// Negative control for the typed-forwarder design.
//
// The whole point of replacing the usize trampoline with typed slot calls:
// calling a wide slot function through a too-short signature MUST be a
// compile error (E0061), not a silent truncation. check_compile_fail.sh
// asserts rustc REJECTS this file -- a gate that cannot fail is no gate.
#![allow(dead_code)]

type F14 = unsafe extern "C" fn(
    usize, usize, usize, usize, usize, usize, usize,
    usize, usize, usize, usize, usize, usize, usize,
) -> i32;

fn main() {
    let f: F14 = unsafe { std::mem::transmute(0usize) };
    // 10 arguments against a 14-argument signature: must not compile.
    let _ = f(1, 2, 3, 4, 5, 6, 7, 8, 9, 10);
}
