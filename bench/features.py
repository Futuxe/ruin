"""Paired Linux measurements for opt-in runtime paths. Verify each launch."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile

from measure import CC, ROOT, RUIN, cpu, version

MEDIA = """fn main(){
    bytes src[16384]; bytes dst[16384];
    assert(read_into(src)==len(src));
    let rounds=parse_u64(arg(0));
    var total=0;
    for i in 0..rounds {
        copy_bytes(dst,0,src,0,len(src));
        OP
        total=total+dst[i%len(dst)];
    }
    write_from(dst,len(dst));
    print(total);
}"""


def media(tmp):
    data = bytes(range(256))*64
    mixed = bytearray()
    for i in range(0, len(data), 2):
        x = int.from_bytes(data[i:i+2], "little", signed=True)
        mixed.extend(min(32767, max(-32768, 2*x)).to_bytes(2, "little", signed=True))
    for label, op, output in (
        ("image", "invert_bytes(dst,len(dst));", bytes(x ^ 255 for x in data)),
        ("ascii", "lower_ascii(dst,len(dst));", data.lower()),
        ("pcm", "mix_pcm16(dst,src,len(dst));", bytes(mixed)),
    ):
        src, c = tmp / (label+".rj"), tmp / (label+".c")
        src.write_text(MEDIA.replace("OP", op))
        sp.run([RUIN, "build", src, "--speed", "--emit-c", "-o", c], check=True)
        for tag, flags in (("portable", ["-DRJ_SCALAR"]), ("simd", [])):
            binary = tmp / (label+tag)
            sp.run([CC, "-std=c11", "-O3", *flags, c, "-o", binary], check=True)
            yield label+"/"+tag, [binary, "16384"], data, output + f"{sum(output)}\n".encode()


def arenas(tmp):
    rounds = 250000
    expected = sum(i+(i%32) for i in range(rounds))
    for label, region, allocation, reserve in (
        ("grow", "", "", ""),
        ("reserved", "", "", "assert(try_reserve(items,32));"),
        ("region", "arena scratch[256];", "in scratch", ""),
    ):
        src, binary = tmp / (label+".rj"), tmp / label
        src.write_text(f"""fn main(){{ {region}
            let rounds=parse_u64(arg(0));var sum=0;
            for k in 0..rounds{{
                list items:u64 capacity 32 {allocation}; {reserve}
                for j in 0..32{{push(items,k+j);}}
                sum=sum+items[k%32];
            }} print(sum);}}""")
        sp.run([RUIN, "build", src, "--speed", "-o", binary], check=True)
        yield "lists/"+label, [binary,str(rounds)], b"", f"{expected}\n".encode()


def workers(tmp):
    src = tmp / "maps.rj"
    src.write_text("""fn inc(x:u64)->u64{return x+1;}
        fn main(){buffer b[2048];let rounds=parse_u64(arg(0));
            for i in 0..rounds{parallel_map(b,4,inc);}
            var sum=0;for i in 0..len(b){sum=sum+b[i];}print(sum);}""")
    # Speed builds can run the short kernel on the caller. Keep the original
    # workload and add a real threaded case for the worker reuse comparison.
    small = src.read_text()
    threaded = small.replace("return x+1;", "var y=x;for j in 0..8{y=(y*33+j)%65537;}return y;")
    x = 0
    for _ in range(200):
        for j in range(8):
            x = (x*33+j) % 65537
    for label, code, expected in (("small", small, 200), ("threaded", threaded, x)):
        src.write_text(code)
        for mode, flags in (("default", []), ("reuse", ["--reuse-workers"])):
            binary = tmp / (label+mode)
            sp.run([RUIN, "build", src, "--speed", *flags, "-o", binary], check=True)
            yield "maps/"+label+"/"+mode, [binary, "200"], b"", f"{expected*2048}\n".encode()


def measure(tmp, cases):
    probe = tmp / "probe"
    sp.run([CC, "-O2", "-DRJ_APP_METRICS", ROOT / "bench/peak.c", "-o", probe], check=True)
    rows = {k: dict(bytes=cmd[0].stat().st_size, wall_ms=[], cpu_ms=[], peak_kib=[])
            for k, cmd, _, _ in cases}
    rng = random.Random(530)
    for rep in range(12):
        rng.shuffle(cases)
        for k, cmd, data, expected in cases:
            p = sp.run([probe, *cmd], input=data, capture_output=True, timeout=30, check=True)
            if p.stdout != expected:
                raise ValueError(f"{k} output mismatch")
            wall, used, memory = p.stderr.split()
            if rep:
                rows[k]["wall_ms"].append(float(wall))
                rows[k]["cpu_ms"].append(float(used))
                rows[k]["peak_kib"].append(int(memory))
    summary = {k: {m: median(a) if isinstance(a, list) else a for m, a in row.items()} for k,row in rows.items()}
    return dict(cpu=cpu(), platform=platform.platform(), compiler=version([CC, "--version"]),
                ruin=version([RUIN, "--version"]), flags="-std=c11 -O3", medians=summary, samples=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--only", choices=["media", "arenas", "workers"])
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        tmp = Path(work)
        cases = []
        for workload in (media, arenas, workers):
            if not args.only or args.only == workload.__name__:
                cases.extend(workload(tmp))
        result = measure(tmp, cases)
    print(result["medians"])
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
