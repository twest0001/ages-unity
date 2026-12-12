#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Generates the default convolution bloom kernel image of the post package.

The image is our own: the diffraction pattern of a six-bladed aperture (the
squared magnitude of its Fourier transform, so a bright core with six spikes and
a ring of fringes), a soft wide halo, and a slight colour split (red wider than
blue, as a real lens spreads it). It is written as a 32-bit float OpenEXR
image, linear, with the light source at the centre pixel.

    python3 scripts/gen_post_bloom_kernel.py [--check]   (needs numpy)

--check compares the file on disk with what this script would write.
"""
import math
import struct
import sys
from pathlib import Path

import numpy as np

OUT = Path(__file__).resolve().parent.parent / "Packages/com.twest.ages.post/Textures/AgesDefaultBloomKernel.exr"
SIZE = 257  # odd: the source sits on the centre pixel
FFT = 1024
BLADES = 6


def aperture(radius_px):
    """A regular polygon with a slightly soft edge, centred in an FFT x FFT field."""
    c = FFT / 2.0
    y, x = np.mgrid[0:FFT, 0:FFT].astype(np.float64)
    x -= c
    y -= c
    angle = np.arctan2(y, x)
    r = np.hypot(x, y)
    sector = 2.0 * math.pi / BLADES
    local = angle - sector * np.floor(angle / sector + 0.5)
    incircle = radius_px * math.cos(sector / 2.0)
    edge = r * np.cos(local)
    return np.clip(incircle - edge + 0.5, 0.0, 1.0)


def channel(scale):
    """Diffraction pattern of the aperture; a larger scale spreads the pattern wider."""
    field = aperture(FFT / 44.0 / scale)
    spectrum = np.fft.fftshift(np.fft.fft2(np.fft.ifftshift(field)))
    power = np.abs(spectrum) ** 2
    half = SIZE // 2
    c = FFT // 2
    crop = power[c - half:c + half + 1, c - half:c + half + 1]
    return crop / crop.max()


def build():
    y, x = np.mgrid[0:SIZE, 0:SIZE].astype(np.float64)
    r = np.hypot(x - SIZE // 2, y - SIZE // 2)
    halo = 1.0 / (1.0 + (r / 9.0) ** 2) ** 1.5
    core = np.exp(-(r / 2.2) ** 2)
    rgb = np.zeros((SIZE, SIZE, 3), dtype=np.float64)
    for index, scale in enumerate((1.12, 1.0, 0.9)):  # red, green, blue
        pattern = channel(scale)
        # The pattern falls off quickly; lift its tail so the spikes show, then add the halo.
        rgb[:, :, index] = 0.10 * pattern ** 0.55 + 0.16 * halo + 0.9 * core
    # A fade at the border so the image ends at zero without a visible edge.
    edge = np.clip((SIZE // 2 - r) / (SIZE * 0.12), 0.0, 1.0)
    rgb *= (edge * edge * (3.0 - 2.0 * edge))[:, :, None]
    return rgb.astype(np.float32)


def attribute(name, kind, payload):
    return name.encode() + b"\0" + kind.encode() + b"\0" + struct.pack("<i", len(payload)) + payload


def write_exr(rgb):
    height, width, _ = rgb.shape
    channels = b""
    for name in ("B", "G", "R"):
        channels += name.encode() + b"\0" + struct.pack("<iiii", 2, 0, 1, 1)  # FLOAT, linear
    channels += b"\0"
    box = struct.pack("<iiii", 0, 0, width - 1, height - 1)
    header = b""
    header += attribute("channels", "chlist", channels)
    header += attribute("compression", "compression", b"\0")
    header += attribute("dataWindow", "box2i", box)
    header += attribute("displayWindow", "box2i", box)
    header += attribute("lineOrder", "lineOrder", b"\0")
    header += attribute("pixelAspectRatio", "float", struct.pack("<f", 1.0))
    header += attribute("screenWindowCenter", "v2f", struct.pack("<ff", 0.0, 0.0))
    header += attribute("screenWindowWidth", "float", struct.pack("<f", 1.0))
    header += b"\0"
    out = bytearray(b"\x76\x2f\x31\x01" + struct.pack("<i", 2))
    out += header
    table_at = len(out)
    out += b"\0" * (8 * height)
    block = 8 + 3 * 4 * width
    for row in range(height):
        struct.pack_into("<q", out, table_at + 8 * row, len(out))
        out += struct.pack("<ii", row, 3 * 4 * width)
        # EXR row 0 is the top: flip so the image reads upright.
        source = rgb[height - 1 - row]
        for index in (2, 1, 0):  # B, G, R
            out += np.ascontiguousarray(source[:, index], dtype="<f4").tobytes()
    assert len(out) == table_at + 8 * height + block * height
    return bytes(out)


def main():
    data = write_exr(build())
    if "--check" in sys.argv:
        if not OUT.exists() or OUT.read_bytes() != data:
            print("AGES-FAIL default bloom kernel is not current: run scripts/gen_post_bloom_kernel.py")
            return 1
        print("AGES-PASS default bloom kernel is current")
        return 0
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(data)
    print(f"wrote {OUT} ({len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
