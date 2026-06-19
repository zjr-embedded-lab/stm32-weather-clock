#!/usr/bin/env python3
import argparse
from pathlib import Path

from PIL import Image


def c_ident(name):
    out = []
    for ch in name:
        if ch.isalnum() or ch == "_":
            out.append(ch)
        else:
            out.append("_")
    ident = "".join(out)
    if ident and ident[0].isdigit():
        ident = "_" + ident
    return ident


def rgb565_swapped_bytes(r, g, b):
    value = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return value & 0xFF, (value >> 8) & 0xFF


def parse_hex_color(text):
    value = text.strip()
    if value.startswith("#"):
        value = value[1:]
    if value.lower().startswith("0x"):
        value = value[2:]
    if len(value) != 6:
        raise ValueError("color must be RRGGBB, for example 0D1520")
    return tuple(int(value[i:i + 2], 16) for i in (0, 2, 4))


def key_white_pixel(r, g, b, threshold):
    return r >= threshold and g >= threshold and b >= threshold


def convert(input_path, output_path, symbol, width, height,
            key_white=False, key_threshold=235, matte=(0x0D, 0x15, 0x20)):
    img = Image.open(input_path).convert("RGB")
    if width and height:
        img = img.resize((width, height), Image.Resampling.LANCZOS)

    w, h = img.size
    data = []
    for r, g, b in img.getdata():
        if key_white and key_white_pixel(r, g, b, key_threshold):
            r, g, b = matte
        lo, hi = rgb565_swapped_bytes(r, g, b)
        data.append(lo)
        data.append(hi)

    array_name = f"gImage_{symbol}"
    with open(output_path, "w", encoding="utf-8", newline="\n") as f:
        f.write('#include "image.h"\n\n')
        f.write(f"static const unsigned char {array_name}[{len(data)}] = {{\n")
        for i in range(0, len(data), 16):
            row = data[i:i + 16]
            f.write(",".join(f"0X{x:02X}" for x in row))
            f.write(",\n")
        f.write("};\n\n")
        f.write(f"const image_t {symbol} =\n")
        f.write("{\n")
        f.write(f"    .width = {w},\n")
        f.write(f"    .height = {h},\n")
        f.write(f"    .data = {array_name},\n")
        f.write("};\n")


def main():
    parser = argparse.ArgumentParser(description="Convert PNG/JPG to project RGB565 image_t C file.")
    parser.add_argument("input", help="Input PNG/JPG file")
    parser.add_argument("output", help="Output .c file")
    parser.add_argument("--symbol", help="C symbol name, for example bg_watch")
    parser.add_argument("--width", type=int, default=0, help="Resize width")
    parser.add_argument("--height", type=int, default=0, help="Resize height")
    parser.add_argument("--key-white", action="store_true",
                        help="Replace near-white pixels with the matte color")
    parser.add_argument("--key-threshold", type=int, default=235,
                        help="White key threshold, 0-255. Higher removes less.")
    parser.add_argument("--matte", default="0D1520",
                        help="Replacement matte color as RRGGBB, default 0D1520")
    args = parser.parse_args()

    input_path = Path(args.input)
    output_path = Path(args.output)
    symbol = c_ident(args.symbol or input_path.stem)
    convert(input_path, output_path, symbol, args.width, args.height,
            key_white=args.key_white,
            key_threshold=args.key_threshold,
            matte=parse_hex_color(args.matte))


if __name__ == "__main__":
    main()
