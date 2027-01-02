"""Paired Linux measurements of map scheduling and agent payload storage."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess as sp
import tempfile

from features import measure
from measure import ROOT, RUIN, version

MAP = """fn adjust(x:u64)->u64{return x*17+3;}
fn main(){
    let workers=parse_u64(arg(0));
    let rounds=parse_u64(arg(1));
    LIST
    for i in 0..rounds{parallel_map(data,workers,adjust);}
    var sum=0;
    for i in 0..len(data){sum=sum+data[i];}
    print(sum);
}"""

SAMPLES = """agent fold(sample:u64) capacity 1048576 {
    state checksum=0;
    state count=0;
    checksum=checksum*33+sample;
    count=count+1;
    if count==1048576{print(checksum);}
}
fn main(){
    bytes page[16384];
    for batch in 0..64{
        assert(read_into(page)==len(page));
        for i in 0..len(page){
            let sample=page[i];
            send(fold,sample);
        }
    }
    assert(drain(1048576));
}"""


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare(tmp, old):
    cases, compilers, binaries, storage = [], {}, {}, {}
    samples = tmp / "samples.rj"
    samples.write_text(SAMPLES)
    payload = bytes(range(256)) * 4096
    mask = (1 << 64) - 1
    checksum = 0
    for byte in payload:
        checksum = (checksum*33 + byte) & mask
    versions = {"new": Path(RUIN)}
    if old:
        versions["old"] = old.resolve()

    def build(tag, name, source, reuse=False):
        binary = tmp / (tag + "-" + name)
        flags = ["--reuse-workers"] if reuse else []
        sp.run([versions[tag], "build", source, "--speed", *flags, "-o", binary], check=True)
        binaries[f"{tag}/{name}"] = digest(binary)
        return binary

    for tag, compiler in versions.items():
        compilers[tag] = dict(version=version([compiler, "--version"]), sha256=digest(compiler))
        storage[tag] = json.loads(sp.check_output([compiler, "check", samples, "--resources"]))
        binary = build(tag, "bytes", samples)
        cases.append((f"{tag}/bytes", [binary], payload, f"{checksum}\n".encode()))
        for size in (256, 2048, 4096, 4097, 65536):
            source = tmp / f"map{size}.rj"
            if size <= 4096:
                setup = f"buffer data[{size}];for i in 0..len(data){{data[i]=i;}}"
            else:
                setup = (f"list data:u64 capacity {size};assert(try_reserve(data,{size}));"
                         f"for i in 0..{size}{{push(data,i);}}")
            source.write_text(MAP.replace("LIST", setup))
            rounds = 100
            total = size*(size-1)//2
            for _ in range(rounds):
                total = (17*total + 3*size) & mask
            for reuse in (False, True):
                mode = "pool" if reuse else "default"
                name = f"{size}-{mode}"
                binary = build(tag, name, source, reuse)
                for workers in ([4] if reuse else [1, 4]):
                    key = f"{tag}/{size}/{mode}/{workers}"
                    cases.append((key, [binary, str(workers), str(rounds)], b"", f"{total}\n".encode()))
    report = measure(tmp, cases)
    report.update(compilers=compilers, binary_sha256=binaries, resources=storage)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    opt = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(Path(work), opt.old)
    print(result["resources"])
    for key, row in result["medians"].items():
        print(key, row)
    with opt.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
