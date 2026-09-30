#!/usr/bin/env python3
"""
GIF/Video to VPG Converter
VPG format: Custom animation format with JPEG-compressed frames
Structure:
  - Header: magic(4) + size(4) + itemNum(4) + fps(8bit) + height(12bit) + width(12bit)
  - Item table: offset(4) + size(4) for each frame
  - Frame data: JPEG compressed images
"""

import sys
import os
import struct
from io import BytesIO
from PIL import Image

try:
    from moviepy.editor import VideoFileClip
    HAS_MOVIEPY = True
except ImportError:
    HAS_MOVIEPY = False

def create_vpg_from_gif(gif_path: str, output_vpg_path: str, fps: int = 10, jpeg_quality: int = 75) -> int:
    """Convert GIF to VPG format"""
    if not os.path.exists(gif_path):
        print(f"Error: file not found: {gif_path}")
        return -1

    # Open GIF
    try:
        gif_img = Image.open(gif_path)
    except Exception as e:
        print(f"Error: cannot open GIF: {e}")
        return -1

    # Get dimensions
    width, height = gif_img.size
    print(f"GIF: {width}x{height}")

    # Extract frames
    frames = []
    try:
        while True:
            # Convert frame to RGB
            frame = gif_img.convert('RGB')
            frames.append(frame.copy())
            gif_img.seek(gif_img.tell() + 1)
    except EOFError:
        pass

    if len(frames) == 0:
        print("Error: no frames found")
        return -1

    # Use provided fps or estimate from GIF
    try:
        gif_duration = gif_img.info.get('duration', 100)
        estimated_fps = 1000 // gif_duration
        if fps <= 0:
            fps = estimated_fps
    except:
        fps = 10

    print(f"Frames: {len(frames)}, FPS: {fps}")

    # Build VPG data
    # Header: magic(4) + size(4) + itemNum(4) + fps_height_width(4)
    header_size = 16
    # Item table: 8 bytes per frame
    item_table_size = len(frames) * 8

    # Compress frames to JPEG
    jpeg_datas = []
    for i, frame in enumerate(frames):
        # Save as JPEG to bytes using BytesIO
        jpeg_buf = BytesIO()
        frame.save(jpeg_buf, format='JPEG', quality=jpeg_quality)
        jpeg_data = jpeg_buf.getvalue()
        jpeg_datas.append(jpeg_data)
        if i % 10 == 0:
            print(f"  Frame {i}: {len(jpeg_data)} bytes")

    # Calculate offsets
    data_start = header_size + item_table_size
    offsets = []
    sizes = []
    current_offset = data_start
    for jpeg_data in jpeg_datas:
        offsets.append(current_offset)
        sizes.append(len(jpeg_data))
        current_offset += len(jpeg_data)

    total_size = current_offset

    # Build header
    # Pack fps, height, width into 32-bit
    # fps: 8 bits, height: 12 bits, width: 12 bits
    fps_hw = (fps & 0xFF) | ((height & 0xFFF) << 8) | ((width & 0xFFF) << 20)

    header = struct.pack('<IIII',
        0xAABBCCDD,  # magic
        total_size,  # size
        len(frames), # itemNum
        fps_hw       # fps/height/width packed
    )

    # Build item table
    item_table = b''
    for offset, size in zip(offsets, sizes):
        item_table += struct.pack('<II', offset, size)

    # Write VPG file
    with open(output_vpg_path, 'wb') as f:
        f.write(header)
        f.write(item_table)
        for jpeg_data in jpeg_datas:
            f.write(jpeg_data)

    print(f"VPG created: {output_vpg_path} ({total_size/1024:.2f} KB)")
    return total_size

def create_vpg_from_video(video_path: str, output_vpg_path: str, fps: int = 10, jpeg_quality: int = 75) -> int:
    """Convert video to VPG format (requires moviepy)"""
    if not HAS_MOVIEPY:
        print("Error: moviepy not installed. Install with: pip install moviepy")
        return -1

    if not os.path.exists(video_path):
        print(f"Error: file not found: {video_path}")
        return -1

    clip = VideoFileClip(video_path)
    width, height = clip.size
    duration = clip.duration

    print(f"Video: {width}x{height}, {duration}s")

    # Extract frames at specified fps
    frames = []
    for t in range(0, int(duration * fps)):
        frame_time = t / fps
        frame = clip.get_frame(frame_time)
        img = Image.fromarray(frame)
        frames.append(img)

    clip.close()

    if len(frames) == 0:
        print("Error: no frames extracted")
        return -1

    print(f"Frames: {len(frames)}")

    # Same process as GIF
    header_size = 16
    item_table_size = len(frames) * 8

    jpeg_datas = []
    for i, frame in enumerate(frames):
        jpeg_buf = []
        frame.save(jpeg_buf, format='JPEG', quality=jpeg_quality)
        jpeg_data = bytes(jpeg_buf)
        jpeg_datas.append(jpeg_data)

    data_start = header_size + item_table_size
    offsets = []
    sizes = []
    current_offset = data_start
    for jpeg_data in jpeg_datas:
        offsets.append(current_offset)
        sizes.append(len(jpeg_data))
        current_offset += len(jpeg_data)

    total_size = current_offset

    fps_hw = (fps & 0xFF) | ((height & 0xFFF) << 8) | ((width & 0xFFF) << 20)

    header = struct.pack('<IIII', 0xAABBCCDD, total_size, len(frames), fps_hw)

    item_table = b''
    for offset, size in zip(offsets, sizes):
        item_table += struct.pack('<II', offset, size)

    with open(output_vpg_path, 'wb') as f:
        f.write(header)
        f.write(item_table)
        for jpeg_data in jpeg_datas:
            f.write(jpeg_data)

    print(f"VPG created: {output_vpg_path} ({total_size/1024:.2f} KB)")
    return total_size

