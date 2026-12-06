#!/usr/bin/env python3
"""agc - emit CUDA C and Metal MSL from Pyrel GPU kernels."""

import argparse
import os
import re
import sys

KERNEL = re.compile(r"^kernel\s+([A-Za-z_]\w*)\s*\(([^)]*)\)\s*:\s*$")


def parse_kernels(path):
    with open(path, "r", encoding="utf-8") as f:
        lines = f.read().splitlines()
    kernels = []
    i = 0
    while i < len(lines):
        m = KERNEL.match(lines[i].strip())
        if not m:
            i += 1
            continue
        name = m.group(1)
        params = [p.strip() for p in m.group(2).split(",") if p.strip()]
        i += 1
        body = []
        while i < len(lines):
            raw = lines[i]
            if not raw.strip():
                i += 1
                continue
            indent = len(raw) - len(raw.lstrip())
            if indent == 0:
                break
            body.append(raw.strip())
            i += 1
        kernels.append({"name": name, "params": params, "body": body})
    return kernels


def expr(text, target):
    text = text.strip()
    text = re.sub(r"\bTrue\b", "true", text)
    text = re.sub(r"\bFalse\b", "false", text)
    text = re.sub(r"\bNone\b", "nullptr", text)
    text = text.replace("**", "*")
    text = re.sub(r"\band\b", "&&", text)
    text = re.sub(r"\bor\b", "||", text)
    text = re.sub(r"\bnot\b", "!", text)
    text = re.sub(r"\bthread_id\s*\(\s*\)", "i", text)
    return text


def translate(body, target):
    out = []
    depth = 0
    closers = []
    for raw in body:
        line = raw.strip()
        if line == "end":
            if depth:
                depth -= 1
                out.append("  " * depth + "}")
            continue
        if line.endswith(":"):
            cond = line[:-1].strip()
            if cond.startswith("if "):
                out.append("  " * depth + "if (" + expr(cond[3:], target) + ") {")
                depth += 1
                closers.append("if")
                continue
            if cond.startswith("while "):
                out.append("  " * depth + "while (" + expr(cond[6:], target) + ") {")
                depth += 1
                closers.append("while")
                continue
            raise RuntimeError("unsupported block: %s" % line)
        match = re.match(r"^([A-Za-z_]\w*)\s*=\s*(.+)$", line)
        if match:
            name, value = match.group(1), match.group(2).strip()
            if re.fullmatch(r"thread_id\s*\(\s*\)", value):
                if target == "cuda":
                    out.append("  " * depth + "int %s = blockIdx.x * blockDim.x + threadIdx.x;" % name)
                continue
            out.append("  " * depth + "auto %s = %s;" % (name, expr(value, target)))
            continue
        match = re.match(r"^(.+?)\s*=\s*(.+)$", line)
        if match:
            out.append("  " * depth + "%s = %s;" % (expr(match.group(1), target), expr(match.group(2), target)))
            continue
        out.append("  " * depth + expr(line, target) + ";")
    while depth:
        depth -= 1
        out.append("  " * depth + "}")
    return out


def emit_cuda(kernel):
    params = kernel["params"]
    typed = ", ".join("long long* " + p if i < len(params) - 1 else "int " + p
                      for i, p in enumerate(params))
    lines = ["__global__ void %s(%s) {" % (kernel["name"], typed)]
    lines.extend("  " + l for l in translate(kernel["body"], "cuda"))
    lines.append("}")
    lines.append("")
    args = ", ".join("long long* " + p if i < len(params) - 1 else "int " + p
                     for i, p in enumerate(params))
    call = ", ".join(params)
    lines.extend([
        'extern "C" void pyrel_%s(%s) {' % (kernel["name"], args),
        "  int threads = 256;",
        "  int blocks = (%s + threads - 1) / threads;" % params[-1],
        "  %s<<<blocks, threads>>>(%s);" % (kernel["name"], call),
        "}",
        "",
    ])
    return "\n".join(lines)


def emit_metal(kernel):
    params = kernel["params"]
    typed = []
    for i, p in enumerate(params):
        if i < len(params) - 1:
            typed.append("device long long* %s" % p)
        else:
            typed.append("constant int& %s" % p)
    typed.append("uint i [[thread_position_in_grid]]")
    lines = [
        "#include <metal_stdlib>",
        "using namespace metal;",
        "",
        "kernel void %s(%s) {" % (kernel["name"], ", ".join(typed)),
    ]
    lines.extend("  " + l for l in translate(kernel["body"], "metal"))
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


def cmd_emit(args):
    kernels = parse_kernels(args.source)
    if not kernels:
        raise RuntimeError("no kernel declarations found")
    chunks = []
    for kernel in kernels:
        chunks.append(emit_cuda(kernel) if args.target == "cuda" else emit_metal(kernel))
    text = "\n".join(chunks)
    if args.output:
        with open(args.output, "w", encoding="utf-8") as f:
            f.write(text)
        print(args.output)
    else:
        sys.stdout.write(text)


def cmd_kernels(args):
    for kernel in parse_kernels(args.source):
        print("%s(%s)" % (kernel["name"], ", ".join(kernel["params"])))


def build_parser():
    parser = argparse.ArgumentParser(prog="agc", description="generate CUDA and Metal C from Pyrel kernels")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("emit", help="emit generated C for one GPU target")
    p.add_argument("source")
    p.add_argument("--target", choices=("cuda", "metal"), default="cuda")
    p.add_argument("-o", "--output")
    p.set_defaults(func=cmd_emit)
    p = sub.add_parser("kernels", help="list kernels in a source file")
    p.add_argument("source")
    p.set_defaults(func=cmd_kernels)
    return parser


def main(argv=None):
    args = build_parser().parse_args(argv)
    try:
        args.func(args)
    except Exception as error:
        print("agc: %s" % error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
