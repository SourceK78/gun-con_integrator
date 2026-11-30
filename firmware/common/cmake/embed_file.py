#!/usr/bin/env python3
"""ファイルを C の配列としてヘッダーに埋め込む。  embed_file.py <入力> <出力.h> <名前>"""
import sys

src, dst, name = sys.argv[1:4]
data = open(src, "rb").read()
with open(dst, "w") as f:
    f.write(f"// {src} から自動生成。編集しないこと\n#pragma once\n#include <stdint.h>\n\n")
    f.write(f"static const uint8_t {name}[] = {{\n")
    for i in range(0, len(data), 16):
        f.write("    " + ", ".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",\n")
    f.write("};\n")
    f.write(f"#define {name}_len {len(data)}u\n")
