"""Makes the app's icon and header logo from "SpatialAE logo.png".

Run it again when the logo changes (needs Pillow):
    python scripts/make-icon.py
Writes app/Resources/spatialae.ico and ui/qml/Images/logo.png.
"""
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
SIZES = [16, 24, 32, 48, 64, 256]

logo = Image.open(ROOT / "SpatialAE logo.png").convert("RGBA")
# Specks of alpha 1-8 around the artwork are not part of it.
box = logo.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()
art = logo.crop(box)
side = max(art.size)
square = Image.new("RGBA", (side, side))
square.paste(art, ((side - art.width) // 2, (side - art.height) // 2))

frames = [square.resize((s, s), Image.Resampling.LANCZOS) for s in SIZES]
frames[-1].save(ROOT / "app/Resources/spatialae.ico", sizes=[(s, s) for s in SIZES],
                append_images=frames[:-1], bitmap_format="bmp")

header = ROOT / "ui/qml/Images/logo.png"
header.parent.mkdir(exist_ok=True)
square.resize((512, 512), Image.Resampling.LANCZOS).save(header, optimize=True)
