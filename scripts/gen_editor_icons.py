#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Draws AGES editor icons (docs/EDITOR-UX.md section 3).

One silhouette per system in the system's accent colour, plus a white corner glyph
for the kind of type (asset, component, world, tag). Drawn at 256 px and reduced to
a 32 px PNG that reads on both the light and the dark editor skin. Needs Pillow.

    python3 -I scripts/gen_editor_icons.py            # writes every icon below
    python3 -I scripts/gen_editor_icons.py --check    # fails if any icon is missing

Add a system: a function that draws its silhouette into the 0..256 box, leaving the
bottom-right quarter (136..256) for the glyph, plus its rows in ICONS.
"""
import hashlib
import os
import sys

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
S = 256
OUT = 32
GLYPH_FILL = (250, 250, 250, 255)
GLYPH_LINE = (32, 32, 32, 255)


def hexc(h, a=255):
    h = h.lstrip("#")
    return (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16), a)


# ---- system silhouettes -------------------------------------------------------

def state_machines(d):
    fill, line = hexc("#26a69a"), hexc("#0b4f49")
    w = 10
    d.line([(116, 56), (140, 56)], fill=line, width=16)              # A -> B
    d.polygon([(140, 40), (164, 56), (140, 72)], fill=line)
    d.line([(66, 88), (66, 136)], fill=line, width=16)                # A -> C
    d.polygon([(50, 132), (66, 156), (82, 132)], fill=line)
    for box in [(12, 20, 116, 92), (164, 20, 248, 92), (12, 156, 116, 236)]:
        d.rounded_rectangle(box, radius=22, fill=fill, outline=line, width=w)


def smart_objects(d):
    fill, line = hexc("#f0a030"), hexc("#7a4a0a")
    d.rounded_rectangle((12, 120, 150, 220), radius=18, fill=fill, outline=line, width=10)   # the object
    d.rectangle((24, 220, 44, 248), fill=line)                                             # legs
    d.rectangle((118, 220, 138, 248), fill=line)
    for cx in (52, 112):                                                                   # advertised slots
        d.ellipse((cx - 30, 30, cx + 30, 90), outline=line, width=24)
        d.ellipse((cx - 30, 30, cx + 30, 90), outline=fill, width=12)
    d.line([(52, 92), (52, 118)], fill=line, width=8)
    d.line([(112, 92), (112, 118)], fill=line, width=8)


def geometry(d):
    line = hexc("#3d2a6e")
    top, ur, lr = (120, 12), (218, 68), (218, 180)
    bottom, ll, ul, mid = (120, 236), (22, 180), (22, 68), (120, 124)
    for face, colour in (((top, ur, mid, ul), "#b9a2f0"), ((ul, mid, bottom, ll), "#8e6fd8"),
                         ((mid, ur, lr, bottom), "#6a4fb4")):
        d.polygon(face, fill=hexc(colour))
        d.line(list(face) + [face[0], face[1]], fill=line, width=9, joint="curve")


def geometry_slice(d):
    geometry(d)
    d.line([(6, 211), (240, 21)], fill=GLYPH_LINE, width=28)           # the cut
    d.line([(10, 208), (236, 24)], fill=GLYPH_FILL, width=12)


def geometry_boolean(d):
    geometry(d)
    d.ellipse((130, -30, 262, 102), fill=(0, 0, 0, 0))                 # a sphere taken out
    d.arc((130, -30, 262, 102), 40, 230, fill=hexc("#3d2a6e"), width=12)


def procedural(d):
    fill, line = hexc("#4caf6e"), hexc("#14502a")
    d.polygon([(4, 200), (60, 170), (130, 186), (252, 150), (252, 252), (4, 252)],
              fill=hexc("#8fd6a4"), outline=line, width=8)                     # the ground
    for x, y, h in ((44, 176, 150), (120, 190, 120), (196, 156, 140)):          # scattered trees
        d.polygon([(x, y - h), (x - 34, y), (x + 34, y)], fill=fill, outline=line, width=9)
    for cx, cy in ((84, 40), (168, 30), (230, 70)):                             # sample points
        d.ellipse((cx - 11, cy - 11, cx + 11, cy + 11), fill=fill, outline=line, width=5)


def dialogue(d):
    fill, line = hexc("#5c9ded"), hexc("#16407a")
    d.rounded_rectangle((12, 20, 176, 124), radius=34, fill=fill, outline=line, width=10)    # a line
    d.polygon([(44, 118), (36, 164), (88, 118)], fill=fill, outline=line, width=10)
    d.rounded_rectangle((78, 108, 244, 208), radius=34, fill=fill, outline=line, width=10)   # its reply
    for x in (50, 94, 138):
        d.ellipse((x - 12, 60, x + 12, 84), fill=line)


def vehicles(d):
    fill, line = hexc("#ef6c57"), hexc("#6e2214")
    d.polygon([(6, 170), (6, 118), (54, 108), (92, 56), (176, 56), (214, 108), (250, 120), (250, 170)],
              fill=fill, outline=line, width=10)                              # body
    d.polygon([(82, 106), (104, 74), (130, 74), (130, 106)], fill=GLYPH_FILL, outline=line, width=6)
    d.polygon([(146, 74), (170, 74), (192, 106), (146, 106)], fill=GLYPH_FILL, outline=line, width=6)
    for cx in (62, 192):                                                      # wheels
        d.ellipse((cx - 36, 138, cx + 36, 210), fill=line)
        d.ellipse((cx - 14, 160, cx + 14, 188), fill=GLYPH_FILL)


def music(d):
    fill, line = hexc("#8e5bd6"), hexc("#3a1d6e")
    d.line([(96, 40), (96, 168)], fill=line, width=22)                        # stem
    d.line([(96, 40), (190, 64)], fill=line, width=22)                        # flag
    d.line([(190, 64), (190, 110)], fill=line, width=22)
    d.ellipse((24, 128, 116, 204), fill=fill, outline=line, width=10)         # note head


def storm(d):
    fill, line = hexc("#5b7fd1"), hexc("#1d2f66")
    d.ellipse((14, 56, 112, 154), fill=fill, outline=line, width=10)             # cloud
    d.ellipse((66, 18, 190, 142), fill=fill, outline=line, width=10)
    d.ellipse((150, 62, 246, 158), fill=fill, outline=line, width=10)
    d.rounded_rectangle((40, 100, 222, 160), radius=28, fill=fill)
    d.rounded_rectangle((26, 96, 236, 158), radius=30, outline=line, width=10)
    d.rounded_rectangle((44, 100, 218, 150), radius=24, fill=fill)
    d.polygon([(132, 150), (92, 220), (122, 220), (104, 256), (170, 186), (138, 186), (160, 150)],
              fill=hexc("#ffd43b"), outline=line, width=6)                       # bolt


def looks(d):
    fill, line = hexc("#f08c1a"), hexc("#7a3d05")
    d.pieslice((40, 70, 216, 246), 180, 360, fill=fill, outline=line, width=10)  # low sun
    for a in range(6):
        import math
        t = math.radians(200 + a * 28)
        d.line([(128 + math.cos(t) * 108, 160 + math.sin(t) * 108), (128 + math.cos(t) * 138, 160 + math.sin(t) * 138)], fill=line, width=12)
    d.line([(8, 160), (248, 160)], fill=line, width=12)                          # horizon
    d.rectangle((8, 164, 248, 190), fill=hexc("#3b3b4f"))



# ---- kind glyphs (bottom-right quarter) ----------------------------------------

def input_pad(d):
    fill, line = hexc("#5c6bc0"), hexc("#1a237e")
    d.rounded_rectangle((12, 52, 244, 204), radius=70, fill=fill, outline=line, width=10)
    d.line([(52, 112), (116, 112)], fill=line, width=20)             # d-pad
    d.line([(84, 80), (84, 144)], fill=line, width=20)
    for cx, cy in [(180, 88), (210, 118)]:                           # buttons
        d.ellipse((cx - 16, cy - 16, cx + 16, cy + 16), fill=line)


def glyph_asset(d):
    pts = [(150, 138), (214, 138), (250, 174), (250, 252), (150, 252)]
    d.polygon(pts, fill=GLYPH_FILL, outline=GLYPH_LINE, width=8)
    d.line([(214, 138), (214, 174), (250, 174)], fill=GLYPH_LINE, width=8)
    for y in (196, 216, 236):
        d.line([(168, y), (232, y)], fill=GLYPH_LINE, width=6)


def glyph_component(d):
    import math
    cx, cy = 196, 196
    for i in range(8):
        a = i * math.pi / 4
        x, y = cx + math.cos(a) * 50, cy + math.sin(a) * 50
        d.ellipse((x - 14, y - 14, x + 14, y + 14), fill=GLYPH_FILL, outline=GLYPH_LINE, width=6)
    d.ellipse((cx - 46, cy - 46, cx + 46, cy + 46), fill=GLYPH_FILL, outline=GLYPH_LINE, width=8)
    d.ellipse((cx - 16, cy - 16, cx + 16, cy + 16), fill=GLYPH_LINE)


def glyph_world(d):
    cx, cy, r = 196, 196, 56
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=GLYPH_FILL, outline=GLYPH_LINE, width=8)
    d.ellipse((cx - 24, cy - r, cx + 24, cy + r), outline=GLYPH_LINE, width=6)
    d.line([(cx - r, cy), (cx + r, cy)], fill=GLYPH_LINE, width=6)
    d.line([(cx - r + 10, cy - 28), (cx + r - 10, cy - 28)], fill=GLYPH_LINE, width=5)
    d.line([(cx - r + 10, cy + 28), (cx + r - 10, cy + 28)], fill=GLYPH_LINE, width=5)


def glyph_tag(d):
    pts = [(140, 196), (180, 146), (250, 146), (250, 246), (180, 246)]
    d.polygon(pts, fill=GLYPH_FILL, outline=GLYPH_LINE, width=8)
    d.ellipse((168, 184, 192, 208), fill=GLYPH_LINE)


GLYPHS = {"asset": glyph_asset, "component": glyph_component, "world": glyph_world, "tag": glyph_tag}

def face_rig(d):
    fill, line = hexc("#ec6f5b"), hexc("#6b2217")
    d.ellipse((28, 12, 200, 236), fill=fill, outline=line, width=12)   # head
    d.ellipse((66, 82, 92, 108), fill=line)                            # eyes
    d.ellipse((138, 82, 164, 108), fill=line)
    d.line([(60, 62), (98, 58)], fill=line, width=12)                  # brows
    d.line([(132, 58), (170, 62)], fill=line, width=12)
    d.arc((68, 108, 160, 186), start=25, end=155, fill=line, width=14)  # mouth


# (package, icon name, silhouette, glyph)
ICONS = [
    ("com.twest.ages.storm", "StormTimeline", storm, "asset"),
    ("com.twest.ages.storm", "StormDirector", storm, "component"),
    ("com.twest.ages.storm", "StormSkyDriver", storm, "component"),
    ("com.twest.ages.storm", "StormWindDriver", storm, "component"),
    ("com.twest.ages.storm", "StormPrecipitationDriver", storm, "component"),
    ("com.twest.ages.storm", "StormLightningDriver", storm, "component"),
    ("com.twest.ages.storm", "StormWaterDriver", storm, "component"),
    ("com.twest.ages.looks", "LookPreset", looks, "asset"),
    ("com.twest.ages.looks", "LookSet", looks, "asset"),
    ("com.twest.ages.looks", "LookBlender", looks, "component"),
    ("com.twest.ages.looks", "StormHouseLight", looks, "component"),
    ("com.twest.ages.looks", "StormLightsRestore", looks, "component"),
    ("com.twest.ages.facerig", "FaceRigAsset", face_rig, "asset"),
    ("com.twest.ages.facerig", "AgesFaceRig", face_rig, "component"),
    ("com.twest.ages.facerig", "AgesFaceExpressions", face_rig, "component"),
    ("com.twest.ages.facerig", "AgesFaceHeadBlend", face_rig, "component"),
    ("com.twest.ages.music", "AgesSong", music, "asset"),
    ("com.twest.ages.music", "AgesInstrument", music, "asset"),
    ("com.twest.ages.music", "AgesPattern", music, "asset"),
    ("com.twest.ages.music", "AgesMusicPlayer", music, "component"),
    ("com.twest.ages.music", "AgesMusicClock", music, "component"),
    ("com.twest.ages.music", "AgesMusicBeatSync", music, "component"),
    ("com.twest.ages.music", "AgesMusicWorld", music, "world"),
    ("com.twest.ages.hsm", "StateMachineAsset", state_machines, "asset"),
    ("com.twest.ages.hsm", "StateMachineRunner", state_machines, "component"),
    ("com.twest.ages.hsm", "StateMachineHost", state_machines, "world"),
    ("com.twest.ages.smartobjects", "SmartObject", smart_objects, "component"),
    ("com.twest.ages.smartobjects", "SmartObjectTemplate", smart_objects, "asset"),
    ("com.twest.ages.smartobjects", "SmartObjectWorld", smart_objects, "world"),
    ("com.twest.ages", "TagRegistry", smart_objects, "tag"),
    ("com.twest.ages.geom", "AgesMeshSource", geometry, "component"),
    ("com.twest.ages.geom", "AgesSlicer", geometry_slice, "component"),
    ("com.twest.ages.geom", "AgesBooleanBrush", geometry_boolean, "component"),
    ("com.twest.ages.geom", "GeometryRecipe", geometry, "asset"),
    ("com.twest.ages.geom", "GeometryImportRules", geometry_slice, "asset"),
    ("com.twest.ages.pcg", "ProceduralGraph", procedural, "asset"),
    ("com.twest.ages.pcg", "ProceduralPointSet", procedural, "asset"),
    ("com.twest.ages.pcg", "ProceduralWorld", procedural, "world"),
    ("com.twest.ages.pcg", "ProceduralGenerator", procedural, "component"),
    ("com.twest.ages.pcg", "ProceduralSourceTags", procedural, "tag"),
    ("com.twest.ages.pcg", "GenerationSource", procedural, "component"),
    ("com.twest.ages.pcg", "MeshSource", procedural, "component"),
    ("com.twest.ages.pcg", "ParameterSetSource", procedural, "component"),
    ("com.twest.ages.pcg", "PointSetSource", procedural, "component"),
    ("com.twest.ages.pcg", "SplineSource", procedural, "component"),
    ("com.twest.ages.pcg", "TerrainSource", procedural, "component"),
    ("com.twest.ages.pcg", "VolumeSource", procedural, "component"),
    ("com.twest.ages.dialog", "DialogueAsset", dialogue, "asset"),
    ("com.twest.ages.dialog", "DialogueRunner", dialogue, "component"),
    ("com.twest.ages.dialog", "DialogueParticipant", dialogue, "tag"),
    ("com.twest.ages.vehicles", "AgesWheeledVehicle", vehicles, "component"),
    ("com.twest.ages.vehicles", "AgesVehicleWheel", vehicles, "component"),
    ("com.twest.ages.vehicles", "AgesVehicleSurface", vehicles, "tag"),
    ("com.twest.ages.vehicles", "AgesVehicleWorldHost", vehicles, "world"),
    ("com.twest.ages.vehicles", "AgesVehicleInputSystem", vehicles, "component"),
    ("com.twest.ages.vehicles", "VehicleSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "WheelSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "EngineSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "TransmissionSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "SteeringSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "ArcadeSetupAsset", vehicles, "asset"),
    ("com.twest.ages.vehicles", "InputResponseAsset", vehicles, "asset"),
    ("com.twest.ages.input", "AgesInputAction", input_pad, "asset"),
    ("com.twest.ages.input", "AgesInputContext", input_pad, "asset"),
    ("com.twest.ages.input", "AgesPlayerInput", input_pad, "component"),
]

# ---- generic system badges (types without a hand-drawn silhouette) --------------------
# package -> (accent, monogram, kinds). One icon per kind: Ages<System><Kind>.png, drawn from a rounded
# badge in the system accent with the monogram; the corner glyph tells asset, component or world.
SYSTEM_BADGES = {
    "com.twest.ages.ability": ("#64e0b5", "Ab", ['World']),
    "com.twest.ages.ability.netcode": ("#71e064", "AN", ['Component']),
    "com.twest.ages.animgraph": ("#e08364", "AG", ['Asset', 'Component']),
    "com.twest.ages.audiomod": ("#b9e064", "AM", ['Asset', 'Component', 'World']),
    "com.twest.ages.camera": ("#7f64e0", "Ca", ['Asset', 'Component']),
    "com.twest.ages.cine": ("#6481e0", "Ci", ['Asset', 'Component']),
    "com.twest.ages.crowd": ("#64dee0", "Cr", ['Asset', 'Component', 'World']),
    "com.twest.ages.charactersetup": ("#e0a064", "Ch", ['Asset', 'Component']),
    "com.twest.ages.vehiclesetup": ("#e0c864", "Ve", ['Component']),
    "com.twest.ages.custom": ("#64e073", "CC", ['Asset', 'Component']),
    "com.twest.ages.deform": ("#6479e0", "De", ['Asset', 'Component']),
    "com.twest.ages.destruct": ("#646be0", "De", ['Asset', 'Component', 'World']),
    "com.twest.ages.envq": ("#e064b7", "EQ", ['Component']),
    "com.twest.ages.ephem": ("#64d4e0", "Ep", ['Asset', 'Component', 'World']),
    "com.twest.ages.flesh": ("#64e06f", "Fl", ['Asset', 'Component', 'World']),
    "com.twest.ages.gi": ("#64e077", "DG", ['Asset', 'Component', 'World']),
    "com.twest.ages.gplay": ("#64e077", "Ga", ['Asset', 'Component', 'World']),
    "com.twest.ages.hair": ("#a2e064", "Ha", ['Asset', 'Component']),
    "com.twest.ages.input": ("#64e0c9", "IM", ['Asset', 'Component']),
    "com.twest.ages.ik": ("#e0b064", "IK", ['Asset', 'Component']),
    "com.twest.ages.manylight": ("#64e06d", "ML", ['Asset', 'Component']),
    "com.twest.ages.materials": ("#64e0cd", "Ma", ['Asset', 'Component']),
    "com.twest.ages.nav": ("#64d8e0", "Na", ['Asset', 'Component', 'World']),
    "com.twest.ages.post": ("#d6e064", "Po", ['Asset']),
    "com.twest.ages.replay": ("#64e0b5", "Re", ['Component']),
    "com.twest.ages.rigvm": ("#e0c364", "RG", ['Asset', 'Component']),
    "com.twest.ages.sdf": ("#64e064", "DF", ['Asset', 'Component', 'World']),
    "com.twest.ages.sslight": ("#6492e0", "SS", ['Asset', 'Component']),
    "com.twest.ages.terrain": ("#e06477", "Te", ['Asset', 'Component']),
    "com.twest.ages.texgraph": ("#6477e0", "TG", ['Asset', 'Component']),
    "com.twest.ages.uiflow": ("#64c7e0", "UF", ['Asset', 'Component']),
    "com.twest.ages.vfx": ("#e07564", "Vf", ['Asset', 'Component']),
    "com.twest.ages.volume": ("#64dee0", "Vo", ['Asset', 'Component']),
    "com.twest.ages.vt": ("#6490e0", "VT", ['Asset', 'Component']),
    "com.twest.ages.water": ("#64e09e", "Wa", ['Asset', 'Component']),
    "com.twest.ages.wind": ("#ac64e0", "Wi", ['Asset', 'Component', 'World']),
    "com.twest.virtualgeometry": ("#e0649a", "VG", ['Asset', 'Component']),
}


def badge_name(package, kind):
    suffix = package.replace("com.twest.ages.", "").replace("com.twest.", "")
    return "Ages" + "".join(part.title() for part in suffix.split(".")) + kind


def badge(accent, mono):
    """A rounded badge in the system accent with a monogram in the upper-left three quarters."""
    from PIL import ImageFont
    fill = hexc(accent)
    line = tuple(int(c * 0.35) for c in fill[:3]) + (255,)

    def draw_badge(d):
        d.rounded_rectangle((12, 12, 244, 236), radius=44, fill=fill, outline=line, width=12)
        font = ImageFont.load_default(size=88)
        x, y = 30, 22
        d.text((x, y), mono, font=font, fill=line, stroke_width=4, stroke_fill=line)
        d.text((x, y), mono, font=font, fill=(255, 255, 255, 255))
    return draw_badge


for _package, (_accent, _mono, _kinds) in SYSTEM_BADGES.items():
    for _kind in _kinds:
        ICONS.append((_package, badge_name(_package, _kind), badge(_accent, _mono), _kind.lower()))


def draw(silhouette, glyph):
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    silhouette(d)
    # clear a soft gap around the glyph so it reads against the silhouette
    d.rounded_rectangle((128, 128, 256, 256), radius=30, fill=(0, 0, 0, 0))
    GLYPHS[glyph](d)
    return img.resize((OUT, OUT), Image.LANCZOS)


FOLDER_META = """fileFormatVersion: 2
guid: {guid}
folderAsset: yes
DefaultImporter:
  externalObjects: {{}}
  userData: 
  assetBundleName: 
  assetBundleVariant: 
