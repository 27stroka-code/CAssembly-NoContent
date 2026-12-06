"""Bake the NoContent concrete texture and linear-light mipmaps into CAssembly."""
import sys
from pathlib import Path
import numpy as np
from PIL import Image

source, output = map(Path, sys.argv[1:])
pixels = np.asarray(Image.open(source).convert("RGB").resize((512, 512), Image.Resampling.BILINEAR))
srgb = pixels.astype(np.float32) / 255
linear = np.where(srgb <= 0.04045, srgb / 12.92, ((srgb + 0.055) / 1.055) ** 2.4)
levels = [pixels.reshape(-1, 3)]
for level in range(1, 10):
    linear = (linear[::2, ::2] + linear[1::2, ::2] + linear[::2, 1::2] + linear[1::2, 1::2]) * 0.25
    srgb = np.where(linear <= 0.0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - 0.055)
    levels.append(np.rint(srgb * 255).astype(np.uint8).reshape(-1, 3))

r, g, b = np.concatenate(levels).astype(np.int16).T
palette, indices = np.unique(np.column_stack((r - b, g - b)), axis=0, return_inverse=True)
assert len(palette) <= 256
with output.open("w", encoding="ascii", newline="\n") as file:
    file.write("/* Lossless encoding of the baked NoContent concrete atlas. */\n")
    file.write("static const int16_t concrete_chroma[][2]={\n")
    for red, green in palette:
        file.write(f"{{{red}, {green}}},\n")
    file.write("};\n")
    for name, plane in (("concrete_blue", b), ("concrete_indices", indices)):
        file.write(f"static const uint8_t {name}[]={{\n")
        for start in range(0, len(plane), 24):
            file.write(", ".join(map(str, plane[start:start + 24])) + ",\n")
        file.write("};\n")
