"""Draws The Archipelago's icon (a white and a Falu-red sail over deep water, on a pale sky)
as builds/archipelago.ico, with every size Windows uses, and builds/archipelago.png.

    python scripts/draw_icon.py
"""
from pathlib import Path

from PIL import Image, ImageDraw

SIZE = 1024
SKY = (120, 170, 210)
SAIL = (250, 250, 245)
FALU_RED = (156, 42, 32)
WATER = (28, 78, 128)


def draw() -> Image.Image:
    img = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([0, 0, SIZE - 1, SIZE - 1], radius=230, fill=SKY)
    d.polygon([(560, 140), (560, 700), (860, 700)], fill=SAIL)
    d.polygon([(500, 230), (500, 700), (230, 700)], fill=FALU_RED)
    d.rounded_rectangle([0, 760, SIZE - 1, SIZE - 1], radius=230, fill=WATER)
    d.rectangle([0, 760, SIZE - 1, 860], fill=WATER)
    return img


if __name__ == "__main__":
    builds = Path(__file__).resolve().parent.parent / "builds"
    icon = draw()
    sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
    icon.resize((256, 256), Image.LANCZOS).save(builds / "archipelago.ico", sizes=[(s, s) for s in sizes])
    icon.resize((256, 256), Image.LANCZOS).save(builds / "archipelago.png")
    print(builds / "archipelago.ico")
