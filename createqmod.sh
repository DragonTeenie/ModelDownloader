#!/bin/sh
# Packs mod.json, the cover and the libraries into a .qmod. Usage: sh createqmod.sh [Name]
set -e
cd "$(dirname "$0")"
qpm qmod build
NAME="${1:-ModelDownloader}"
python3 - "$NAME" <<'PY'
import json, os, sys, zipfile
name = sys.argv[1]
mod = json.load(open("mod.json"))
files = ["mod.json"]
cover = mod.get("coverImage")
if cover and os.path.exists(cover):
    files.append(cover)
for key in ("modFiles", "lateModFiles", "libraryFiles"):
    for lib in mod.get(key, []):
        for base in ("build", "extern/libs"):
            path = os.path.join(base, lib)
            if os.path.exists(path):
                files.append(path)
                break
        else:
            sys.exit(f"Error: could not find dependency: {lib}")
with zipfile.ZipFile(name + ".qmod", "w", zipfile.ZIP_DEFLATED) as z:
    for f in files:
        z.write(f, os.path.basename(f))
print(f"Created {name}.qmod with {len(files)} files")
PY
