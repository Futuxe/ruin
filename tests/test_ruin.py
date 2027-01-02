"""Public CLI and compiled binary tests, no third-party packages."""
import json
import os
from pathlib import Path
import random
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
EXT = ".exe" if os.name == "nt" else ""
RUIN = ROOT / ("ruin" + EXT)
EXAMPLES = ROOT / "examples"


class Ruin(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="ruin test ")
        self.addCleanup(temp.cleanup)
        self.cwd = Path(temp.name)
        self.file = self.cwd / "example input.rj"

    def cli(self, *args, status=0, data=b"", cc=None):
        env = os.environ.copy()
        if cc is not None:
            env["CC"] = cc
        p = subprocess.run([RUIN, *args], input=data, capture_output=True, timeout=30,
                           env=env, cwd=self.cwd)
        self.assertEqual(p.returncode, status, (args, p.stdout, p.stderr))
        return p

    def put(self, source):
        self.file.write_bytes(source.encode() if isinstance(source, str) else source)
        return self.file

    def output(self, source, *args):
        p = self.cli("run", self.put(source), "--", *args)
        self.assertEqual(p.stderr, b"")
        return p.stdout.decode().replace("\r\n", "\n")

    def error(self, source, code, runtime=False):
        result = self.cli("run" if runtime else "check", "--json", self.put(source),
                          status=4 if runtime else 1)
        error = json.loads(result.stderr)
        self.assertEqual(error["code"], code, error)
        self.assertEqual(error["file"], str(self.file))
        self.assertEqual(error["severity"], "error")
        self.assertGreater(error["line"], 0)
        self.assertGreater(error["column"], 0)
        return error

    def test_documented_programs(self):
        pages = [ROOT / "README.md", *(ROOT / "docs").glob("*.md")]
        seen = 0
        for page in pages:
            programs = re.findall(r"```rj\n(.*?)```", page.read_text(encoding="utf-8"), re.S)
            for i, program in enumerate(programs):
                with self.subTest(page=page.name, index=i):
                    self.cli("fmt", "--check", self.put(program))
                    self.cli("run", self.file)
                    seen += 1
        self.assertGreaterEqual(seen, 5)

    def test_array_parameters(self):
        src = """fn change(a:bytes,b:bytes,t:buffer){a[0]=42;t[1]=b[0]+len(t);}
            fn relay(a:bytes,t:buffer){change(a,a,t);}
            fn main(){bytes a[32];buffer t[3];relay(a,t);print(t[1]);print(a[0]);}"""
        self.assertEqual(self.output(src), "45\n42\n")
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["buffer_bytes"], 56)
        self.error("fn e(a:bytes){a[len(a)]=0;}fn main(){bytes a[1];e(a);}", "R101", True)
        self.error("fn e(a:bytes){}fn main(){buffer a[1];e(a);}", "E326")
        self.error("fn e(a:bytes)->u64{return a;}fn main(){}", "E305")
        self.error("agent a(n:bytes) capacity 1{}fn main(){}", "E203")

    def test_bulk_memory(self):
        src = """fn edit(b:bytes) {
            assert(put_str(b,0,"abc")==3);
            copy_bytes(b,1,b,0,3);
            fill_bytes(b,4,2,33);
            copy_bytes(b,6,b,6,0);
            assert(find_byte(b,6,33)==4);
            assert(find_byte(b,3,33)==3);
            write_from(b,6);
        } fn main(){bytes b[6];edit(b);}"""
        self.assertEqual(self.output(src), "aabc!!")
        for stmt, code in [
            ("copy_bytes(b,1,b,0,18446744073709551615);", "R101"),
            ("copy_bytes(b,0,b,18446744073709551615,1);", "R101"),
            ("let n=put_str(b,1,\"abc\");", "R101"),
            ("fill_bytes(b,0,1,256);", "R106"),
            ("let n=find_byte(b,4,0);", "R101")]:
            self.error("fn main(){bytes b[3];"+stmt+"}", code, True)

    def test_native_abi(self):
        self.put("""extern fn process(text:str, b:bytes, t:buffer, delta:i64, ok:bool)->u64;
            extern fn ignored();
            fn main(){bytes b[3];buffer t[2];print(process("hello",b,t,-5,true));
                print(b[1]);print(t[1]);}""")
        adapter = self.cwd / "native file.c"
        adapter.write_text("""#include <string.h>
            uint64_t rj_native_process(const char *s, uint8_t *b, uint64_t n,
                uint64_t *t, uint64_t m, int64_t delta, bool ok){
                if(n!=3 || m!=2 || !ok) return 0;
                b[1]=42;t[1]=(uint64_t)(delta+50);return strlen(s);
            }""")
        self.cli("check", self.file, cc="missing-compiler")
        self.cli("fmt", self.file, "--write")
        self.cli("fmt", self.file, "--check")
        emitted = self.cli("build", self.file, "--emit-c").stdout
        self.assertNotIn(b"ignored", emitted)
        self.assertIn(b"rj_native_process(", emitted)
        self.cli("run", self.file, status=2)
        self.cli("build", self.file, "--native", adapter, "--force", "-o", adapter, status=2)
        out = self.cli("run", self.file, "--native", adapter, "--speed")
        self.assertEqual(out.stdout.splitlines(), [b"5", b"42", b"45"])
        adapter.write_text("void rj_native_process(void){}")
        p = self.cli("build", self.file, "--native", adapter, "--json", status=3)
        self.assertEqual(json.loads(p.stderr)["code"], "E002")

    def test_native_contract_errors(self):
        self.error("extern fn main();", "E317")
        self.error("extern fn a()->str;fn main(){}", "E331")
        self.error("extern fn a(x:u64,x:u64);fn main(){}", "E301")
        self.error("extern fn a(x:bytes);fn main(){a(2);}", "E326")
        self.assertEqual(self.output("extern fn unused();fn main(){print(2);}"), "2\n")
        for args in [("--native", "absent.c"), ("--link", "-o"), ("--link", "file;exit"),
                     ("--include", "missing"), ("--emit-c", "--link", "m")]:
            self.cli("build", self.file, *args, status=2)

    def test_byte_count_oracle(self):
        src = """fn tally(b:bytes,lo:u64,hi:u64,seed:u64){
            var count=seed;
            for i in lo..hi{if b[i]==00010{count=count+1;}}
            print(count);
            for j in lo..hi{if b[j]!=255{count=count+1;}}
            print(count);
        }
        fn main(){bytes a[32768];let n=read_into(a);
            tally(a,0,n,18446744073709551615);
            tally(a,1,n,9);tally(a,32768,32768,7);
            tally(a,18446744073709551615,2,11);
        }"""
        self.put(src)
        code = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertEqual(code.count(b"uint16_t rj_matches"), 2)
        rng = random.Random(4421)
        packets = [b"", b"\n", b"\n"*32768, b"\xff"*32768, bytes(range(256))*128]
        packets += [bytes(rng.choice((0, 10, 100, 255)) for _ in range(n))
                    for n in (7, 8, 15, 16, 17, 255, 1025, 32767)]
        for opts in ([], ["--speed"]):
            self.cli("build", self.file, *opts, "--force", "-o", "count")
            for packet in packets:
                expected = []
                for block, seed in [(packet, 2**64-1), (packet[1:], 9), (b"", 7), (b"", 11)]:
                    a = (seed + block.count(10)) % 2**64
                    expected += [a, (a + len(block) - block.count(255)) % 2**64]
                proc = subprocess.run([self.cwd / ("count"+EXT)], input=packet,
                                      capture_output=True, timeout=10, check=True)
                self.assertEqual(list(map(int, proc.stdout.split())), expected)

    def test_byte_count_fallback(self):
        src = """fn main(){bytes b[2];var c=0;
            for i in 0..2{if b[i]==c{c=c+1;}}
            for i in 0..2{if b[i]==0{c=c+2;}}
            for i in 0..2{if b[i]!=0{c=c+1;}else{c=c+3;}}
            for i in 0..2{if b[i]==0{c=c+1;write(i);}}
            print(c);
            for i in 0..3{if b[i]==0{c=c+1;}}
            print(c);}"""
        self.put(src)
        code = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertEqual(code.count(b"uint16_t rj_matches"), 1)
        outcomes = []
        for opts in ([], ["--speed"]):
            p = self.cli("run", self.file, "--json", *opts, status=4)
            self.assertEqual(p.stdout.splitlines(), [b"0113"])
            self.assertEqual(json.loads(p.stderr)["code"], "R101")
            outcomes.append((p.stdout, p.stderr))
        self.assertEqual(*outcomes)

    def test_range_bounds_fast_path(self):
        src = """fn walk(a:bytes,b:buffer,n:u64){
            for i in 0..n { if i==3 {break;} b[i]=a[i]+i; }
        }
        fn main(){bytes a[4];buffer b[3];fill_bytes(a,0,4,50);
            walk(a,b,3);print(b[2]);walk(a,b,100);print(b[2]);}"""
        self.put(src)
        code = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertIn(b"<= n_a &&", code)
        self.assertIn(b"<= n_b", code)
        for opts in ([], ["--speed"]):
            self.assertEqual(self.cli("run", self.file, *opts).stdout.splitlines(), [b"52", b"52"])

    def test_oversize_range_preserves_effect_order(self):
        src = """fn main(){bytes a[3];for i in 0..5{
            write(i); if i==3 {continue;} write(a[i]);
        }}"""
        self.put(src)
        for opts in ([], ["--speed"]):
            result = self.cli("run", self.file, "--json", *opts, status=4)
            self.assertEqual(result.stdout, b"00102034")
            self.assertEqual(json.loads(result.stderr)["code"], "R101")
        self.put("fn main(){bytes b[2];for i in 0..2{b[i]=b[i+1];}}")
        self.assertIn(b"R101", self.cli("run", self.file, "--speed", status=4).stderr)

    def test_nested_range_versioning(self):
        src = """fn main(){buffer b[3];for i in 0..3{
            for j in 0..3 {b[i]=b[j]+1;} write(b[i]);
        }}"""
        self.put(src)
        self.assertEqual(self.cli("run", self.file, "--speed").stdout,
                         self.cli("run", self.file).stdout)

    def test_failure_messages(self):
        src = r'fn main(){fail("failed \"test\" at 50%\nretry");}'
        self.assertEqual(self.error(src, "R111", True)["message"], 'failed "test" at 50%\nretry')
        self.assertEqual(self.cli("run", self.file, "--speed", status=4).stdout, b"")
        self.error("fn main(){fail(arg(0));}", "E332")
        self.error('fn main(){fail("stop");print(1);}', "E307")
        self.cli("check", self.put('fn stop()->u64{fail("stop");}fn main(){}'))

    def test_structs(self):
        src = """fn swap(p:Pair)->Pair{return Pair(p.y,p.x);}
        struct Pair{x:u64,y:u64,}
        fn main(){var p:Pair=Pair(1,2);let q=swap(p);p=Pair(3,4);
        print(q.x);print(swap(q).x);print(p.y);}"""
        self.assertEqual(self.output(src), "2\n1\n4\n")
        formatted = self.cli("fmt", self.file).stdout
        self.assertIn(b"swap(q).x", formatted)
        # On Windows the console stream emits CRLF. Check the canonical file
        # written by the formatter, independently of stdout translation.
        self.cli("fmt", "--write", self.file)
        self.assertEqual(self.file.read_bytes(), formatted.replace(b"\r\n", b"\n"))
        self.cli("fmt", "--check", self.file)

    def test_struct_errors(self):
        for src, error in [
            ("struct X{a:u64,a:str} fn main(){}", "E334"),
            ("struct X{x:X} fn main(){}", "E334"),
            ("fn f(a:Unknown){}fn main(){}", "E333"),
            ("struct main{a:str}", "E317"),
            ("struct X{a:u64}extern fn f(p:X);fn main(){}", "E331"),
            ("struct X{a:u64}extern fn f()->X;fn main(){}", "E331"),
            ("struct X{a:u64}fn main(){print(X(1));}", "E304"),
            ("struct X{a:u64}fn main(){print(X(1)==X(1));}", "E304"),
            ("struct X{a:u64}fn main(){print(X(1).b);}", "E335"),
            ("fn main(){print(1.x);}", "E335"),
            ("struct X{a:u64}struct Y{a:u64}fn main(){let a:X=Y(1);}", "E304"),
            ("struct X{a:u64}fn main(){let x=X(true);}", "E304"),
            ("struct X{a:u64}fn main(){let x=X();}", "E320"),
        ]:
            with self.subTest(source=src):
                self.error(src, error)

    def test_record_mailboxes(self):
        src = """struct Msg{n:u64,flag:bool}
        agent a(x:Msg)capacity 2{if x.flag{print(x.n);send(b,x);}}
        agent b(x:Msg)capacity 1{print(20);}
        fn main(){var p=Msg(10,true);send(a,p);p=Msg(12,false);send(a,p);
        assert(step());assert(drain(2));}"""
        self.assertEqual(self.output(src), "10\n20\n")
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["payload_bytes"], 32)
        src = """struct Msg{n:u64}agent a(x:Msg)capacity 3{print(1);}
        fn main(){send(a,Msg(2));assert(drain(LIMIT));}"""
        for limit in ("1", "3"):
            self.assertEqual(self.output(src.replace("LIMIT", limit)), "1\n")

    def test_list_growth(self):
        src = """fn main(){list a:u64 capacity 101;assert(reserved(a)==0);
        assert(try_reserve(a,5));assert(reserved(a)==5);
        for i in 0..101{assert(try_push(a,i));}
        assert(!try_push(a,99));assert(!try_reserve(a,102));assert(reserved(a)==101);
        for i in 0..len(a){assert(a[i]==i);}
        drop_last(a);push(a,a[42]);print(a[100]);clear(a);assert(len(a)==0);
        assert(reserved(a)==101);
        list b:bool capacity 8; push(b,true);b[0]=try_push(b,false);
        assert(b[0]&&!b[1]);list c:str capacity 1;push(c,"yes");print(c[0]);}"""
        self.assertEqual(self.output(src), "42\nyes\n")

    def test_compact_list_widths(self):
        values = [0, 255, 256, 65535, 65536, 4294967295, 4294967296, 2**64 - 1]
        statements = []
        for i, value in enumerate(values):
            # All declarations reuse the same name in different scopes.
            statements.append(f"""if true {{
                list a:u64 capacity 1;
                assert(try_reserve(a,1));push(a,0);
                if argc()==0{{a[0]={value};}}
                print(a[0]);print(a[0]+1);
            }}""")
        self.put("fn main(){" + "".join(statements) + "}")
        emitted = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertEqual(re.findall(rb"typedef uint(\d+)_t rj_item_", emitted),
                         [b"8", b"8", b"16", b"16", b"32", b"32", b"64", b"64"])
        self.assertNotIn(b"rj_item_", self.cli("build", self.file, "--emit-c").stdout)
        expected = [n for x in values for n in (x, (x + 1) % (1 << 64))]
        for opts in ([], ["--speed"]):
            result = self.cli("run", self.file, *opts)
            self.assertEqual(list(map(int, result.stdout.split())), expected)
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["list_bytes"], 64)
        self.assertIn(b"E337", self.cli("build", self.file, "--speed", "--emit-c",
                                        "--max-list-bytes", "63", status=1).stderr)

    def test_compact_list_growth_and_fallbacks(self):
        self.put("""fn expand(x:u64)->u64{return x+4294967296;}
            fn main(){
                list samples:u64 capacity 256;
                for i in 0..256{let n=i;assert(try_push(samples,n));}
                assert(!try_push(samples,0));assert(!try_reserve(samples,257));
                for j in 0..len(samples){assert(samples[j]==j);}
                clear(samples);assert(reserved(samples)==256);
                bytes b[4];let count=read_into(b);
                for k in 0..count{let c=b[k];push(samples,c);}
                drop_last(samples);samples[0]=parse_u64(arg(0))%256;
                for q in 0..len(samples){print(samples[q]);}
                list eof:u64 capacity 1;push(eof,read_byte());print(eof[0]);
                list changed:u64 capacity 2;push(changed,1);
                var x=1;x=parse_u64(arg(0));assert(try_push(changed,x));print(changed[1]);
                list mapped:u64 capacity 8;push(mapped,1);push(mapped,2);
                parallel_map(mapped,2,expand);print(mapped[1]);
            }""")
        c = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertEqual(re.findall(rb"typedef uint(\d+)_t rj_item_", c),
                         [b"8", b"16", b"64", b"64"])
        for opts in ([], ["--speed"]):
            result = self.cli("run", self.file, *opts, "--", str(2**64-1), data=bytes([0,5,255,1]))
            self.assertEqual(list(map(int, result.stdout.split())), [255,5,255,256,2**64-1,2**32+2])

    def test_compact_list_traps(self):
        for body, code in [
            ("list x:u64 capacity 1;push(x,1);push(x,2);", "R112"),
            ("list x:u64 capacity 1;push(x,1);x[1]=7%0;", "R101"),
            ("list x:u64 capacity 1;push(x,7%0);", "R102"),
            ("arena p[7];list x:u64 capacity 1 in p;push(x,1);", "R115"),
        ]:
            self.put("fn main(){" + body + "}")
            normal = self.cli("run", self.file, "--json", status=4)
            fast = self.cli("run", self.file, "--speed", "--json", status=4)
            self.assertEqual(json.loads(fast.stderr)["code"], code)
            self.assertEqual((normal.stdout, normal.stderr), (fast.stdout, fast.stderr))

    def test_list_cleanup(self):
        src = """struct Row{n:i64}
        fn get(n:u64)->Row{
            list outer:Row capacity 2;push(outer,Row(-5));
            for i in 0..n{list inner:Row capacity 1;push(inner,outer[0]);
                if i==0{continue;}if i==1&&n==2{break;}
                if i==1{return inner[0];}
            }
            return Row(-2);
        }
        fn main(){list xs:Row capacity 100;
            for i in 0..100{push(xs,get(i));}
            xs[1]=xs[99];print(xs[1].n);print(xs[2].n);print(xs[3].n);}"""
        self.assertEqual(self.output(src), "-5\n-2\n-5\n")
        report = json.loads(self.cli("check", self.file, "--resources").stdout)
        self.assertEqual(report["list_bytes"], 824)
        self.cli("check", self.file, "--max-list-bytes", "824")
        self.assertIn(b"E337", self.cli("check", self.file, "--max-list-bytes", "823", status=1).stderr)

    def test_list_errors(self):
        for body, error in [
            ("list x:u64 capacity 0;", "E204"),
            ("list x:Bad capacity 1;", "E333"),
            ("list x:u64 capacity 18446744073709551615;", "E336"),
            ("list x:u64 capacity 1;push(x,true);", "E304"),
            ("list x:u64 capacity 1;let y=x;", "E305"),
            ("list x:u64 capacity 1;x[0]=false;", "E304"),
            ("buffer a[1];push(a,2);", "E326"),
            ("list x:u64 capacity 1;print(x[0]);", "R101"),
            ("list x:u64 capacity 1;drop_last(x);", "R101"),
            ("list x:u64 capacity 1;push(x,1);push(x,2);", "R112"),
        ]:
            with self.subTest(body=body):
                self.error("fn main(){"+body+"}", error, error.startswith("R"))
        src = "fn main(){list a:u64 capacity 2;push(a,1);for i in 0..len(a){clear(a);print(a[i]);}}"
        self.assertIn(b"R101", self.cli("run", self.put(src), "--speed", status=4).stderr)

    def test_no_list_runtime(self):
        src = "struct U{n:u64}fn unused(){list a:U capacity 2;push(a,U(1));}fn main(){print(1);}"
        c = self.cli("build", self.put(src), "--emit-c").stdout
        for symbol in (b"rj_list", b"realloc", b"free(", b"struct r_U"):
            self.assertNotIn(symbol, c)

    def test_parallel_map(self):
        src = """fn main(){
            list xs:u64 capacity 5000;parallel_map(xs,2,work);
            for i in 0..4099{push(xs,i);}
            parallel_map(xs,parse_u64(arg(0)),work);
            for i in 0..len(xs){assert(xs[i]==work(i));}
            buffer ys[3];ys[1]=100;process(ys);assert(ys[1]==work(100));print(len(xs));
        }
        fn process(xs:buffer){parallel_map(xs,32,work);}
        fn work(x:u64)->u64{var n=x;for i in 0..8{n=(n*n+17)%65537;}
            if n==0{return 1;}return n;}"""
        self.put(src)
        for option in ("--size", "--speed"):
            for workers in ("1", "4"):
                p = self.cli("run", self.file, option, "--", workers)
                self.assertEqual(p.stdout.strip(), b"4099")
        for workers in ("0", "33", "18446744073709551615"):
            self.assertIn(b"R113", self.cli("run", self.file, "--", workers, status=4).stderr)

    def test_parallel_kernel_restrictions(self):
        for signature, error in [
            ("extern fn f(x:u64)->u64;", "E338"),
            ("fn f(x:u64)->bool{return true;}", "E338"),
            ("fn f(x:u64)->u64{print(1);return x;}", "E339"),
            ("fn f(x:u64)->u64{return x/x;}", "E339"),
            ("fn f(x:u64)->u64{return x%0;}", "E339"),
            ("fn f(x:u64)->u64{while true{}return 1;}", "E339"),
            ("fn f(x:u64)->u64{return argc();}", "E339"),
            ("fn f(x:u64)->u64{list a:u64 capacity 2;return x;}", "E339"),
        ]:
            with self.subTest(signature=signature):
                self.error(signature+"fn main(){buffer b[1];parallel_map(b,2,f);}", error)
        self.error("fn main(){list a:bool capacity 1;parallel_map(a,2,f);}", "E326")
        src = """fn f(x:u64)->u64{return x;}fn dead(){buffer b[1];parallel_map(b,2,f);}
            fn main(){}"""
        emitted = self.cli("build", self.put(src), "--emit-c").stdout
        for word in (b"pthread", b"rj_map", b"beginthreadex", b"f_f("):
            self.assertNotIn(word, emitted)

    def test_token_lifetime(self):
        # Exercise block boundaries, long owned strings and comment retention.
        name = "long_function_name_" * 5
        funcs = "".join(f"// note {i}\nfn {name}{i}(v:u64)->u64{{return v+{i};}}\n"
                        for i in range(600))
        src = funcs + f'fn main(){{print({name}0({name}599(3)));print(- // sign\n42);}}'
        self.assertEqual(self.output(src), "602\n-42\n")
        original = self.cli("build", self.file, "--emit-c").stdout
        self.cli("fmt", self.file, "--write")
        self.cli("fmt", self.file, "--check")
        self.assertEqual(self.file.read_bytes().count(b"// note "), 600)
        self.assertEqual(self.cli("run", self.file).stdout.splitlines(), [b"602", b"-42"])
        self.assertIn(name.encode() + b"599", original)
        self.assertNotIn(name.encode() + b"598", original)

    def test_lexing_still_precedes_parsing(self):
        bad = "fn main( {\n" + "// ignored\n" * 2048
        self.assertEqual(self.error(bad + "@", "E100")["line"], 2050)
        self.assertEqual(self.error(bad, "E201")["line"], 1)
        self.error("//x\n" * 250001, "E104")

    def test_media_oracle(self):
        def mix(a, b):
            result = bytearray()
            for i in range(0, len(a), 2):
                value = sum(int.from_bytes(x[i:i+2], "little", signed=True) for x in (a, b))
                result.extend(max(-32768, min(32767, value)).to_bytes(2, "little", signed=True))
            return result
        data = bytes(range(256)) + b"\x00\x80\xff\x7f"
        other = bytes(reversed(range(256))) + b"\xff\xff\x01\x00"
        src = """fn main(){bytes a[260];bytes b[260];bytes orig[260];
            assert(read_into(orig)==260);assert(read_into(b)==260);
            for n in 0..261{
                copy_bytes(a,0,orig,0,260);
                lower_ascii(a,n);write_from(a,260);
                invert_bytes(a,n);write_from(a,260);
                if n%2==0{copy_bytes(a,0,orig,0,260);mix_pcm16(a,b,n);write_from(a,260);
                    mix_pcm16(a,a,n);write_from(a,260);}
            }}"""
        expected = bytearray()
        for n in range(261):
            block = data[:n].lower()
            expected += block + data[n:]
            expected += bytes(x ^ 255 for x in block) + data[n:]
            if n % 2 == 0:
                samples = mix(data[:n], other)
                expected += samples + data[n:]
                expected += mix(samples, samples) + data[n:]
        for opts in ([], ["--speed"]):
            p = self.cli("run", self.put(src), *opts, data=data+other)
            self.assertEqual(p.stdout, expected)

    def test_media_boundaries(self):
        for op, code in [("mix_pcm16(a,b,3)", "R116"), ("mix_pcm16(a,b,6)", "R101"),
                         ("lower_ascii(a,7)", "R101"), ("invert_bytes(a,8)", "R101")]:
            self.error("fn main(){bytes a[6];bytes b[4];"+op+";}", code, True)
        self.error("fn main(){buffer a[1];lower_ascii(a,1);}", "E326")
        c = self.cli("build", self.put("fn main(){bytes a[4];invert_bytes(a,4);}"),
                     "--emit-c", "--speed").stdout
        self.assertIn(b"_mm_xor_si128", c)
        self.assertNotIn(b"rj_mix_pcm16", c)
        self.assertNotIn(b"RJ_SSE2", self.cli("build", self.put("fn main(){}"),
                                             "--emit-c", "--speed").stdout)

    def test_scoped_arena(self):
        src = """struct Row{n:u64,t:str}
            fn fetch()->Row{
                arena pool[40];list flags:bool capacity 1 in pool;push(flags,true);
                for i in 0..1000{
                    list rows:Row capacity 2 in pool;
                    assert(reserved(rows)==2&&try_reserve(rows,2)&&!try_reserve(rows,3));
                    push(rows,Row(i,"row"));push(rows,Row(3,"other"));
                    assert(!try_push(rows,Row(4,"full")));
                    if i<999{continue;}
                    if flags[0]{return rows[0];}
                }fail("unreachable");
            }
            fn main(){arena a[8];
                while true{list p:u64 capacity 1 in a;push(p,10);break;}
                list q:u64 capacity 1 in a;push(q,fetch().n);print(q[0]);}"""
        self.assertEqual(self.output(src), "999\n")
        report = json.loads(self.cli("check", self.file, "--resources", "--max-list-bytes", "48").stdout)
        self.assertEqual(report["list_bytes"], 48)
        c = self.cli("build", self.file, "--emit-c").stdout
        self.assertEqual(c.count(b"malloc("), 2)
        self.assertNotIn(b"realloc", c)
        self.assertNotIn(b"rj_take", self.cli("build", self.put("fn main(){}"), "--emit-c").stdout)

    def test_arena_failure(self):
        for body, code in [
            ("arena a[0];", "E204"), ("arena a[8];print(a);", "E340"),
            ("var a=1;list t:u64 capacity 1 in a;", "E340"),
            ("arena a[8];list t:u64 capacity 1 in a;push(t,1);push(t,2);", "R112"),
            ("arena a[9];list t:bool capacity 1 in a;list z:u64 capacity 1 in a;", "R115"),
            ("arena a[1];list t:u64 capacity 1 in a;", "R115"),
            ("arena a[8];if true{list x:u64 capacity 1 in a;}print(x[0]);", "E302")
        ]:
            self.error("fn main(){"+body+"}", code, code.startswith("R"))

    def test_small_map_scheduling(self):
        src = """fn adjust(x:u64)->u64{return x*17+3;}
            fn workers()->u64{write("!");return parse_u64(arg(0));}
            fn borrowed(data:buffer){parallel_map(data,workers(),adjust);}
            fn main(){
                list empty:u64 capacity 1;parallel_map(empty,workers(),adjust);
                buffer data[4096];data[4095]=18446744073709551615;
                borrowed(data);print(data[4095]);
                arena scratch[8];list xs:u64 capacity 1 in scratch;
                push(xs,2);parallel_map(xs,workers(),adjust);print(xs[0]);
            }"""
        self.put(src)
        for opts in ([], ["--speed"], ["--speed", "--reuse-workers"]):
            p = self.cli("run", self.file, *opts, "--", "4")
            self.assertEqual(p.stdout.splitlines(), [b"!!18446744073709551602", b"!37"])
            c = self.cli("build", self.file, "--emit-c", *opts).stdout
            self.assertEqual(b"rj_map(" in c, "--speed" not in opts)
            if "--speed" in opts:
                for word in (b"pthread", b"rj_shutdown", b"beginthreadex"):
                    self.assertNotIn(word, c)
        for count in ("0", "33", "18446744073709551615"):
            p = self.cli("run", self.file, "--speed", "--", count, status=4)
            self.assertEqual(p.stdout, b"!")
            self.assertIn(b"R113", p.stderr)

    def test_map_dispatch_boundary(self):
        src = """fn adjust(x:u64)->u64{return x*17+3;}
            fn main(){
                list xs:u64 capacity 4100;
                for i in 0..4100{
                    push(xs,i);
                    if len(xs)>=4095{parallel_map(xs,4,adjust);}
                }
                for i in 0..4100{
                    var x=i;
                    var start=i;
                    if i<4094{start=4094;}
                    for k in start..4100{x=x*17+3;}
                    assert(xs[i]==x);
                }
                print(xs[4096]);
            }"""
        self.put(src)
        normal = self.cli("run", self.file).stdout
        for opts in (["--speed"], ["--speed", "--reuse-workers"]):
            self.assertEqual(self.cli("run", self.file, *opts).stdout, normal)
            c = self.cli("build", self.file, "--emit-c", *opts).stdout
            self.assertIn(b"rj_map(", c)
            self.assertIn(b"<= 4096 ? 1u", c)
        for body in ("return x/3;", "return x+x+x+x;", "var y=x;for i in 0..x{y=y+1;}return y;"):
            self.put("fn f(x:u64)->u64{" + body + "}fn main(){buffer b[8];parallel_map(b,4,f);}")
            self.assertIn(b"rj_map(", self.cli("build", self.file, "--speed", "--emit-c").stdout)
            self.put(self.file.read_text().replace("b,4,f", "b,1,f"))
            self.assertNotIn(b"rj_map(", self.cli("build", self.file, "--speed", "--emit-c").stdout)
        self.error("fn main(){buffer b[1];parallel_map(b,2,f);}fn f(x:u64)->u64{return;}", "E311")

    def test_worker_reuse(self):
        # Multiple statements keep both kernels eligible for worker dispatch
        # under --speed even on the short, varying batches in this test.
        src = """fn inc(n:u64)->u64{let next=n+1;return next;}
        fn double(n:u64)->u64{let twice=n*2;return twice;}
        fn main(){
            arena scratch[400];buffer b[19];
            for round in 0..100{
                list a:u64 capacity 50 in scratch;
                for i in 0..round%51{push(a,i);}
                parallel_map(a,1+round%7,inc);
                parallel_map(b,1+round%5,inc);
                parallel_map(a,4,double);
                for i in 0..len(a){assert(a[i]==(i+1)*2);}
            }
            for i in 0..len(b){assert(b[i]==100);}print(b[0]);}"""
        self.put(src)
        for opts in ([], ["--reuse-workers"]):
            self.assertEqual(self.cli("run", self.file, "--speed", *opts).stdout.strip(), b"100")
            c = self.cli("build", self.file, "--emit-c", *opts).stdout
            self.assertEqual(b"rj_shutdown" in c, bool(opts))
        p = self.cli("build", self.put("fn main(){}"), "--emit-c", "--reuse-workers")
        self.assertNotIn(b"rj_threads", p.stdout)
        self.cli("check", self.file, "--reuse-workers", status=2)
        src = "fn f(n:u64)->u64{return n;}fn main(){buffer b[2];parallel_map(b,0,f);}"
        self.assertIn(b"R113", self.cli("run", self.put(src), "--reuse-workers", status=4).stderr)

    def test_examples(self):
        cases = {"arena": "17650", "playlist": "North 180", "hello": "Hello, Ruin!", "agents": "24\n42", "squares": "49",
                 "gcd": "usage: gcd NUMBER NUMBER", "copy": "", "block_copy": "",
                 "temperatures": "-20 C = -4 F\n-10 C = 14 F\n0 C = 32 F\n10 C = 50 F\n20 C = 68 F"}
        for file in EXAMPLES.glob("*.rj"):
            with self.subTest(file=file.name):
                self.cli("fmt", "--check", file)
                self.cli("check", file, cc="missing-compiler")
                p = self.cli("run", file)
                self.assertEqual(p.stdout.decode().replace("\r\n", "\n").strip(), cases[file.stem])

    def test_import_diamond_and_forward_calls(self):
        lib = self.cwd / "lib"
        lib.mkdir()
        (lib / "common.rj").write_text("fn double(x:u64)->u64{return x*2;}")
        (lib / "a.rj").write_text('import "common.rj"; fn a(){print(double(12));}')
        (self.cwd / "b.rj").write_text('import "lib/common.rj"; agent b(n:u64) capacity 1 {print(double(n));}')
        src = 'import "lib/a.rj"; import "b.rj"; fn main(){a();send(b,21);assert(drain(1));}'
        self.assertEqual(self.output(src), "24\n42\n")
        self.cli("fmt", self.file, "--write")
        self.cli("fmt", self.file, "--check")
        self.assertEqual(self.cli("build", self.file, "--emit-c").stdout.count(b"f_double("), 4)

    def test_import_diagnostics(self):
        child = self.cwd / "math lib.rj"
        main = self.put('import "math lib.rj"; fn main() {calc();}')
        for code, text in [
            ("E103", b"//\xff"),
            ("E205", b"fn calc(){print(;)}"),
            ("E302", b"fn calc(){print(bad);}"),
            ("E215", b"fn main(){}"),
            ("E213", b'import "example input.rj";'),
            ("R102", b"fn calc(){\n print(4 / 0);\n}"),
        ]:
            with self.subTest(code=code):
                child.write_bytes(text)
                runtime = code.startswith("R")
                p = self.cli("run" if runtime else "check", main, "--json", status=4 if runtime else 1)
                error = json.loads(p.stderr)
                self.assertEqual((error["code"], Path(error["file"])), (code, child))
                if runtime:
                    self.assertEqual(error["line"], 2)

    def test_import_paths(self):
        self.error('import "missing.rj"; fn main(){}', "E211")
        self.cli("fmt", self.file)  # Syntax only, never load dependencies.
        self.error('import "bad.txt"; fn main(){}', "E210")
        self.error('import "/root.rj"; fn main(){}', "E210")
        project = self.cwd / "project"
        project.mkdir()
        self.put("fn external(){}")
        self.file = project / "app.rj"
        self.error('import "../example input.rj"; fn main(){}', "E212")

    def test_sparse_resource_paths(self):
        src = """extern fn noop();
            fn empty(){}
            fn big(){list xs:u64 capacity 100; bytes b[1];}
            fn wide(){buffer a[64]; list z:bool capacity 2;}
            fn unused(){buffer huge[4096];}
            agent handle(n:u64) capacity 1 {list s:u64 capacity 5;bytes b[2];big();}
            fn main(){list items:u64 capacity 2;bytes tmp[7];empty();noop();
                big();wide();send(handle,0);assert(drain(1));}"""
        result = json.loads(self.cli("check", self.put(src), "--resources").stdout)
        self.assertEqual(result["buffer_bytes"], 7+512)
        self.assertEqual(result["list_bytes"], 16+40+800)
        self.error("fn never(){never();}fn main(){}", "E313")
        for count in (64, 65):
            # Dead chain, last function has no calls or storage.
            chain = "".join(f"fn a{i}(){{a{i+1}();}}" for i in range(count-1))
            source = chain + f"fn a{count-1}(){{}}fn main(){{}}"
            if count == 64:
                self.cli("check", self.put(source))
            else:
                self.error(source, "E314")

    def test_resource_budget(self):
        src = self.put("""fn leaf(){ buffer large[100]; }
            fn sibling(){ buffer small[10]; }
            agent a(n:u64) capacity 3 {buffer local[50];leaf();}
            fn main(){buffer tmp[5];sibling();send(a,1);assert(step());}""")
        report = json.loads(self.cli("check", src, "--resources", "--json").stdout)
        self.assertEqual(report, dict(files=1, declarations=4, reachable=4, agents=1,
                                      message_slots=3, payload_bytes=0, buffer_bytes=155 * 8))
        for command in ["check", "build", "run"]:
            p = self.cli(command, src, "--json", "--max-buffer-bytes", "1239", status=1,
                         cc="compiler-must-not-run")
            self.assertEqual(json.loads(p.stderr)["code"], "E330")
        self.cli("check", src, "--max-buffer-bytes", "1240")
        self.cli("check", src, "--max-buffer-bytes", "-1", status=2)

    def test_dead_declarations(self):
        src = self.put("""fn unused(){buffer scratch[4096];print(read_byte());}
            agent dormant(v:str) capacity 900000 {print(v);}
            fn main(){assert(!step());assert(drain(10));}""")
        report = json.loads(self.cli("check", src, "--resources").stdout)
        self.assertEqual(report["buffer_bytes"], 0)
        self.assertEqual(report["reachable"], 1)
        self.assertEqual(report["message_slots"], 0)
        code = self.cli("build", "--emit-c", src).stdout
        for marker in (b"unused", b"dormant", b"rj_step", b"rj_read", b"fflush"):
            self.assertNotIn(marker, code)
        self.cli("run", src)
        self.error("fn unused(){print(bad);} fn main(){}", "E302")

    def test_speed_profile(self):
        self.put("fn main(){print(21*2);}")
        self.assertEqual(self.cli("run", self.file, "--speed").stdout.strip(), b"42")
        self.cli("build", self.file, "--speed", "--size", status=2)
        self.cli("build", self.file, "--size", "--emit-c", status=2)

    def test_effectful_loop_header(self):
        src = """fn show(n:u64)->bool{write(n);return n<3;}
        fn main(){
            var n=0;
            while show(n) && 9/(4-n)>0 {
                n=n+1;
                if n==2{continue;}
                write(".");
            }
        }"""
        self.assertEqual(self.output(src), "0.12.3")
        generated = self.cli("build", "--emit-c", self.put("fn main(){var x=3;while x>0{x=x-1;}}"))
        self.assertIn(b"while (", generated.stdout)

    def test_fast_decimal(self):
        rng = random.Random(4091)
        nums = [0, 9, 10, 99, 100, 1000, -1, -100, -(2**63), 2**64-1, 2**63-1]
        nums.extend(rng.randrange(-(2**63), 2**64) for _ in range(120))
        src = "fn main(){" + "".join(f'write({n});write(" ");print({n});' for n in nums) + "}"
        actual = self.cli("run", self.put(src), "--speed").stdout.decode().splitlines()
        self.assertEqual(actual, [f"{n} {n}" for n in nums])

    def test_affine_oracle(self):
        rng = random.Random(712)
        mask = (1 << 64) - 1
        src, expected = [], []
        for j in range(48):
            a, b, c, x = [rng.getrandbits(64) for _ in range(4)]
            lower, upper = rng.randrange(120), rng.randrange(900)
            src.append(f"var x{j}={x};")
            equation = f"x{j}=({a}*x{j}+i{j}*{b})-{c};"
            if j % 3 == 0:
                src.append(f"for i{j} in {lower}..{upper}{{{equation}}}")
                steps = range(lower, upper)
            else:
                src.append(f"var i{j}={upper};while i{j}!=0{{")
                dec = f"i{j}=i{j}-1;"
                src.append((dec+equation if j % 3 == 1 else equation+dec) + "}")
                src.append(f"assert(i{j}==0);")
                steps = reversed(range(upper)) if j % 3 == 1 else range(upper, 0, -1)
            for i in steps:
                x = (a*x + b*i - c) & mask
            src.append(f"print(x{j});")
            expected.append(str(x))
        self.put("fn main(){" + "".join(src) + "}")
        emitted = self.cli("build", self.file, "--speed", "--emit-c").stdout
        self.assertEqual(emitted.count(b"= rj_advance("), 48)
        for opts in ([], ["--speed"]):
            self.assertEqual(self.cli("run", self.file, *opts).stdout.decode().splitlines(), expected)

    def test_fast_range_extremes(self):
        src = """fn bound(a:u64)->u64{write("!");return a;}
            fn main(){
                var x=7;
                for i in bound(10)..bound(2){x=x*7+i;} print(x);
                for i in 18446744073709551613..18446744073709551615{x=x*2+i;} print(x);
                var y=0;
                for i in 0..18446744073709551615{y=y+i;} print(y);
            }"""
        lines = self.cli("run", self.put(src), "--speed").stdout.decode().splitlines()
        n = 2**64 - 1
        self.assertEqual(lines, ["!!7", "20", str(n * (n-1) // 2 % (n+1))])

    def test_speed_preserves_effects_and_traps(self):
        for body, code in [("x=x*2+i/0;", "R102"), ("x=x*2+a[i];", "R101"),
                           ("z=z+1i64;", "R110"), ("x=x*2+to_u64(-1);", "R110")]:
            src = ("fn main(){buffer a[1];var x=0;var z=9223372036854775807i64;"
                   "for i in 0..3{" + body + "}}")
            result = self.cli("run", self.put(src), "--speed", "--json", status=4)
            self.assertEqual(json.loads(result.stderr)["code"], code)
        src = """fn main(){var x=1;for i in 0..7{x=x*x+i;write(x);if i==3{break;}}}"""
        self.assertEqual(self.cli("run", self.put(src), "--speed").stdout, b"12639")

    def test_speed_loop_tails(self):
        src = ROOT / "bench" / "compare" / "direct.rj"
        dest = self.cwd / ("speed" + EXT)
        self.cli("build", "--speed", src, "-o", dest)
        for count in (0, 1, 7, 8, 9, 15, 16, 17, 127, 4099):
            total = 1
            for i in reversed(range(count)):
                total = (total * 1664525 + i) % (1 << 64)
            self.assertEqual(int(subprocess.check_output([dest, str(count)], timeout=15)), total)

    def test_bulk_copy(self):
        for size in (0, 1, 16383, 16384, 16385, 65537):
            with self.subTest(length=size):
                data = random.Random(size).randbytes(size)
                p = self.cli("run", EXAMPLES / "block_copy.rj", "--speed", data=data)
                self.assertEqual(p.stdout, data)

    def test_byte_buffers(self):
        body = "fn main(){bytes a[2];a[1]=255;print(a[0]);print(a[1]);print(len(a));}"
        self.assertEqual(self.output(body), "0\n255\n2\n")
        self.error("fn main(){bytes a[1];a[0]=256;}", "R106", True)
        self.error("fn main(){bytes a[1];write_from(a,2);}", "R101", True)
        self.error("fn main(){bytes a[1];print(a[2]);}", "R101", True)
        self.error("fn main(){buffer a[1];write_from(a,1);}", "E326")
        self.error("fn main(){bytes a[1];buffer b[4096];}", "E308")
        src = self.put("fn main(){bytes a[12];buffer b[3];}")
        self.assertEqual(json.loads(self.cli("check", src, "--resources").stdout)["buffer_bytes"], 36)

    def test_signed_math(self):
        src = """fn main(){
            let n: i64 = parse_i64(arg(0));
            print(n); print(-n); print(n / 3i64); print(n % 3i64);
            print(to_i64(3) * n + 4i64 - -2);
            print(to_u64(-n));
            print(parse_i64("-9223372036854775808"));
            print(9223372036854775807i64);
        }"""
        self.assertEqual(self.output(src, "-8"),
                         "-8\n8\n-2\n-2\n-18\n8\n-9223372036854775808\n9223372036854775807\n")
        self.cli("fmt", self.file, "--write")
        self.cli("fmt", self.file, "--check")

    def test_signed_failures(self):
        for expression, code in [
            ("9223372036854775808i64", "E202"), ("-9223372036854775809", "E202"),
            ("1 + -1", "E304"), ("-1 < 0", "E304"), ("to_i64(18446744073709551615)", "R110"),
            ("to_u64(-1)", "R110"), ("9223372036854775807i64 + 1i64", "R110"),
            ("-9223372036854775808 - 1i64", "R110"), ("-9223372036854775808 * -1", "R110"),
            ("-9223372036854775808 / -1", "R110"), ("-9223372036854775808 % -1", "R110"),
            ("-(-9223372036854775808)", "R110"), ("5i64 / 0i64", "R102"),
            ('parse_i64("-9223372036854775809")', "R108"), ('parse_i64("-")', "R108"),
        ]:
            with self.subTest(expression=expression):
                self.error("fn main(){print(" + expression + ");}", code, code.startswith("R"))

    def test_signed_portable_backend(self):
        body = """fn main(){
            let a = parse_i64(arg(0));
            let b = parse_i64(arg(1));
            if arg(2) == "+" {print(a+b);} else {
                if arg(2) == "-" {print(a-b);} else {print(a*b);}
            }
        }"""
        cfile = self.cwd / "portable.c"
        binary = self.cwd / ("portable" + EXT)
        self.cli("build", self.put(body), "--emit-c", "-o", cfile)
        compiler = os.environ.get("CC") or ("gcc" if os.name == "nt" else "cc")
        subprocess.run([compiler, "-std=c11", "-O2", "-DRJ_PORTABLE_MATH", cfile, "-o", binary],
                       check=True, timeout=30)
        low, high = -(1 << 63), (1 << 63) - 1
        for a, b in [(low, -1), (high, 1), (low, 1), (low, low), (-3, -7), (0, low),
                     (-9, high), (high, -2), (5, -7), (0, 0), (high, high), (2, low)]:
            for op, value in [("+", a + b), ("-", a - b), ("*", a * b)]:
                with self.subTest(a=a, b=b, op=op):
                    p = subprocess.run([binary, str(a), str(b), op], capture_output=True, timeout=10)
                    if low <= value <= high:
                        self.assertEqual(p.returncode, 0)
                        self.assertEqual(int(p.stdout), value)
                    else:
                        self.assertEqual(p.returncode, 4)
                        self.assertIn(b"R110", p.stderr)

    def test_ranges(self):
        body = """fn bound(x:u64)->u64{write(x);return x;}
        fn main(){
            for i in bound(0)..bound(5){
                if i==1{continue;}
                if i==4{break;}
                write(i);
            }
            print("");
            var n=3;
            for x in 0..n{n=0;write(x);}
            for x in 5..0{assert(false);}
            for i in -1..2i64{write(i);}
            for i in 18446744073709551614..18446744073709551615{write("!");}
            var z=0;
            while true{z=z+1;if z==2{break;}continue;}
            print(z);
        }"""
        self.assertEqual(self.output(body), "05023\n012-101!2\n")
        self.cli("fmt", self.file, "--write")
        self.cli("fmt", self.file, "--check")
        self.error("fn main(){break;}", "E327")
        self.error("fn main(){continue;}", "E327")
        self.error("fn main(){for i in -2..2 {}}", "E304")
        self.error("fn main(){for i in 0..2 {i=1;}}", "E309")

    def test_binary_stdio(self):
        payload = bytes(range(256)) * 30
        p = self.cli("run", EXAMPLES / "copy.rj", data=payload)
        self.assertEqual(p.stdout, payload)

    def test_precedence_and_wrap(self):
        s = """fn main() {
            print(3 + 4 * (10 - 5) / 2);
            print(10 - 3 - 1);
            print(18446744073709551615 + 1);
            print(0 - 1);
            print(true || false && false);
            print(9 % 4 == 1 && !false);
        }"""
        self.assertEqual(self.output(s), "13\n6\n0\n18446744073709551615\ntrue\ntrue\n")

    def test_order_and_short_circuit(self):
        s = """fn main() {
            print(add(show(1), show(2)));
            assert(true || 4 / 0 == 0);
            assert(!(false && 1 % 0 == 0));
        }
        fn show(n:u64) -> u64 { write(n); return n; }
        fn add(a:u64, b:u64) -> u64 { return a+b; }"""
        self.assertEqual(self.output(s), "123\n")

    def test_branches_loops_buffers(self):
        s = """fn test(b:bool) -> str { if b {return "ok";} else {return "no";} }
        fn main() {
            buffer a[3]; var i = 0;
            while i < len(a) { a[i] = a[i] + i; i = i+1; }
            print(test(a[2] == 2)); print(test(false));
        }"""
        self.assertEqual(self.output(s), "ok\nno\n")

    def test_strings(self):
        s = r'''fn main() {
            print("żółw\t??/\n\"\\"); print(len("é"));
            assert("a" != "b"); assert("a" == arg(0));
        }'''
        self.assertEqual(self.output(s, "a"), 'żółw\t??/\n"\\\n2\n')

    def test_emitted_string_bytes(self):
        # Include every nonzero ASCII value, UTF-8 boundaries, trigraphs
        # and digits immediately after bytes escaped in the generated C.
        text = "".join(map(chr, range(1, 128))) + "??/7\\123\"0ż9日本語🎧"
        text += "".join(map(chr, [128, 2047, 2048, 0xd7ff, 0xe000, 65535, 65536, 0x10ffff]))
        literal = text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\r", "\\r")
        self.put('fn main(){bytes a[512];let n=put_str(a,0,"' + literal + '");write_from(a,n);}')
        raw = text.encode("utf-8")
        escaped = "".join(chr(c) if 32 <= c <= 126 and c not in b'?"\\' else f"\\{c:03o}" for c in raw)
        c = self.cli("build", self.file, "--emit-c").stdout
        self.assertIn(('"' + escaped + '"').encode("ascii"), c)
        for opts in ([], ["--speed"]):
            self.assertEqual(self.cli("run", self.file, *opts).stdout, raw)

    def test_argument_boundaries(self):
        s = """fn main() {
            print(argc()); print(arg(0)); print(arg(1)); print(arg(2)); print(arg(3));
            assert(arg(18446744073709551615) == "");
        }"""
        self.assertEqual(self.output(s, 'a b"c\\', "", "--json"), '3\na b"c\\\n\n--json\n\n')

    def test_location(self):
        e = self.error("fn main() {\n    print(@);\n}", "E100")
        self.assertEqual((e["line"], e["column"]), (2, 11))
        e = self.cli("check", self.file, status=1)
        self.assertIn(b":2:11: error[E100]", e.stderr)

    def test_symbol_and_escape_boundaries(self):
        for invalid in ("&", "|", "&&&", "|||", "#", "@", "~", "?", "^", "`"):
            with self.subTest(invalid=invalid):
                self.error("fn main(){let result=true" + invalid + "false;}", "E100")
        for invalid in ("q", "0", "b", "u", "x", "?"):
            with self.subTest(escape=invalid):
                self.error('fn main(){write("\\' + invalid + '");}', "E102")
        self.assertEqual(self.output("""fn f(n:u64)->bool{
            return n<=1||n>=4&&n!=6&&n==5;
        }fn main(){for i in 0..7{write(f(i));}}"""), "truetruefalsefalsefalsetruefalse")

    def test_lex_and_parse_errors(self):
        for s, code in [
            ('fn main(){ print("bad); }', "E101"),
            (r'fn main(){print("\x");}', "E102"),
            (b"fn main(){}//\xff", "E103"), (b"//\0", "E103"),
            ("fn main( ", "E201"), ("fn main(){", "E200"),
            ("fn main(){let x=2}", "E200"), ("fn main(){let x=;}", "E205"),
            ("fn main(){print(18446744073709551616);}", "E202"),
            ("fn main(){print(" + "!" * 80 + "true);}", "E206"),
            ("fn main(){buffer x[0];}", "E204"), ("agent x() capacity 1 {}", "E209"),
        ]:
            with self.subTest(source=s):
                self.error(s, code)

    def test_semantics(self):
        for s, code in [
            ("", "E317"), ("fn main(n:u64) {}", "E317"),
            ("fn main(){ let x=1; x=2; }", "E309"),
            ("fn main(){ let n: bool=1; }", "E304"),
            ("fn main(){ let a=1; let a=2; }", "E301"),
            ("fn main(){ if true {let z=2;} print(z); }", "E302"),
            ("fn main(){ if 4 {} }", "E304"),
            ("fn main(){ print(true + 1); }", "E304"),
            ("fn main(){ print(print(1)); }", "E306"),
            ("fn main(){ print(); }", "E320"),
            ("fn a()->u64 { if true {return 1;} } fn main(){}", "E312"),
            ("fn main(){ a(); } fn a(){ b(); } fn b(){ a(); }", "E313"),
            ("fn main(){ return; print(0); }", "E307"),
            ("fn main(){buffer x[4000];buffer y[97];}", "E308"),
            ("fn main(){ buffer a[1]; print(a); }", "E305"),
            ("fn main(){buffer a[1]; a[false]=0;}", "E304"),
            ("fn main(){ absent(); }", "E321"),
            ("fn main(){ main(); }", "E322"),
            ("fn main(){ parse_u64(\"1\"); }", "E310"),
        ]:
            with self.subTest(source=s):
                self.error(s, code)

    def test_traps(self):
        for s, code in [
            ("buffer a[2];print(a[2]);", "R101"), ("buffer a[2];a[3]=0;", "R101"),
            ("print(8/0);", "R102"), ("print(8%0);", "R102"),
            ("assert(false);", "R105"), ("write_byte(256);", "R106"),
            ('print(parse_u64("18446744073709551616"));', "R108"),
            ('print(parse_u64(""));', "R108"), ('print(parse_u64("-1"));', "R108"),
        ]:
            with self.subTest(source=s):
                self.error("fn main(){" + s + "}", code, runtime=True)

    def test_two_agents_rotate_and_wrap(self):
        s = """agent a(n:u64) capacity 2 { print(n); }
        agent b(s:str) capacity 2 { print(s); }
        fn main(){
            send(a,1); send(a,2); send(b,"b"); send(b,"c");
            assert(!try_send(a,3)); assert(step()); assert(try_send(a,3));
            assert(pending(a)==2); assert(!drain(2)); assert(drain(2));
            assert(!step()); assert(drain(0));
        }"""
        self.assertEqual(self.output(s), "1\nb\n2\nc\n3\n")

    def test_budget_and_discard(self):
        s = """agent tick(b:bool) capacity 1 {
            state n = 0; n=n+1; print(n); send(tick,!b);
        }
        agent out(n:u64) capacity 1 {print(n);}
        fn main(){
            send(tick,true); assert(!drain(0)); assert(!drain(3));
            send(out,42); discard(tick); discard(tick); assert(drain(1));
            send(tick,false); assert(step()); discard(tick);
        }"""
        self.assertEqual(self.output(s), "1\n2\n3\n42\n4\n")

    def test_compact_mailboxes(self):
        for expression, width in [("255", 1), ("256", 2), ("65536", 4), ("4294967296", 8),
                                  ("argc() % 256", 1), ("read_byte()", 2), ("argc()", 8),
                                  ("0 - 1", 8), ("chunk[0]", 1)]:
            with self.subTest(expression=expression):
                self.put("agent a(n:u64) capacity 5 {print(n);} fn main(){bytes chunk[1];"
                         "send(a," + expression + ");assert(drain(1));}")
                r = json.loads(self.cli("check", self.file, "--resources").stdout)
                self.assertEqual(r["payload_bytes"], 5 * width)
        src = """agent a(n:u64) capacity 2 {print(n); if n==1 {send(a,65537);}}
            fn main(){send(a,1); assert(try_send(a,2));assert(drain(4));}"""
        self.assertEqual(self.output(src), "1\n2\n65537\n")
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["payload_bytes"], 8)
        self.assertEqual(self.output("""agent a(n:str) capacity 3 {print(len(n));}
            fn main(){send(a,"abc");assert(drain(1));}"""), "3\n")

    def test_mailbox_follows_immutable_bounds(self):
        for end, width in ((256, 1), (257, 2), (65536, 2), (65537, 4),
                           (4294967296, 4), (4294967297, 8), (2**64 - 1, 8)):
            with self.subTest(end=end):
                self.put(f"""agent sink(n:u64) capacity 2{{print(n);}}
                    fn main(){{
                        let stop={end};
                        for i in {end-1}..stop{{
                            let j=i;let k=j;assert(try_send(sink,k));
                        }}
                        assert(drain(2));
                    }}""")
                report = json.loads(self.cli("check", self.file, "--resources").stdout)
                self.assertEqual(report["payload_bytes"], 2 * width)
                for opts in ([], ["--speed"]):
                    result = self.cli("run", self.file, *opts)
                    self.assertEqual(result.stdout.strip(), str(end-1).encode())

    def test_mailbox_byte_aliases_and_lengths(self):
        src = """agent value(x:u64) capacity 3{print(x);}
            agent size(n:u64) capacity 2{print(n);}
            fn main(){
                bytes page[256];
                let end=read_into(page);
                let last=page[255];page[255]=0;
                let sample=last;send(value,sample);
                for i in 255..end{send(value,i);}
                list xs:u64 capacity 255;let n=len(xs);send(value,n);
                let eof=read_byte();send(size,eof);send(size,len(page));
                assert(drain(5));
            }"""
        self.put(src)
        report = json.loads(self.cli("check", self.file, "--resources").stdout)
        self.assertEqual(report["payload_bytes"], 3 + 2*2)
        for opts in ([], ["--speed"]):
            result = self.cli("run", self.file, *opts, data=bytes(range(256)))
            self.assertEqual(result.stdout.splitlines(), [b"255", b"256", b"255", b"256", b"0"])

    def test_mailbox_keeps_unproven_values_wide(self):
        src = """agent a(n:u64) capacity 2{print(n);}
            fn main(){let small=17%256;send(a,small);BODY assert(drain(2));}"""
        cases = [
            ("var x=2;x=0-1;let y=x;assert(try_send(a,y));", 2**64-1),
            ("let x=0;let y=x-1;send(a,y);", 2**64-1),
            ("let n=parse_u64(arg(0));for i in 4294967296..n{send(a,i);}", 2**32),
            ("buffer values[1];values[0]=4294967296;let x=values[0];send(a,x);", 2**32),
            ("let x=4294967296;assert(try_send(a,x));", 2**32),
        ]
        for body, expected in cases:
            with self.subTest(body=body):
                self.put(src.replace("BODY", body))
                report = json.loads(self.cli("check", self.file, "--resources").stdout)
                self.assertEqual(report["payload_bytes"], 16)
                for opts in ([], ["--speed"]):
                    p = self.cli("run", self.file, *opts, "--", "4294967297")
                    self.assertEqual(p.stdout.splitlines(), [b"17", str(expected).encode()])
        self.put("""agent a(n:u64)capacity 1{
            print(n);if n==1{let high=4294967296;send(a,high);}
        }fn main(){let low=1;send(a,low);assert(drain(2));}""")
        self.assertEqual(self.cli("run", self.file).stdout.splitlines(), [b"1", b"4294967296"])
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["payload_bytes"], 8)

    def test_batch_drain(self):
        s = """agent tick(n:u64) capacity 5 {write(n);}
            fn main(){
                for i in 0..5 {send(tick,i%256);}
                assert(!drain(0)); assert(!drain(3)); assert(pending(tick)==2);
                send(tick,5);send(tick,6);send(tick,7);assert(!try_send(tick,8));
                assert(step()); assert(!drain(3)); assert(pending(tick)==1);
                send(tick,8);assert(drain(18446744073709551615));assert(!step());
                send(tick,9);discard(tick);send(tick,10);assert(drain(1));
            }"""
        self.assertEqual(self.output(s), "01234567810")

    def test_signal_mailbox(self):
        s = """fn make()->u64{write("!");return 11;}
            agent tick(unused:u64) capacity 2 {state n=0;n=n+1;write(n);}
            fn main(){send(tick,make());send(tick,22);assert(!try_send(tick,make()));
                assert(!drain(1));assert(step());send(tick,0);discard(tick);assert(!step());}"""
        self.assertEqual(self.output(s), "!!12")
        self.assertEqual(json.loads(self.cli("check", self.file, "--resources").stdout)["payload_bytes"], 0)
        self.assertNotIn(b"data[", self.cli("build", self.file, "--emit-c").stdout)

    def test_whole_batches_and_dynamic_limit(self):
        src = """agent out(n:u64) capacity 3 {write(n);}
            fn main(){send(out,1); send(out,2); discard(out);send(out,3);
                assert(drain(4));send(out,4);send(out,5);send(out,6);
                assert(!try_send(out,7));assert(drain(3));assert(drain(3));}"""
        self.assertEqual(self.output(src), "3456")
        self.assertNotIn(b".first", self.cli("build", self.file, "--emit-c").stdout)
        dynamic = src.replace("assert(drain(3));assert(drain(3));",
                              "assert(!drain(parse_u64(arg(0))));print(pending(out));assert(drain(3));")
        self.assertEqual(self.output(dynamic, "1"), "342\n56")
        self.assertIn(b".first", self.cli("build", self.file, "--emit-c").stdout)
        limited = src.replace("assert(drain(3));assert(drain(3));",
                              "assert(!drain(2));print(pending(out));assert(drain(3));")
        self.assertEqual(self.output(limited), "3451\n6")

    def test_single_agent(self):
        s = """agent down(n:u64) capacity 1 { write(n); if n>1 {send(down,n-1);} }
        fn main(){ send(down,4); assert(drain(4)); send(down,9); discard(down); }"""
        self.assertEqual(self.output(s), "4321")

    def test_random_mailbox_oracle(self):
        rng = random.Random(12)
        ready, output, commands = [], [], []
        queues = {i: [] for i in range(4)}
        for x in range(300):
            i = rng.randrange(4)
            if rng.randrange(3) and len(queues[i]) < 3:
                commands.append(f"send(a{i},{x});")
                if not queues[i]:
                    ready.append(i)
                queues[i].append(x)
            elif rng.randrange(5) == 0:
                commands.append(f"discard(a{i});")
                queues[i].clear()
                if i in ready:
                    ready.remove(i)
            elif ready:
                commands.append("assert(step());")
                j = ready.pop(0)
                output.append(str(queues[j].pop(0)))
                if queues[j]:
                    ready.append(j)
        decl = "".join(f"agent a{i}(n:u64) capacity 3 {{print(n);}}" for i in queues)
        cleanup = "".join(f"discard(a{i});" for i in queues)
        self.assertEqual(self.output(decl + "fn main(){" + "".join(commands) + cleanup + "}").splitlines(), output)

    def test_agent_errors(self):
        decl = "agent a(n:u64) capacity 1 { state z=0; }"
        for s, code in [
            ("send(a,true);", "E304"), ("send(z,1);", "E325"),
            ("print(z);", "E302"), ("a(1);", "E322"),
            ("send(a,1); return;", "R103"), ("send(a,1);send(a,2);", "R107")
        ]:
            with self.subTest(source=s):
                self.error(decl + "fn main(){" + s + "}", code, code.startswith("R"))
        self.error("agent a(n:u64) capacity 1 {assert(step());} fn main(){}", "E323")
        self.error("agent a(n:u64) capacity 1 {state z=n;} fn main(){}", "E303")
        self.error("agent a(n:u64) capacity 1048577 {} fn main(){}", "E316")

    def test_formatter(self):
        src = self.put('// comment\nfn main(){let n=2; // side\nif n>1{print("a  b");}else{print(n);}}')
        self.cli("fmt", src, "--check", status=1)
        expected = self.cli("fmt", src).stdout.replace(b"\r\n", b"\n")
        self.assertIn(b'    let n = 2; // side\n', expected)
        self.assertIn(b'} else {', expected)
        self.cli("fmt", src, "--write")
        self.assertEqual(src.read_bytes(), expected)
        self.cli("fmt", src, "--check")
        self.assertEqual(self.cli("run", src).stdout.strip(), b"a  b")
        bad = self.put("fn main(")
        self.cli("fmt", "--write", bad, status=1)
        self.assertEqual(bad.read_bytes(), b"fn main(")

    def test_cli_errors(self):
        self.assertIn(b"0.5.1", self.cli("--version").stdout)
        self.assertIn(b"build", self.cli("--help").stdout)
        for args in [("build",), ("fmt", "x.rj", "--check", "--write"), ("check", "x.c"),
                     ("run", "-o", "x"), ("unknown",), ("build", "x.rj", "-o")]:
            p = self.cli(*args, "--json", status=2)
            self.assertEqual(json.loads(p.stderr)["code"], "E001")
        self.cli("check", "missing.rj", status=3)
        p = self.cli("build", self.put("fn main(){}"), "--json", status=3, cc="no-such-compiler")
        self.assertEqual(json.loads(p.stderr)["code"], "E003")

    def test_build_and_protection(self):
        self.put("fn main(){print(42);}")
        binpath = self.cwd / ("output file" + EXT)
        binpath.write_bytes(b"previous")
        self.cli("build", self.file, "-o", binpath, status=2)
        self.cli("build", self.file, "-o", binpath, "--force", cc="missing-cc", status=3)
        self.assertEqual(binpath.read_bytes(), b"previous")
        self.cli("build", self.file, "-o", binpath, "--size", "--force")
        self.assertEqual(subprocess.check_output([binpath]).strip(), b"42")
        self.cli("build", self.file, "--emit-c", "--force", "-o", self.file, status=2)
        self.cli("build", self.file)
        self.assertTrue((self.cwd / (self.file.stem + EXT)).is_file())

    def test_opt_in_runtime(self):
        for source in ["fn main(){}", "fn main(){print(42);}"]:
            p = self.cli("build", "--emit-c", self.put(source), cc="missing-cc")
            for marker in (b"rj_step", b"rj_schedule", b"rj_drain", b"rj_read", b"rj_parse", b"rj_argv"):
                self.assertNotIn(marker, p.stdout)
        self.assertIn(b"rj_schedule", self.cli("build", "--emit-c", EXAMPLES / "agents.rj").stdout)


if __name__ == "__main__":
    unittest.main()
