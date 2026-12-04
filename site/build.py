import os

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = "https://github.com/gnomegnomeII/pyrel"

NAV = [
    ("Guide", [
        ("index.html", "Introduction"),
        ("getting-started.html", "Getting started"),
        ("tour.html", "Language tour"),
        ("functions.html", "Functions"),
        ("collections.html", "Collections"),
        ("objects.html", "Objects"),
        ("modules.html", "Modules and stdlib"),
        ("errors.html", "Errors and safety"),
    ]),
    ("Systems", [
        ("memory.html", "Memory model"),
        ("concurrency.html", "Concurrency"),
        ("native.html", "Native backend"),
        ("ir.html", "The IR"),
        ("embedding.html", "Embedding"),
    ]),
    ("Reference", [
        ("builtins.html", "Builtin functions"),
        ("cli.html", "Command line"),
        ("performance.html", "Performance"),
    ]),
]

HEAD = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title} — Pyrel</title>
<meta name="description" content="{desc}">
<link rel="icon" href="assets/pyrel-icon-64.png" sizes="64x64">
<link rel="apple-touch-icon" href="assets/pyrel-icon-256.png">
<link rel="stylesheet" href="assets/style.css">
</head>
<body>
"""

TOPBAR = """<header class="bar">
  <a class="brand" href="index.html"><img src="assets/pyrel-mark.png" alt="">pyrel</a>
  <nav>
      <a href="index.html">Docs</a>
      <a href="builtins.html">Reference</a>
      <a href="performance.html">Performance</a>
      <a class="gh" href="{repo}">GitHub</a>
  </nav>
</header>
""".format(repo=REPO)

FOOT = """<footer>
  <div class="in">
    <span>Pyrel is free software under the GPLv3. Source at <a href="{repo}">gnomegnomeII/pyrel</a>.</span>
    <span class="links">
      <a href="index.html">Docs</a>
      <a href="builtins.html">Reference</a>
      <a href="performance.html">Performance</a>
    </span>
  </div>
</footer>
<script src="assets/site.js"></script>
</body>
</html>
""".format(repo=REPO)


def sidebar():
    out = []
    for group, items in NAV:
        out.append('<h4>%s</h4>' % group)
        for href, label in items:
            out.append('<a href="%s">%s</a>' % (href, label))
    return "\n        ".join(out)


def page(title, body, lede="", desc="", wide=False):
    lede_html = '<p class="lede">%s</p>' % lede if lede else ""
    shell_class = "shell wide" if wide else "shell"
    return (
        HEAD.format(title=title, desc=desc or lede[:150])
        + TOPBAR
        + '<div class="%s">\n  <aside class="side">\n        ' % shell_class
        + sidebar()
        + "\n  </aside>\n  <article>\n<h1>%s</h1>\n%s\n%s\n  </article>\n</div>\n" % (title, lede_html, body)
        + FOOT
    )


def landing(body, desc=""):
    return HEAD.format(title="a small language that compiles straight to machine code", desc=desc) + TOPBAR + body + FOOT


def write(name, html):
    path = os.path.join(HERE, name)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(html)
    print("  %-26s %6d bytes" % (name, len(html)))
