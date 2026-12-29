"""Compare registered PNGs on white at their native resolution. Input/output are JSON on stdio."""

import itertools
import json
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageOps


def preview(image, path):
    thumb = image.copy()
    thumb.thumbnail((480, 2160), Image.Resampling.LANCZOS)
    thumb.save(path)


def load_white(path, size):
    with Image.open(path) as image:
        if image.format != "PNG" or image.size != size:
            raise ValueError(f"expected PNG {size}, got {image.format} {image.size}")
        if image.mode == "RGB":
            return image.copy()
        rgba = image.convert("RGBA")
    alpha = rgba.getchannel("A")
    if alpha.getextrema()[0] == 255:
        return rgba.convert("RGB")
    white = Image.new("RGB", size, "white")
    white.paste(rgba, mask=alpha)
    # This is a run-owned copy. The linked full-size image must show the pixels we score.
    white.save(path)
    return white


def compare(first, second, threshold, output):
    delta = ImageChops.difference(first, second)
    r, g, b = delta.split()
    mask = ImageChops.lighter(ImageChops.lighter(r, g), b).point(
        lambda value: 255 if value > threshold else 0)
    changed = mask.histogram()[255]
    channels = delta.histogram()
    absolute = sum((i % 256) * count for i, count in enumerate(channels))
    context = ImageOps.colorize(ImageOps.grayscale(first), "#b8b8b8", "#ffffff")
    context.paste("#d51a65", mask=mask)
    context.save(output)
    preview(context, output.with_suffix(".thumb.png"))
    return {"changed": changed, "pixels": first.width * first.height, "absoluteRGB": absolute}


def main(request):
    folder = Path(request["directory"])
    images = {}
    errors = []
    metrics = {}
    for key in request["images"]:
        try:
            rgb = load_white(folder / f"{key}.png", tuple(request["size"]))
            images[key] = rgb
            preview(rgb, folder / f"{key}.thumb.png")
        except (OSError, ValueError) as error:
            errors.append(f"{key}: {error}")
    for left, right in itertools.combinations(images, 2):
        if "original" not in (left, right) and "mjs" not in (left, right) and {left, right} != {"fidelity", "editable"}:
            continue
        name = f"{left}-{right}"
        metrics[name] = compare(images[left], images[right], request["threshold"], folder / f"{name}.png")
    return {"images": list(images), "metrics": metrics, "errors": errors}


if __name__ == "__main__":
    json.dump(main(json.load(sys.stdin)), sys.stdout)
