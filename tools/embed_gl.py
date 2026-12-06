"""Embed the shared WebGL shaders as desktop GLSL."""
from pathlib import Path
import json
lines = []
for name, path in (("scene", "web/gpu.frag"), ("resolve", "web/gpu_resolve.frag")):
    source = Path(path).read_text(encoding="utf-8").replace("#version 300 es", "#version 330 core")
    source = "\n".join(line.replace("highp ", "") for line in source.splitlines()
                       if not line.startswith("precision "))
    lines.append(f"static const char {name}_source[] =")
    lines.extend(json.dumps(line+"\n") for line in source.splitlines())
    lines.append(";")
Path("build/gl_shaders.h").write_text("\n".join(lines)+"\n", encoding="ascii")
