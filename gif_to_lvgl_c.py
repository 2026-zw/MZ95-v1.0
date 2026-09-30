#!/usr/bin/env python3
"""
GIF to LVGL C Array Converter
"""

import sys
import os

def gif_to_c_array(gif_path: str, output_c_path: str, var_name: str) -> int:
    if not os.path.exists(gif_path):
        print(f"Error: file not found: {gif_path}")
        return -1

    with open(gif_path, 'rb') as f:
        gif_data = f.read()

    if len(gif_data) < 6:
        print(f"Error: file too small")
        return -1

    header = gif_data[:6]
    if header not in (b'GIF87a', b'GIF89a'):
        print(f"Warning: header {header} may not be standard GIF")

    width = gif_data[6] | (gif_data[7] << 8)
    height = gif_data[8] | (gif_data[9] << 8)
    print(f"GIF: {width}x{height}, {len(gif_data)} bytes")

    # Build header
    lines = []
    lines.append(f"/*")
    lines.append(f" * LVGL GIF Image: {var_name}")
    lines.append(f" * Original: {os.path.basename(gif_path)}")
    lines.append(f" * Size: {width}x{height}")
    lines.append(f" */")
    lines.append("")
    lines.append("#if defined(LV_LVGL_H_INCLUDE_SIMPLE)")
    lines.append("#include \"lvgl.h\"")
    lines.append("#elif defined(LV_BUILD_TEST)")
    lines.append("#include \"../lvgl.h\"")
    lines.append("#else")
    lines.append("#include \"lvgl/lvgl.h\"")
    lines.append("#endif")
    lines.append("")
    lines.append("#ifndef LV_ATTRIBUTE_MEM_ALIGN")
    lines.append("#define LV_ATTRIBUTE_MEM_ALIGN")
    lines.append("#endif")
    lines.append("")
    lines.append(f"#ifndef LV_ATTRIBUTE_{var_name.upper()}")
    lines.append(f"#define LV_ATTRIBUTE_{var_name.upper()}")
    lines.append("#endif")
    lines.append("")
    lines.append("static const")
    lines.append(f"LV_ATTRIBUTE_MEM_ALIGN LV_ATTRIBUTE_LARGE_CONST LV_ATTRIBUTE_{var_name.upper()}")
    lines.append(f"uint8_t {var_name}_map[] = {{")

    # Build data bytes
    for i in range(len(gif_data)):
        if i % 16 == 0:
            lines.append("")
            lines.append("    ")
        byte = gif_data[i]
        lines[-1] += f"0x{byte:02x},"

    lines.append("")
    lines.append("};")
    lines.append("")
    lines.append(f"const lv_image_dsc_t {var_name} = {{")
    lines.append("    .header.magic = LV_IMAGE_HEADER_MAGIC,")
    lines.append("    .header.cf = LV_COLOR_FORMAT_RAW,")
    lines.append("    .header.flags = 0,")
    lines.append("    .header.w = 0,")
    lines.append("    .header.h = 0,")
    lines.append("    .header.stride = 0,")
    lines.append(f"    .data_size = sizeof({var_name}_map),")
    lines.append(f"    .data = {var_name}_map,")
    lines.append("};")
    lines.append("")

    # Write file
    content = "\n".join(lines)
    with open(output_c_path, 'w', encoding='utf-8') as f:
        f.write(content)

    print(f"Generated: {output_c_path} ({len(gif_data)/1024:.2f} KB)")
    return len(gif_data)


if __name__ == "__main__":
    if len(sys.argv) >= 3:
        gif_to_c_array(
            sys.argv[1],
            sys.argv[2],
            sys.argv[3] if len(sys.argv) >= 4 else os.path.splitext(os.path.basename(sys.argv[2]))[0]
        )