"""


PNG_META = """fileFormatVersion: 2
guid: {guid}
TextureImporter:
  internalIDToNameTable: []
  externalObjects: {{}}
  serializedVersion: 13
  mipmaps:
    mipMapMode: 0
    enableMipMap: 0
    sRGBTexture: 1
    linearTexture: 0
    fadeOut: 0
    borderMipMap: 0
    mipMapsPreserveCoverage: 0
    alphaTestReferenceValue: 0.5
    mipMapFadeDistanceStart: 1
    mipMapFadeDistanceEnd: 3
  bumpmap:
    convertToNormalMap: 0
    externalNormalMap: 0
    heightScale: 0.25
    normalMapFilter: 0
    flipGreenChannel: 0
  isReadable: 0
  streamingMipmaps: 0
  streamingMipmapsPriority: 0
  vTOnly: 0
  ignoreMipmapLimit: 0
  grayScaleToAlpha: 0
  generateCubemap: 6
  cubemapConvolution: 0
  seamlessCubemap: 0
  textureFormat: 1
  maxTextureSize: 2048
  textureSettings:
    serializedVersion: 2
    filterMode: 1
    aniso: 1
    mipBias: 0
    wrapU: 1
    wrapV: 1
    wrapW: 1
  nPOTScale: 0
  lightmap: 0
  compressionQuality: 50
  spriteMode: 0
  spriteExtrude: 1
  spriteMeshType: 1
  alignment: 0
  spritePivot: {{x: 0.5, y: 0.5}}
  spritePixelsToUnits: 100
  spriteBorder: {{x: 0, y: 0, z: 0, w: 0}}
  spriteGenerateFallbackPhysicsShape: 1
  alphaUsage: 1
  alphaIsTransparency: 1
  spriteTessellationMethod: 0
  spriteTessellationDetail: -1
  spriteGeometrySubdivision: -1
  textureType: 2
  textureShape: 1
  singleChannelComponent: 0
  flipbookRows: 1
  flipbookColumns: 1
  maxTextureSizeSet: 0
  compressionQualitySet: 0
  textureFormatSet: 0
  ignorePngGamma: 0
  applyGammaDecoding: 1
  swizzle: 50462976
  cookieLightType: 2
  platformSettings:
  - serializedVersion: 4
    buildTarget: DefaultTexturePlatform
    maxTextureSize: 2048
    resizeAlgorithm: 0
    textureFormat: -1
    textureCompression: 0
    compressionQuality: 50
    crunchedCompression: 0
    allowsAlphaSplitting: 0
    overridden: 0
    ignorePlatformSupport: 0
    androidETC2FallbackOverride: 0
    forceMaximumCompressionQuality_BC6H_BC7: 0
  - serializedVersion: 4
    buildTarget: Standalone
    maxTextureSize: 2048
    resizeAlgorithm: 0
    textureFormat: -1
    textureCompression: 0
    compressionQuality: 50
    crunchedCompression: 0
    allowsAlphaSplitting: 0
    overridden: 0
    ignorePlatformSupport: 0
    androidETC2FallbackOverride: 0
    forceMaximumCompressionQuality_BC6H_BC7: 0
  spriteSheet:
    serializedVersion: 2
    sprites: []
    outline: []
    customData: 
    physicsShape: []
    bones: []
    spriteID: 
    internalID: 0
    vertices: []
    indices: 
    edges: []
    weights: []
    secondaryTextures: []
    spriteCustomMetadata:
      entries: []
    nameFileIdTable: {{}}
  mipmapLimitGroupName: 
  pSDRemoveMatte: 0
  userData: 
  assetBundleName: 
  assetBundleVariant: 
  script: {{fileID: 21037, guid: 0000000000000000e000000000000000, type: 0}}
