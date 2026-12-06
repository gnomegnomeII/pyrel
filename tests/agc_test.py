import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AGC = os.path.join(ROOT, "tools", "agc.py")
SOURCE = """kernel vec_add(a, b, out, n):
    i = thread_id()
    if i < n:
        out[i] = a[i] + b[i]
    end
"""


def emit(target):
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "kernel.pyl")
        with open(path, "w", encoding="utf-8") as f:
            f.write(SOURCE)
        result = subprocess.run(
            [sys.executable, AGC, "emit", path, "--target", target],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, check=True,
        )
        return result.stdout


class AgcTest(unittest.TestCase):
    def test_cuda(self):
        text = emit("cuda")
        self.assertIn("__global__ void vec_add", text)
        self.assertIn("blockIdx.x * blockDim.x + threadIdx.x", text)
        self.assertIn("vec_add<<<blocks, threads>>>", text)

    def test_metal(self):
        text = emit("metal")
        self.assertIn("#include <metal_stdlib>", text)
        self.assertIn("[[thread_position_in_grid]]", text)
        self.assertIn("kernel void vec_add", text)


if __name__ == "__main__":
    unittest.main()
