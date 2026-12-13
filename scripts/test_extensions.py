"""多文件项目、跨过程值域和边界检查的端到端测试。"""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TTC = ROOT / "build" / "ttc"


class Extensions(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def write(self, name, src):
        path = self.root / name
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_text(src, encoding="utf-8")
        return path

    def check(self, source, *flags, status=0):
        entry = self.write("entry.tt", source)
        p = subprocess.run([TTC, *(flags or ["-ast"]), entry], cwd=ROOT,
                           capture_output=True, text=True, timeout=10)
        self.assertEqual(p.returncode, status, p.stderr + p.stdout)
        return p

    def test_diamond(self):
        self.write("shared.tt", "pub const int N = 3;")
        self.write("a/a.tt", 'from "../shared.tt" import N; pub int f(){return N;}')
        self.write("b.tt", 'import "./shared.tt" as c; pub int f(){return c::N + 1;}')
        src = ('import "a/a.tt" as a; import "b.tt" as b; '
               'void main(){print(a::f(), b::f());}')
        self.assertEqual(len(self.check(src, "-deps").stdout.splitlines()), 4)
        py = self.check(src, "-py", "-opt").stdout
        compile(py, "entry.py", "exec")
        self.assertEqual(py.count("def "), 3)

    def test_visibility(self):
        self.write("lib.tt", "int helper(){return 1;}")
        for src, reason in [
            ('from "lib.tt" import helper;', "私有"),
            ('import "lib.tt" as m; void main(){m::helper();}', "私有"),
            ('from "lib.tt" import missing;', "没有定义"),
            ('import "missing.tt" as m;', "无法打开"),
            ('import "lib.tt" as m; void main(){helper();}', "helper"),
            ('void main(){bad::helper();}', "未知模块"),
            ('import "lib.tt" as m; int m(){return 1;}', "冲突"),
        ]:
            with self.subTest(src=src):
                self.assertIn(reason, self.check(src, status=1).stderr)

    def test_cycle(self):
        self.write("a.tt", 'import "b.tt" as b;')
        self.write("b.tt", 'import "./a.tt" as a;')
        err = self.check('import "a.tt" as a;', status=1).stderr
        self.assertRegex(err, r"b.tt:1:1: error: 循环模块依赖: .*a.tt -> .*b.tt -> .*a.tt")

    def test_entry(self):
        self.check("pub int f(){return 1;}", "-py")
        self.check("int f(){return 1;}", "-py", "-require-main", status=1)
        self.write("lib.tt", "void main(){}")
        self.assertIn("lib.tt:1:", self.check('import "lib.tt" as m;', status=1).stderr)

    def test_diagnostic_files(self):
        for src in ["\n$", "\nvoid f(){print(missing);}", "\nvoid f(){print(zeros([0]));}"]:
            self.write("bad.tt", src)
            err = self.check('import "bad.tt" as m;', status=1).stderr
            self.assertIn("bad.tt:2:", err)
            self.assertIn(src.strip(), err)

    def test_labels(self):
        src = "void main(){print(cross_entropy(zeros([32,8]),test_labels(0,32)));}"
        warning = self.check(src).stderr
        self.assertIn("[0, 9]", warning)
        self.assertIn("[0, 7]", warning)
        self.check(src, "-Werror", "-ast", status=1)
        self.assertFalse(self.check(src, "-dynamic", "-ast").stderr)
        self.assertFalse(self.check(src.replace("32,8", "32,10")).stderr)

    def test_index_pipeline(self):
        src = """void main(){
            Index ids=argmax(randn([32,100]),-1);
            Index subset=slice(reshape(ids,[4,8]),0,0,2);
            Tensor out=embedding(zeros([50,64]),subset);
        }"""
        result = self.check(src, "-range")
        self.assertIn("[0, 99]", result.stderr)
        self.assertIn("SAFE=1 MAY_FAIL=1 UNSAFE=0", result.stdout)
        self.assertIn("F.embedding", self.check(src, "-py", "-opt").stdout)

    def test_guards(self):
        for guard in ["if(N>=16)", "if(size(x,0)<16) return;"]:
            src = "void f(Tensor[N,D] x){" + guard + " print(slice(x,0,0,16));}"
            self.assertIn("SAFE=1", self.check(src, "-analyze", "-Werror").stdout)
        self.assertIn("warning", self.check("void f(Tensor[N,D] x){print(slice(x,0,0,16));}").stderr)

    def test_bad_slice(self):
        for bounds in ["-1,2", "0,5", "2,2", "3,2"]:
            p = self.check("void main(){print(slice(ones([4]),0,"+bounds+"));}",
                           "-analyze", status=1)
            self.assertIn("UNSAFE=1", p.stdout)

    def test_loop(self):
        src = """void f(Tensor[N,D] x){
            int i=0;
            while(i<N){ print(slice(x,0,i,i+1)); i=i+1; }
        }"""
        self.assertIn("[0, N - 1]", self.check(src, "-range", "-Werror").stdout)
        self.assertIn("N + 1", self.check(src.replace("i<N", "i<=N")).stderr)

    def test_return_and_calls(self):
        self.write("ops.tt", """pub Index[B] predict(Tensor[B,C] x){return argmax(x,1);}
pub Tensor[B,D] lookup(Tensor[V,D] w, Index[B] ids){return embedding(w,ids);}""")
        self.write("wrap.tt", """from "ops.tt" import lookup;
pub Tensor[B,D] run(Tensor[V,D] w, Index[B] ids){return lookup(w,ids);}""")
        src = """import "ops.tt" as o;
from "wrap.tt" import run;
void main(){
  Index ids=o::predict(ones([4,10]));
  print(run(ones([10,2]), ids));
  print(run(ones([5,2]), ids));
}"""
        p = self.check(src, "-analyze")
        self.assertIn("SAFE=1 MAY_FAIL=1 UNSAFE=0", p.stdout)
        for expected in ["entry.tt:6:", "wrap.tt:2:", "ops.tt:2:", "[0, 9]", "[0, 4]"]:
            self.assertIn(expected, p.stderr)
        self.assertNotIn("entry.tt:5:", p.stderr)

    def test_scalar_call(self):
        src = """void take(Tensor[N] x,int i){print(slice(x,0,i,i+1));}
void main(){take(zeros([4]),4);}"""
        self.check(src, status=1)
        self.check(src.replace("]),4", "]),3"), "-ast", "-Werror")


if __name__ == "__main__":
    unittest.main()
