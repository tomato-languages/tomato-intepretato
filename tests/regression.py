"""CLI tests for the interpreter, saved SM programs and x86-64 output."""

import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest


BINARY, CXX = sys.argv[1:3]
del sys.argv[1:3]
EXAMPLES = Path(__file__).resolve().parents[1] / "examples"


class Regression(unittest.TestCase):
    def cli(self, source, *args, status=0):
        result = subprocess.run([BINARY, *args], input=source, text=True,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, status, result.stderr)
        return result.stderr if status else result.stdout

    def round_trip(self, source, expected):
        flags = ["-s"] if isinstance(source, str) else []
        if not flags:
            source = json.dumps(source)
        self.assertEqual(self.cli(source, "-k", *flags), expected)
        program = self.cli(source, "-c", *flags)
        self.assertEqual(self.cli(program, "-x"), expected)
        return program

    def test_constructor_fields(self):
        for tag in ("nil", "Pair"):
            with self.subTest(tag=tag):
                self.round_trip({"switch": {
                    "expr": {"sexp": {"tag": tag, "args": [{"const": 7}]}},
                    "branches": [{
                        "pattern": {"sexp": {"tag": tag, "args": [{"bind": "x"}]}},
                        "body": {"write": {"var": "x"}}
                    }]
                }}, "7\n")

    def test_binding_names(self):
        for name in ("first name", '"quoted"', "a\\b\tword\nWRITE"):
            with self.subTest(name=name):
                self.round_trip({"switch": {
                    "expr": {"const": 7},
                    "branches": [{"pattern": {"bind": name}, "body": {"write": {"var": name}}}]
                }}, "7\n")

    def test_function_and_variable_names(self):
        call = {"call": {"name": "add one", "args": [{"const": 8}]}}
        self.round_trip({"scope": {
            "decls": [{"fun": {"name": "add one", "params": ["arg 1"], "body": {
                "body": {"return": {"binop": "+", "left": {"var": "arg 1"}, "right": {"const": 1}}}
            }}}],
            "body": [call, {"assn": {"dst": "the result", "src": call}}, {"write": {"var": "the result"}}]
        }}, "9\n")

    def test_nested_rejection_and_scopes(self):
        program = self.round_trip("""{
            var x = 30;
            switch(Pair([1, 2], {3, 4})) {
                case Pair([x, _], {_, #string}) -> write(0);
              | case Pair([_, x], {y, _}) -> { var z = x + y; write(z); }
            }
            write(x);
        }""", "5\n30\n")
        # A failed subpattern must not leave temporaries above the caller's stack.
        self.assertEqual(self.cli("CONST 91\n" + program + "WRITE\n", "-x"), "5\n30\n91\n")

    def test_switch_example(self):
        self.round_trip((EXAMPLES / "switch.is").read_text(), "5\n7\n0\n")

    def test_legacy_sm(self):
        self.assertEqual(self.cli('CONST 5\nSEXP "Pair", 1\nCONST 0\nELEM\nWRITE\n', "-x"), "5\n")

    def test_invalid_names(self):
        for line in ('LD "missing', 'CALL "name"1', 'ST "x" y', 'DECLARE'):
            with self.subTest(line=line):
                self.assertIn("Invalid stack machine instruction", self.cli(line, "-x", status=1))

    def test_guarded_binding(self):
        self.round_trip("""{
            switch({1, 2}) {
                case xs @ {#int, #string} -> write(0);
              | case xs @ {#int, #int} -> write(xs);
            }
        }""", "{1, 2}\n")
        error = self.cli("{ switch([1, 2]) { case [a, a] -> skip; } }", "-s", "-c", status=1)
        self.assertIn("Duplicate pattern binding", error)

    def test_return_and_assignment(self):
        self.round_trip("""{
            fun f(a, i) { return 1 : a[i[0]]: a[i[0]] += 1; };
            write(f([{2}], [0]));
        }""", "{1, 2}\n")
        self.round_trip("""{
            fun tail() { return {2}; };
            fun f() { return (1 : tail()): };
            fun g(a) { return 3: a[0][0] = 4; };
            write(f()); write(g([[0]]));
        }""", "{1, 2}\n3\n")
        for tail in ("f()", "{2}"):
            error = self.cli("{ fun f() { return 1 : " + tail + ": }; skip; }", "-s", "-c", status=1)
            self.assertIn("Ambiguous", error)

    def test_assembly_errors(self):
        for program, message in (("ST x", "stack is empty"), ("CONST 1\nBINOP +", "two operands"),
                                 ("LD x\nCONST 1\nST x", "not defined"), ("JMP L", "does not support"),
                                 ("LABEL L", "does not support"), ("CONST 2\nCONST 1\nBINOP /", "does not support"),
                                 ("CONST 1\nDECLARE x\nCONST 2\nDECLARE x", "already declared")):
            with self.subTest(program=program):
                self.assertIn(message, self.cli(program, "-a", status=1))
        self.assertIn("not defined", self.cli("", "-a", "--asm-result=z", status=1))
        self.cli("", "-x", "--asm-result=z", status=2)

    def test_assembly_output(self):
        program = self.cli((EXAMPLES / "arithmetic.is").read_text(), "-s", "-c")
        self.assertIn("xor eax, eax", self.cli(program, "-a"))
        self.assertNotIn("xor eax, eax", self.cli(program, "-a", "--asm-result=z"))

    def test_native_assembly(self):
        flags = []
        if platform.system() == "Darwin":
            if subprocess.run(["arch", "-x86_64", "/usr/bin/true"]).returncode:
                self.skipTest("x86-64 execution unavailable")
            flags = ["-arch", "x86_64"]
        elif platform.system() != "Linux" or platform.machine() != "x86_64":
            self.skipTest("requires Linux x86-64 or macOS with x86-64 support")
        program = self.cli((EXAMPLES / "arithmetic.is").read_text(), "-s", "-c")
        wide = "CONST 3\nCONST 4294967299\nBINOP -\nST result\n"
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            for source, args, expected in ((program, [], 0), (program, ["--asm-result=z"], 42),
                                           (program, ["--asm-result=x"], 3), (wide, ["-r", "result"], -4294967296)):
                with self.subTest(args=args):
                    assembly = self.cli(source, "-a", *args)
                    (directory / "program.s").write_text(assembly)
                    result_type = "long long" if args else "int"
                    (directory / "main.cpp").write_text(
                        f'extern "C" {result_type} tomato_main() asm("tomato_main");\n'
                        f'int main() {{ return tomato_main() == {expected} ? 0 : 1; }}\n')
                    subprocess.run([CXX, *flags, "main.cpp", "program.s", "-o", "check"],
                                   cwd=directory, check=True, timeout=30)
                    subprocess.run(["./check"], cwd=directory, check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
