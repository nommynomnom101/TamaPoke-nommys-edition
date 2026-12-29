"""Stage a private sketch from a locally supplied historical portrait header.

No network access. The main checkout, installer and both release builds always
use the distributed travelers. The optional sketch carries a different version.
"""
import argparse
import hashlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DIGEST = "25bda143eac68434efaf6122e78775819e2d84c65279705b64808ef310d4e72b"


def stage(data):
    data = data.replace(b"\r\n", b"\n")
    if hashlib.sha256(data).hexdigest() != DIGEST:
        raise ValueError("Expected an unmodified local historical header")
    out = ROOT / "build/private-portraits/TamaPoke"
    out.mkdir(parents=True, exist_ok=False)
    for source in ROOT.iterdir():
        if source.suffix not in (".h", ".ino", ".cpp"):
            continue
        content = data if source.name == "avatars.h" else source.read_bytes()
        if source.name == "TamaPoke.ino":
            content = content.replace(b"rc.1-tide3", b"rc.1-tide3-local-art")
        (out / source.name).write_bytes(content)
    print("Private sketch only. Do not distribute.", out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path)
    stage(parser.parse_args().header.read_bytes())
