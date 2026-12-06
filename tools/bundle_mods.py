from pathlib import Path
import shutil
import subprocess
import sys

out = Path(sys.argv[1])
(root := out / "maps").mkdir(parents=True, exist_ok=True)
(out / "mods").mkdir(parents=True, exist_ok=True)
for path in [*Path("mods").glob("*.c"), *Path("maps").glob("*.c")]:
    subprocess.run([sys.executable, "sdk/build_mod.py", "--std", "c99", str(path),
                    "-o", str(out / path.with_suffix(".wasm"))], check=True)
for path in Path("maps").glob("*.map"):
    shutil.copyfile(path, root / path.name)