"""


def write_meta(path, folder=False):
    """A .meta with a GUID derived from the package-relative path, so regenerating is stable.
    PNG metas carry a full texture importer block: packages installed from git are read-only, so Unity cannot
    write a missing block back and the icon would not load as a Texture2D (Add Component then fails)."""
    meta = path + ".meta"
    if os.path.exists(meta):
        return
    rel = os.path.relpath(path, os.path.join(ROOT, "Packages")).replace(os.sep, "/")
    guid = hashlib.md5(rel.encode()).hexdigest()
    with open(meta, "w", newline="\n") as f:
        f.write(FOLDER_META.format(guid=guid) if folder else PNG_META.format(guid=guid))


def path_for(package, name):
    return os.path.join(ROOT, "Packages", package, "Editor", "Icons", name + ".png")


def main():
    check = "--check" in sys.argv
    missing = []
    for package, name, silhouette, glyph in ICONS:
        p = path_for(package, name)
        if check:
            if not os.path.exists(p):
                missing.append(p)
            continue
        os.makedirs(os.path.dirname(p), exist_ok=True)
        draw(silhouette, glyph).save(p, optimize=True)
        write_meta(os.path.dirname(p), folder=True)
        write_meta(p)
        print("wrote", os.path.relpath(p, ROOT))
    if missing:
        print("missing icons:\n  " + "\n  ".join(missing))
        sys.exit(1)


if __name__ == "__main__":
    main()
