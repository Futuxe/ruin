use std::thread;

fn apply(values: &mut [u64]) {
    for x in values {
        for _ in 0..48 {
            *x = 4 * *x * (65535 - *x) / 65535;
        }
    }
}

fn main() {
    let mut args = std::env::args().skip(1);
    let count: usize = args.next().unwrap().parse().unwrap();
    let workers: usize = args.next().unwrap().parse().unwrap();
    assert!(count <= 4194304 && (1..=32).contains(&workers));
    let mut data = Vec::with_capacity(count);
    for i in 0..count {
        data.push((i % 65536) as u64);
    }
    if count < 2 || workers == 1 {
        apply(&mut data);
    } else {
        let n = workers.min(count);
        thread::scope(|s| {
            let mut rest = data.as_mut_slice();
            for i in 0..n-1 {
                let (chunk, tail) = rest.split_at_mut(count / n + (i < count % n) as usize);
                s.spawn(move || apply(chunk));
                rest = tail;
            }
            apply(rest);
        });
    }
    println!("{}", data.iter().sum::<u64>());
}