def vpg_to_c_array(vpg_path: str, output_c_path: str, var_name: str) -> int:
    """Convert VPG file to C array for LVGL"""
    if not os.path.exists(vpg_path):
        print(f"Error: file not found: {vpg_path}")
        return -1

    with open(vpg_path, 'rb') as f:
        vpg_data = f.read()

    # Parse header to get dimensions
    magic, size, itemNum, fps_hw = struct.unpack('<IIII', vpg_data[:16])
    if magic != 0xAABBCCDD:
        print(f"Error: invalid VPG magic")
        return -1

    fps = fps_hw & 0xFF
    height = (fps_hw >> 8) & 0xFFF
    width = (fps_hw >> 20) & 0xFFF

    print(f"VPG: {width}x{height}, {itemNum} frames, {fps} fps, {len(vpg_data)} bytes")

    # Build C file
    lines = []
    lines.append("/*")
    lines.append(f" * LVGL VPG Animation: {var_name}")
    lines.append(f" * Original: {os.path.basename(vpg_path)}")
    lines.append(f" * Size: {width}x{height}, {itemNum} frames, {fps} fps")
    lines.append(" */")
    lines.append("")
    lines.append("#if defined(LV_LVGL_H_INCLUDE_SIMPLE)")
    lines.append("#include \"lvgl.h\"")
    lines.append("#elif defined(LV_BUILD_TEST)")
    lines.append("#include \"../lvgl.h\"")
    lines.append("#else")
    lines.append("#include \"lvgl.h\"")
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

    # Data bytes
    for i in range(len(vpg_data)):
        if i % 16 == 0:
            lines.append("")
            lines.append("    ")
        byte = vpg_data[i]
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

    content = "\n".join(lines)
    with open(output_c_path, 'w', encoding='utf-8') as f:
        f.write(content)

    print(f"C file generated: {output_c_path} ({len(vpg_data)/1024:.2f} KB)")
    return len(vpg_data)

def gif_to_vpg_c(gif_path: str, output_c_path: str, var_name: str, fps: int = 10, jpeg_quality: int = 75):
    """One-step conversion: GIF -> VPG -> C array"""
    # Create temp VPG file
    temp_vpg = output_c_path.replace('.c', '.vpg')

    # Convert GIF to VPG
    result = create_vpg_from_gif(gif_path, temp_vpg, fps, jpeg_quality)
    if result <= 0:
        return result

    # Convert VPG to C
    result = vpg_to_c_array(temp_vpg, output_c_path, var_name)

    # Clean up temp file
    # os.remove(temp_vpg)  # Keep for debugging

    return result


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage:")
        print("  gif_to_vpg.py <gif_path> <output.c> [var_name] [fps] [jpeg_quality]")
        print("  gif_to_vpg.py <video_path> <output.c> [var_name] [fps] [jpeg_quality]")
        print("  gif_to_vpg.py <vpg_path> <output.c> [var_name]       (input already .vpg: vpg -> C only)")
        print("\nExamples:")
        print("  python gif_to_vpg.py angry.gif gif_angry.c gif_angry 10 75")
        print("  python gif_to_vpg.py idle.gif gif_idle.c gif_idle 15 70")
        print("  python gif_to_vpg.py boot.vpg firmware/zuowei_v2/mz95-v1.0/boot_vpg.c boot_vpg")
        print("\nJPEG quality: 1-100, default 75. Lower = smaller file, lower quality")
        sys.exit(1)

    gif_path = sys.argv[1]
    output_c_path = sys.argv[2]
    var_name = sys.argv[3] if len(sys.argv) >= 4 else os.path.splitext(os.path.basename(output_c_path))[0]
    fps = int(sys.argv[4]) if len(sys.argv) >= 5 else 10
    jpeg_quality = int(sys.argv[5]) if len(sys.argv) >= 6 else 75

    # Check if it's a video or GIF
    ext = os.path.splitext(gif_path)[1].lower()
    if ext == '.vpg':
        # Already a .vpg: skip transcoding, only emit the C array
        vpg_to_c_array(gif_path, output_c_path, var_name)
    elif ext in ['.mp4', '.avi', '.mov', '.mkv', '.webm']:
        create_vpg_from_video(gif_path, output_c_path.replace('.c', '.vpg'), fps, jpeg_quality)
        vpg_to_c_array(output_c_path.replace('.c', '.vpg'), output_c_path, var_name)
    else:
        gif_to_vpg_c(gif_path, output_c_path, var_name, fps, jpeg_quality)