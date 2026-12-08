#!/usr/bin/env python3
"""Build the VKM Engine logo set in assets/logo/ from the traced outlines: the monogram (polys.json) and the wordmark (word_smooth.json).

Run it again to write its three SVGs and five PNGs, each byte for byte as the file in assets/logo/. The other files there are not made by this script.
"""
import json, os, cairosvg

HERE = os.path.dirname(os.path.abspath(__file__))
LOGO = os.path.join(os.path.dirname(os.path.dirname(HERE)), "assets", "logo")

INK   = "#141414"   # for light backgrounds
PAPER = "#FFFFFF"   # for dark backgrounds

mono = json.load(open(os.path.join(HERE, "polys.json"), encoding="utf-8"))        # {U,K,M} -> [[x,y],...], the monogram's straight-edged outlines
word = json.load(open(os.path.join(HERE, "word_smooth.json"), encoding="utf-8"))  # ["M..C..Z", ...], the wordmark's letters as Bezier paths

# Centers the monogram over the wordmark in the full lockup.
LOCKUP_MONOGRAM_SHIFT = 13.92

# Moves everything so that its smallest corner is near (20, 20).
OFFX, OFFY = 435.0, 42.0
import re
def shift_poly(p):  return [[round(x - OFFX, 1), round(y - OFFY, 1)] for x, y in p]
def shift_d(d):     # move every coordinate pair in a Bezier 'd' string
    return re.sub(r'(-?\d+\.?\d*),(-?\d+\.?\d*)',
                  lambda mo: f'{round(float(mo.group(1))-OFFX,2)},{round(float(mo.group(2))-OFFY,2)}', d)
mono_s = {k: shift_poly(v) for k, v in mono.items()}
word_s = [shift_d(d) for d in word]

def bbox_poly(polys):
    xs = [x for p in polys for x, y in p]; ys = [y for p in polys for x, y in p]
    return min(xs), min(ys), max(xs), max(ys)
def bbox_d(ds):     # a rough box around every coordinate pair in the 'd' strings
    pts = [(float(a), float(b)) for d in ds for a, b in re.findall(r'(-?\d+\.?\d*),(-?\d+\.?\d*)', d)]
    xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
    return min(xs), min(ys), max(xs), max(ys)

def path(p):
    return '<path d="M ' + ' L '.join(f'{x},{y}' for x, y in p) + ' Z"/>'

mono_paths = ''.join(path(mono_s[k]) for k in ('U', 'K', 'M'))
word_paths = '<path fill-rule="evenodd" d="' + ''.join(word_s) + '"/>'

def svg(viewbox, body, fill):
    vb = ' '.join(f'{v:g}' for v in viewbox)
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{vb}" '
            f'shape-rendering="geometricPrecision">\n'
            f'  <g fill="{fill}" fill-rule="evenodd">{body}</g>\n</svg>\n')

# The monogram alone, centered in a square viewBox.
mx0, my0, mx1, my1 = bbox_poly(list(mono_s.values()))
side = max(mx1 - mx0, my1 - my0) * 1.16
cx, cy = (mx0 + mx1) / 2, (my0 + my1) / 2
mono_vb = (round(cx - side/2, 1), round(cy - side/2, 1), round(side, 1), round(side, 1))

# The full lockup: the monogram and the wordmark.
wx0, wy0, wx1, wy1 = bbox_d(word_s)
fx0, fy0, fx1, fy1 = min(mx0, wx0), min(my0, wy0), max(mx1, wx1), max(my1, wy1)
pad = 18
full_vb = (round(fx0 - pad, 1), round(fy0 - pad, 1),
           round(fx1 - fx0 + 2*pad, 1), round(fy1 - fy0 + 2*pad, 1))

lockup_paths = f'<g transform="translate({LOCKUP_MONOGRAM_SHIFT:g},0)">{mono_paths}</g>' + word_paths

files = {
    "vkm_engine_logo.svg":       svg(full_vb, lockup_paths, INK),    # the full lockup, for a light background
    "vkm_engine_logo_mono.svg":  svg(full_vb, lockup_paths, PAPER),  # the full lockup, for a dark background
    "vkm_engine_logo_small.svg": svg(mono_vb, mono_paths,              INK),    # the monogram, for a light background
}
hdr = {
    "vkm_engine_logo.svg":       "<!-- VKM Engine logo - full lockup (monogram + VKM ENGINE). Ink #141414 for light backgrounds. -->\n",
    "vkm_engine_logo_mono.svg":  "<!-- VKM Engine logo - full lockup reversed (white). For dark backgrounds. -->\n",
    "vkm_engine_logo_small.svg": "<!-- VKM Engine logo - small (VKM monogram only), straight-line vector. Ink #141414 for light backgrounds. -->\n",
}
for name, content in files.items():
    content = '<?xml version="1.0" encoding="UTF-8"?>\n' + hdr[name] + content
    open(os.path.join(LOGO, name), "w", encoding="utf-8", newline="\n").write(content)
    print("wrote", name)

# Written only to make the PNG of the menu bar's mark.
mark_svg = svg(mono_vb, mono_paths, PAPER)
open(os.path.join(HERE, "_mark_white.svg"), "w", encoding="utf-8").write(mark_svg)

# A round badge, written only to make the PNG of the window's icon.
bcx, bcy = (mx0 + mx1) / 2, (my0 + my1) / 2
r = max(mx1 - mx0, my1 - my0) * 0.80
badge = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{bcx-r:g} {bcy-r:g} {2*r:g} {2*r:g}" '
         f'shape-rendering="geometricPrecision">\n'
         f'  <circle cx="{bcx:g}" cy="{bcy:g}" r="{r:g}" fill="{INK}"/>\n'
         f'  <g fill="{PAPER}" fill-rule="evenodd">{mono_paths}</g>\n</svg>\n')
open(os.path.join(HERE, "_badge.svg"), "w", encoding="utf-8").write(badge)

def png(src, out, **kw):
    cairosvg.svg2png(url=os.path.join(LOGO if not src.startswith("_") else HERE, src),
                     write_to=os.path.join(LOGO, out), **kw)
    print("wrote", out)

png("vkm_engine_logo.svg",       "vkm_engine_logo.png",       output_width=1200)
png("vkm_engine_logo_mono.svg",  "vkm_engine_logo_mono.png",  output_width=1200)
png("vkm_engine_logo_small.svg", "vkm_engine_logo_small.png", output_width=512, output_height=512)
cairosvg.svg2png(url=os.path.join(HERE, "_mark_white.svg"),
                 write_to=os.path.join(LOGO, "vkm_engine_mark.png"),
                 output_width=128, output_height=128)
print("wrote vkm_engine_mark.png")
cairosvg.svg2png(url=os.path.join(HERE, "_badge.svg"),
                 write_to=os.path.join(LOGO, "vkm_engine_icon.png"),
                 output_width=256, output_height=256)
print("wrote vkm_engine_icon.png")
print("done")
