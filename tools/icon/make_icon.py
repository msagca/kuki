"""Draws Kuki's icon from a photo of Kuki, the cat the engine is named after, into `assets/icon/`.

Run by hand, with the photo, whenever the icon is to change:

    python tools/icon/make_icon.py <photo.png>

The photo is not in the repository; what this writes is: `kuki.svg`, the icon drawn whole;
`kuki-head.svg`, the head alone, for small places such as the documentation site's logo;
`kuki.ico`, every size Windows asks for, for the window, the executables and the installer; and
`favicon.ico`, the sizes a browser tab uses. It needs OpenCV, NumPy, Pillow and resvg
(`pip install -r tools/icon/requirements.txt`).

The fur is traced from the photo, so the head keeps its turn, its ears, the blaze left of centre
and the white chest where they are: each tone is everything at least that bright, smoothed and
drawn over the darker ones, so neighbouring tones never leave a gap. The eyes, nose and whiskers
are drawn on top from points measured on the photo, since traced they come out as mush.

One drawing does not serve every size. From 64 px it is drawn whole; at 48 without the whiskers
and the fur's sheen, which turn to noise; at 32 the head alone, so the face fills the tile; and at
16 and 24 the head scaled down and snapped to a few colours, with the eyes set as pixels where they
fall, since anything finer blurs to grey and the eyes vanish into the fur.
"""

import io
import json
import struct
import sys
from pathlib import Path

import cv2
import numpy as np
import resvg_py
from PIL import Image

# The photo is 512 px square; these are its pixels.
# The head and chest, ears near the top, wide enough that the whiskers end inside the tile on both
# sides: the long ones on the left, where the head turns, reach further than those on the right.
CROP = (44, 62, 474, 492)
HEAD_CROP = (110, 74, 456, 420)  # the head alone, for 32 px and below
# Measured on the photo: centre, half width and half height of each eye, and the pupil's.
EYES = (
    {"cx": 205, "cy": 263, "rx": 19, "ry": 17.5, "prx": 11.5, "pry": 13, "pdx": 0.5, "highlight": False},
    {"cx": 313, "cy": 264, "rx": 23, "ry": 18, "prx": 13.5, "pry": 13.5, "pdx": 0, "highlight": True},
)
PALETTE = {
    "tile": "#E9A15F",
    "tile_shade": "#DD8E4C",
    "fur": "#16151A",
    "sheen": "#2E2D35",
    "shade": "#B4B6BE",
    "white": "#F1EFEA",
    "iris": "#C2C8A2",
    "iris_lid": "#6E7461",
    "pupil": "#0C0D10",
    "nose": "#151417",
    "nose_edge": "#9C7F82",
    "whisker": "#F4F2EE",
}
# What Windows asks for: the small icon at 100% to 250% scaling, the large one, and the 256 px
# that Explorer's largest views show.
ICO_SIZES = (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)
FAVICON_SIZES = (16, 32, 48)
OUTPUT = Path(__file__).resolve().parents[2] / "assets" / "icon"


# Tracing ------------------------------------------------------------------------------------------


