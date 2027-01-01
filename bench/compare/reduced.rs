use std::io::{self, Write};

fn main() -> io::Result<()> {
    let mut n: u64 = std::env::args().nth(1).unwrap().parse().unwrap();
    let mut sum = 1u64;
    while n > 0 {
        n -= 1;
        sum = sum.wrapping_mul(1664525).wrapping_add(n) % 1000000007;
    }
    let mut out = io::stdout().lock();
    writeln!(out, "{sum}")?;
    out.flush()
}
