# AGC: generated C for GPUs

`pyrel-gpu` lowers Pyrel GPU kernels to generated C: CUDA C++ for NVIDIA and
Metal Shading Language for Apple GPUs. It emits source; compiling and linking it
is the host toolchain's job.

## Kernel syntax

```
kernel vec_add(a, b, out, n):
    i = thread_id()
    if i < n:
        out[i] = a[i] + b[i]
    end
```

A kernel declaration names its buffers and a final size argument. `thread_id()`
expands to the CUDA thread index or the Metal thread position. Buffers are
`long long*` in CUDA and `device long long*` in Metal. The subset supports
assignments, indexed reads and writes, integer expressions and `if` / `while`
blocks closed with `end`.

## Commands

```
pyrel-gpu kernels file.pyl
pyrel-gpu emit file.pyl --target cuda -o vec_add.cu
pyrel-gpu emit file.pyl --target metal -o vec_add.metal
```

The CUDA output includes an `extern "C"` host wrapper named `pyrel_<kernel>`
that launches with 256 threads per block. The Metal output is a `.metal` shader
with the thread position supplied as a kernel argument.

## Host requirements

- NVIDIA: a CUDA toolkit (`nvcc`) and a CUDA-capable device.
- Apple: Xcode command-line tools and a Metal-capable device. A macOS host is
  required to compile Metal source.

Pyrel does not manage GPU memory or copy buffers for you. Allocate and transfer
device buffers in the host program, then call the generated wrapper. The emitted
code is ordinary C-family source and is outside Pyrel's heap-free runtime.

## Limits

No nested blocks beyond `if` and `while`, no closures inside kernels, no
floating-point-specific Lowering, and no automatic grid-stride loops. The
generator is deliberately small and readable; `tests/agc_test.py` checks the
emitted text for both targets.