def cat_masks(photo: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """The cat's outline, and the photo's brightness with the blanket and sofa painted out."""
    h, w = photo.shape[:2]
    # Whiskers are thin bright lines; a median wipes them out before anything is measured.
    smooth = cv2.bilateralFilter(cv2.medianBlur(photo, 9), 9, 40, 9)
    gray = cv2.cvtColor(smooth, cv2.COLOR_BGR2GRAY).astype(np.float32)
    # GrabCut, seeded with sure background above and beside the ears and sure cat on the face.
    mask = np.full((h, w), cv2.GC_PR_BGD, np.uint8)
    mask[:80, :] = cv2.GC_BGD
    mask[:250, :110] = cv2.GC_BGD
    mask[:250, 470:] = cv2.GC_BGD
    cv2.rectangle(mask, (120, 90), (450, 512), cv2.GC_PR_FGD, -1)
    mask[200:470, 170:400] = cv2.GC_FGD
    # GrabCut starts from a random clustering: seeded, so running this again writes the same files.
    cv2.setRNGSeed(0)
    cv2.grabCut(smooth, mask, None, np.zeros((1, 65)), np.zeros((1, 65)), 8, cv2.GC_INIT_WITH_MASK)
    cat = np.where((mask == cv2.GC_FGD) | (mask == cv2.GC_PR_FGD), 255, 0).astype(np.uint8)
    cat = cv2.morphologyEx(cat, cv2.MORPH_OPEN, np.ones((9, 9), np.uint8))
    cat = cv2.morphologyEx(cat, cv2.MORPH_CLOSE, np.ones((15, 15), np.uint8))
    _, labels, stats, _ = cv2.connectedComponentsWithStats(cat)
    cat = np.where(labels == 1 + np.argmax(stats[1:, cv2.CC_STAT_AREA]), 255, 0).astype(np.uint8)
    # The shoulder, bottom left, is lost in the sofa's dark: it goes on to the frame's edge. The
    # blanket under the chin, bottom right, is not the cat: the white chest goes on in its place.
    # Both run off the frame, as a bust does, rather than ending in the edge the sofa or blanket cut.
    cv2.fillPoly(cat, [np.array([[0, 392], [118, 338], [175, 400], [300, 470], [512, 470], [512, 512], [0, 512]], np.int32)], 255)
    cv2.fillPoly(cat, [np.array([[440, 410], [470, 396], [512, 390], [512, 512], [420, 512]], np.int32)], 255)
    chest = np.zeros_like(cat)
    cv2.fillPoly(chest, [np.array([[300, 430], [440, 410], [470, 396], [512, 390], [512, 512], [290, 512]], np.int32)], 255)
    gray[chest > 0] = 175
    shoulder = np.zeros_like(cat)
    cv2.fillPoly(shoulder, [np.array([[0, 392], [118, 338], [180, 420], [230, 470], [260, 512], [0, 512]], np.int32)], 255)
    gray[(shoulder > 0) & (gray > 60)] = 30
    return cat, gray


def smooth_mask(m: np.ndarray, sigma: float) -> np.ndarray:
    return np.where(cv2.GaussianBlur(m.astype(np.float32), (0, 0), sigma) > 127, 255, 0).astype(np.uint8)


def to_path(m: np.ndarray, min_area: float) -> str:
    """A mask as one SVG path in CROP's 512 square, holes included, as smooth closed curves."""
    x0, y0, x1, _ = CROP
    scale = 512 / (x1 - x0)
    contours, _ = cv2.findContours(m, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    out = []
    for contour in contours:
        if abs(cv2.contourArea(contour)) < min_area:
            continue
        points = cv2.approxPolyDP(contour, 1.2, True).reshape(-1, 2).astype(np.float64)
        if len(points) < 3:
            continue
        points = (points - np.array([x0, y0])) * scale
        # Catmull-Rom through the points, as cubic Béziers.
        n = len(points)
        d = [f"M {points[0][0]:.1f} {points[0][1]:.1f}"]
        for i in range(n):
            p0, p1, p2, p3 = points[(i - 1) % n], points[i], points[(i + 1) % n], points[(i + 2) % n]
            c1, c2 = p1 + (p2 - p0) / 6, p2 - (p3 - p1) / 6
            d.append(f"C {c1[0]:.1f} {c1[1]:.1f} {c2[0]:.1f} {c2[1]:.1f} {p2[0]:.1f} {p2[1]:.1f}")
        out.append(" ".join(d) + " Z")
    return " ".join(out)


def trace(photo_path: Path) -> dict[str, str]:
    photo = cv2.imread(str(photo_path))
    if photo is None or photo.shape[:2] != (512, 512):
        sys.exit(f"make_icon.py: {photo_path} is not the 512 px photo the measurements are taken on")
    cat, gray = cat_masks(photo)
    inside = cat > 0
    # Whiskers crossing the outline leave notches in it: a wide closing first.
    outline = cv2.morphologyEx(cat, cv2.MORPH_CLOSE, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (25, 25)))
    layers = {"fur": to_path(smooth_mask(outline, 2.5), 400)}
    for name, threshold, sigma, min_area in (("sheen", 30, 3.5, 120), ("shade", 105, 3.2, 60), ("white", 150, 2.4, 60)):
        m = np.where(inside & (gray > threshold), 255, 0).astype(np.uint8)
        m = cv2.morphologyEx(m, cv2.MORPH_OPEN, np.ones((5, 5), np.uint8))
        layers[name] = to_path(smooth_mask(m, sigma), min_area)
    return layers


# Drawing ------------------------------------------------------------------------------------------


def eye(e: dict, detailed: bool, clip_id: str) -> str:
    p = PALETTE
    cx, cy, rx, ry = e["cx"], e["cy"], e["rx"], e["ry"]
    lid = f'<ellipse cx="{cx}" cy="{cy - ry * 0.9}" rx="{rx * 1.2}" ry="{ry * 0.75}" fill="{p["iris_lid"]}"/>' if detailed else ""
    highlight = f'<circle cx="{cx + e["pdx"] + 2}" cy="{cy - ry * 0.48}" r="{rx * 0.15:.1f}" fill="#FFFFFF"/>' if e["highlight"] else ""
    return (
        f'<clipPath id="{clip_id}"><ellipse cx="{cx}" cy="{cy}" rx="{rx}" ry="{ry}"/></clipPath>'
        f'<ellipse cx="{cx}" cy="{cy}" rx="{rx + 1.6}" ry="{ry + 1.6}" fill="{p["fur"]}"/>'
        f'<g clip-path="url(#{clip_id})"><ellipse cx="{cx}" cy="{cy}" rx="{rx}" ry="{ry}" fill="{p["iris"]}"/>{lid}'
        f'<ellipse cx="{cx + e["pdx"]}" cy="{cy - 1}" rx="{e["prx"]}" ry="{e["pry"]}" fill="{p["pupil"]}"/></g>{highlight}'
    )


def nose() -> str:
    p = PALETTE
    shape = "M 215 321 C 222 316, 234 319, 240 322 C 246 319, 258 316, 264 319 C 264 328, 252 340, 243 348 C 240 350, 238 349, 236 346 C 228 336, 216 328, 215 321 Z"
    edge = "M 255 318 C 260 317, 265 318, 266 321 C 262 326, 258 330, 254 333 C 257 327, 258 322, 255 318 Z"
    return f'<path d="{shape}" fill="{p["nose"]}"/><path d="{edge}" fill="{p["nose_edge"]}"/><path d="M 240 348 L 240 361" stroke="{p["nose"]}" stroke-width="2.6" stroke-linecap="round"/>'


def whiskers() -> str:
    # The long ones, roughly as they lie: fanning out to the left from the muzzle, fewer to the right
    # where the head turns away, and the brow whiskers arching up over the eyes.
    lines = (
        "M 205 342 C 160 330, 120 326, 70 334",
        "M 205 352 C 158 350, 120 356, 72 372",
        "M 208 362 C 165 372, 130 390, 92 418",
        "M 214 370 C 182 392, 160 412, 138 444",
        "M 282 338 C 330 326, 380 320, 446 318",
        "M 284 350 C 336 346, 390 350, 452 360",
        "M 282 360 C 330 370, 378 386, 430 410",
        "M 196 232 C 180 206, 168 192, 140 178",
        "M 212 228 C 206 200, 200 186, 184 168",
        "M 292 232 C 300 206, 306 192, 322 174",
    )
    return "".join(f'<path d="{d}" stroke="{PALETTE["whisker"]}" stroke-width="1.7" stroke-linecap="round" fill="none" opacity="0.85"/>' for d in lines)


def svg(layers: dict[str, str], detailed: bool, crop: tuple[int, int, int, int] | None = None) -> str:
    """The icon, detailed or plain, framed on `crop` of the photo, CROP if none."""
    p = PALETTE
    crop = crop or CROP
    # The traced paths are in CROP's square; another frame is the same drawing moved and scaled.
    k = (CROP[2] - CROP[0]) / (crop[2] - crop[0])
    tx = (CROP[0] - crop[0]) * 512 / (crop[2] - crop[0])
    ty = (CROP[1] - crop[1]) * 512 / (crop[2] - crop[0])
    photo_scale = 512 / (CROP[2] - CROP[0])
    features = eye(EYES[0], detailed, "eye-l") + eye(EYES[1], detailed, "eye-r") + nose() + (whiskers() if detailed else "")
    out = [
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 512 512" width="512" height="512">',
        # A mask, not a clip: a clip is applied to each layer by itself, so along the tile's edge, where
        # a pixel is half covered, the orange tile showed through the fur drawn over it as a thin line.
        # A mask is applied once, to the finished drawing.
        '<defs><mask id="tile" maskUnits="userSpaceOnUse" x="0" y="0" width="512" height="512"><rect width="512" height="512" rx="112" fill="#FFFFFF"/></mask></defs>',
        '<g mask="url(#tile)">',
        f'<rect width="512" height="512" fill="{p["tile"]}"/>',
    ]
    if detailed:
        out.append(f'<path d="M 0 340 L 512 512 L 0 512 Z" fill="{p["tile_shade"]}"/>')
    out.append(f'<g transform="translate({tx:.2f} {ty:.2f}) scale({k:.4f})">')
    out.append(f'<path d="{layers["fur"]}" fill="{p["fur"]}" fill-rule="evenodd"/>')
    if detailed:
        out.append(f'<path d="{layers["sheen"]}" fill="{p["sheen"]}" fill-rule="evenodd"/>')
    out.append(f'<path d="{layers["shade"]}" fill="{p["shade"]}" fill-rule="evenodd"/>')
    out.append(f'<path d="{layers["white"]}" fill="{p["white"]}" fill-rule="evenodd"/>')
    out.append(f'<g transform="scale({photo_scale:.4f}) translate({-CROP[0]} {-CROP[1]})">{features}</g>')
    out.append("</g></g></svg>")
    return "\n".join(out)


# Rendering ----------------------------------------------------------------------------------------


def render(svg_text: str, size: int) -> Image.Image:
    data = resvg_py.svg_to_bytes(svg_string=svg_text, width=size, height=size)
    return Image.open(io.BytesIO(bytes(data))).convert("RGBA")


def hex_rgb(value: str) -> np.ndarray:
    return np.array([int(value[i : i + 2], 16) for i in (1, 3, 5)], np.float64)


def snapped(head_svg: str, size: int) -> Image.Image:
    """The head at 16 or 24 px: each pixel one of a few colours, the eyes set as pixels."""
    small = np.asarray(render(head_svg, size * 8).reduce(8), np.float64)
    rgb = small[..., :3]
    # Nearest colour by distance sends a grey muzzle pixel to the orange tile, so the tile is told
    # apart by its saturation and the cat's pixels by brightness alone. At 16 the shade tone only
    # greys the blaze, a pixel wide, so there it is white.
    colour = {name: hex_rgb(PALETTE[name]) for name in ("tile", "fur", "shade", "white")}
    luminance = rgb @ np.array([0.299, 0.587, 0.114])
    if size > 16:
        out = np.where((luminance > 165)[..., None], colour["white"], np.where((luminance > 105)[..., None], colour["shade"], colour["fur"]))
    else:
        out = np.where((luminance > 110)[..., None], colour["white"], colour["fur"])
    out = np.where(((rgb[..., 0] - rgb[..., 2]) > 70)[..., None], colour["tile"], out)
    alpha = np.where(small[..., 3] > 140, 255, 0)
    image = np.dstack([out, alpha])
    # The eyes: pale squares, a pupil in the upper inner corner.
    scale = size / (HEAD_CROP[2] - HEAD_CROP[0])
    for e in EYES:
        width = max(2, round(2 * e["rx"] * scale))
        x0 = int(round((e["cx"] - HEAD_CROP[0]) * scale - width / 2))
        y0 = int(round((e["cy"] - HEAD_CROP[1]) * scale - 1))
        image[y0 : y0 + 2, x0 : x0 + width, :3] = hex_rgb(PALETTE["iris"])
        image[y0, x0 + (width - 1 if e["cx"] < 256 else 0), :3] = hex_rgb(PALETTE["pupil"])
    return Image.fromarray(image.astype(np.uint8), "RGBA")


def icon_at(size: int, detailed: str, plain: str, head: str) -> Image.Image:
    if size <= 24:
        return snapped(head, size)
    source = head if size <= 32 else plain if size <= 48 else detailed
    # Rendered larger and reduced: resvg's own antialiasing at 20 px is coarser than a box filter.
    return render(source, size * 4).reduce(4)


def write_ico(path: Path, images: list[Image.Image]) -> None:
    """A Windows icon with each size as PNG, which Windows reads from Vista on."""
    entries, blobs = [], []
    offset = 6 + 16 * len(images)
    for image in images:
        buffer = io.BytesIO()
        image.save(buffer, "PNG", optimize=True)
        blob = buffer.getvalue()
        w, h = image.size
        entries.append(struct.pack("<BBBBHHII", w % 256, h % 256, 0, 0, 1, 32, len(blob), offset))
        blobs.append(blob)
        offset += len(blob)
    path.write_bytes(struct.pack("<HHH", 0, 1, len(images)) + b"".join(entries) + b"".join(blobs))


def main() -> int:
    if len(sys.argv) != 2:
        sys.exit("usage: make_icon.py <photo.png>")
    OUTPUT.mkdir(parents=True, exist_ok=True)
    layers = trace(Path(sys.argv[1]))
    detailed, plain, head = svg(layers, True), svg(layers, False), svg(layers, False, HEAD_CROP)
    (OUTPUT / "kuki.svg").write_text(detailed + "\n", encoding="utf-8")
    (OUTPUT / "kuki-head.svg").write_text(head + "\n", encoding="utf-8")
    images = {size: icon_at(size, detailed, plain, head) for size in ICO_SIZES}
    write_ico(OUTPUT / "kuki.ico", [images[s] for s in ICO_SIZES])
    write_ico(OUTPUT / "favicon.ico", [images[s] for s in FAVICON_SIZES])
    print(f"Wrote the icon to {OUTPUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
