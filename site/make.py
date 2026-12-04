import os
import shutil

import build
import content_guide
import content_systems
import content_ref

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ASSETS = os.path.join(HERE, "assets")


def copy_assets():
    os.makedirs(ASSETS, exist_ok=True)
    src = os.path.join(ROOT, "assets")
    for name in ("pyrel-logo.png", "pyrel-icon.png", "pyrel-icon-256.png",
                 "pyrel-icon-64.png", "pyrel-mark.png"):
        shutil.copyfile(os.path.join(src, name), os.path.join(ASSETS, name))
    open(os.path.join(HERE, ".nojekyll"), "w").close()


def main():
    copy_assets()
    print("pages:")
    content_guide.emit()
    content_systems.emit()
    content_ref.emit()

    written = sorted(n for n in os.listdir(HERE) if n.endswith(".html"))
    total = sum(os.path.getsize(os.path.join(HERE, n)) for n in written)
    print("\n%d pages, %.1f KB of HTML" % (len(written), total / 1024.0))


if __name__ == "__main__":
    main()
