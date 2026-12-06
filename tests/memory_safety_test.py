import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PYREL = os.path.join(ROOT, "build", "pyrel.exe")

REFUSALS = {
    "cycle_print": ("l = []\nl.append(l)\nprint(l)\n", "value nesting too deep"),
    "empty_sep": ('print(split("abc", ""))\n', "separator must not be empty"),
    "format_index": ('print(format("{2147483648}", 1))\n', "index out of range"),
    "deep_json": ('print(json_parse("' + "[" * 80 + "0" + "]" * 80 + '"))\n', "nesting too deep"),
    "long_regex": ('print(regex_match("' + "a" * 300 + '", "x"))\n', "pattern too long"),
    "huge_repeat": ("print(len([1] * 1152921504606846975))\n", "repetition is too large"),
}


def run(source):
    with tempfile.NamedTemporaryFile("w", suffix=".pyl", delete=False, encoding="utf-8") as f:
        f.write(source)
        path = f.name
    try:
        return subprocess.run([PYREL, "run", path, "--backend=interp"],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    finally:
        os.unlink(path)


class MemorySafetyTest(unittest.TestCase):
    def test_empty_dict_delete_is_safe(self):
        result = run('d = {}\ndelete(d, "x")\nprint("ok")\n')
        self.assertEqual(result.returncode, 0)
        self.assertEqual(result.stdout.strip(), "ok")

    def test_hostile_inputs_refuse_without_crashing(self):
        for name, (source, expected) in REFUSALS.items():
            with self.subTest(case=name):
                result = run(source)
                self.assertGreaterEqual(result.returncode, 0, "host crash in %s" % name)
                self.assertNotEqual(result.returncode, 0, "input was not refused: %s" % name)
                self.assertIn(expected, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
