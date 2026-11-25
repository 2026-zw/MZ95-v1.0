#!/usr/bin/env python3
import subprocess
import sys
import csv
import os
import argparse
import shutil
from datetime import datetime

# ================= 配置区域 =================
CHIP = "esp32s3"
# mz73-s3-sm 分区（已切换为 16m_modify.csv 使用七牛服务器，非 NERTC）
DEFAULT_PARTITION_TABLE = "partitions/v2/16m_modify.csv"
PART_TBL = "build/partition_table/partition-table.bin"
BOOTLOADER = "build/bootloader/bootloader.bin"
OUT = "build/merged-bin.bin"
BLUFI_APP_DIR = "third_party/blufi_app"
BLUFI_BIN = "third_party/blufi_app/bin/blufi_app.bin"
IDF_PATH = os.environ.get("IDF_PATH", "D:\\ESP32\\esp-idf\\Espressif\\frameworks\\esp-idf-v5.4.1")
# ===========================================

parser = argparse.ArgumentParser(description="ESP32-S3 create merged-bin")
parser.add_argument("-v", "--version", required=True, help="input your version like 1.0.0")
parser.add_argument("-c", "--clean", action="store_true", required=False, help="执行清理操作")
parser.add_argument("--skip-blufi", action="store_true", help="不打包 BLUFI 蓝牙配网固件")
args = parser.parse_args()

# 分区名 -> 本地文件名
FILE_MAP = {
    "ota_0": "build/xiaozhi.bin",
    "blufi": BLUFI_BIN,
    "assets": "build/generated_assets.bin",
}


def build_blufi_if_needed():
    """如果 BLUFI bin 不存在，自动编译它"""
    if os.path.exists(BLUFI_BIN):
        print(f"BLUFI firmware already exists: {BLUFI_BIN}")
        return

    print(f"\n[BLUFI] Firmware not found, building from {BLUFI_APP_DIR}...")
    blufi_build_dir = os.path.join(BLUFI_APP_DIR, "build")

    # 设置 IDF_PATH
    env = os.environ.copy()
    env["IDF_PATH"] = IDF_PATH

    # idf.py build
    build_cmd = f'idf.py -B "{blufi_build_dir}" -DIDF_TARGET={CHIP} build'
    print(f"[BLUFI] Running: {build_cmd}")
    result = subprocess.run(build_cmd, shell=True, cwd=BLUFI_APP_DIR, env=env)
    if result.returncode != 0:
        print(f"[BLUFI] Build failed with exit code {result.returncode}")
        sys.exit(1)

    # 复制生成的 bin 到 bin/ 目录
    src_bin = os.path.join(blufi_build_dir, "blufi_app.bin")
    if not os.path.exists(src_bin):
        print(f"[BLUFI] Error: build output not found at {src_bin}")
        sys.exit(1)

    os.makedirs(os.path.dirname(BLUFI_BIN), exist_ok=True)
    shutil.copy2(src_bin, BLUFI_BIN)
    print(f"[BLUFI] Built and copied to {BLUFI_BIN}\n")


# 自动编译 BLUFI（如果还没有），除非指定了 --skip-blufi
if not args.skip_blufi:
    # 新分区 16m_modify.csv 无 blufi 分区，自动跳过以适配七牛版本
    try:
        with open(DEFAULT_PARTITION_TABLE, "r") as _pt:
            _has_blufi = any("blufi" in l for l in _pt)
    except Exception:
        _has_blufi = False
    if not _has_blufi:
        FILE_MAP.pop("blufi", None)
        print("[BLUFI] Partition has no blufi entry (qiniu/16m_modify), skipping\n")
    else:
        build_blufi_if_needed()
else:
    # 跳过 BLUFI：从 FILE_MAP 中移除
    FILE_MAP.pop("blufi", None)
    print("[BLUFI] Skipping BLUFI firmware (--skip-blufi)\n")

# 兼容 16m_modify.csv 的 assets1 分区：若旧 FILE_MAP 指向 assets 但表内只有 assets1，且无 generated_assets.bin，则自动移除
if "assets" in FILE_MAP and not os.path.exists(FILE_MAP["assets"]):
    # 尝试适配 assets1 -> build assets 分区实际可能为空，直接跳过不打包
    FILE_MAP.pop("assets", None)
    print("[ASSETS] build/generated_assets.bin not found, skipping assets partition\n")
# 若分区表为 assets1 且存在对应文件，也可打包（当前构建未生成则跳过）

# 自动打包 config.bin（如果存在）
if os.path.exists("config.bin"):
    FILE_MAP["custom"] = "config.bin"
    print("[CONFIG] Including config.bin in merged package\n")
else:
    # config.bin 不存在则自动构建
    print("[CONFIG] config.bin not found, auto-building...")
    if not os.path.exists("local_config"):
        os.makedirs("local_config")
    shutil.copy("create_local_config/config.json.s3", "local_config/config.json")
    # 从分区表获取 custom 分区大小
    config_size = None
    try:
        with open(DEFAULT_PARTITION_TABLE, "r") as csvfile:
            reader = csv.reader(csvfile)
            for row in reader:
                if len(row) >= 5 and row[0].strip() == "custom":
                    config_size = str(int(row[4].strip(), 16))
                    break
    except Exception:
        config_size = "0x20000"  # 默认 128KB
    build_cmd = f"python create_local_config/spiffsgen.py {config_size} local_config config.bin"
    print(f"[CONFIG] Running: {build_cmd}")
    result = subprocess.run(build_cmd, shell=True)
    if result.returncode != 0:
        print("Error: Failed to build config.bin")
        sys.exit(1)
    FILE_MAP["custom"] = "config.bin"
    print("[CONFIG] config.bin built and included in merged package\n")
    # 还原 local_config/config.json（如果是自动复制的）
    try:
        subprocess.run("git checkout local_config/config.json", shell=True, check=False)
    except Exception:
        pass

# 检查文件是否存在
for name, fname in FILE_MAP.items():
    if not os.path.exists(fname):
        print(f"Error: File for partition '{name}' not found: {fname}")
        sys.exit(1)

# 1. 读取分区表
try:
    with open(DEFAULT_PARTITION_TABLE, "r") as csvfile:
        reader = csv.reader(csvfile)
        entries = {}
        for row in reader:
            if not row or row[0].startswith("#"):
                continue
            # 确保行有足够的列，防止崩溃
            if len(row) < 6: continue
            name, typ, sub, offset, size, flags = row
            entries[name.strip()] = {
                "Type": typ.strip(),
                "SubType": sub.strip(),
                "Offset": offset.strip(),
                "Size": size.strip(),
                "Flags": flags.strip(),
            }
except Exception as e:
    print(f"Error parsing partition table: {e}")
    sys.exit(1)

# 打印分区表信息
for name, entry in entries.items():
    print(f"Partition '{name}': Offset={entry['Offset']} Size={entry['Size']}")

# 2. 拼命令
# 修复点：在列表开头加上 "--chip", CHIP
cmd_args = ["--chip", CHIP, "merge_bin", "-o", OUT,
            "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB",
            "0x0000", BOOTLOADER,
            "0x8000", PART_TBL]

for name, fname in FILE_MAP.items():
    if name in entries:
        off = int(entries[name]["Offset"], 16)
        cmd_args += [hex(off), fname]
    else:
        print(f"Warning: Partition '{name}' not found in partition table, skipping.")
# 3. 寻找 esptool 可执行文件
esptool_path = None

# 策略 A: 优先尝试从 ESP-IDF 安装目录查找 (最稳妥)
# 这种方法能确保使用的是 IDF 内部集成的、版本正确的 esptool
idf_path = os.environ.get("IDF_PATH")
if idf_path:
    # 尝试找 esptool.exe (Windows) 或 esptool.py (Linux/Mac/IDF内部)
    candidates = [
        os.path.join(idf_path, "components", "esptool_py", "esptool", "esptool.py"), # IDF v5.x 常见路径
        os.path.join(idf_path, "components", "esptool", "esptool.py"),
    ]
    for candidate in candidates:
        if os.path.exists(candidate):
            esptool_path = candidate
            print(f"Found esptool in IDF_PATH: {esptool_path}")
            break

# 策略 B: 如果不在 IDF 路径下，尝试在系统 PATH 中查找
if not esptool_path:
    esptool_path = shutil.which('esptool.exe') or shutil.which('esptool.py') or shutil.which('esptool')

if esptool_path is None:
    raise SystemExit('Error: esptool not found in PATH or IDF_PATH. Please check your ESP-IDF environment.')

# 构造最终执行命令
final_cmd = []
if esptool_path.lower().endswith('.py'):
    # 如果是 .py 脚本，需要用 python 解释器运行
    final_cmd = [sys.executable, esptool_path] + cmd_args
else:
    # 如果是 .exe 可执行文件，直接运行
    final_cmd = [esptool_path] + cmd_args

# 4. 执行并打印命令
print("Running command:", " ".join(final_cmd))
try:
    subprocess.check_call(final_cmd)
except subprocess.CalledProcessError as e:
    print(f"\nError: esptool execution failed with code {e.returncode}")
    sys.exit(1)

# 5. 整理文件
now_time = datetime.now()
ts = now_time.strftime("%y-%m-%d_%H-%M-%S")
dir_name = f"release_v{args.version}_{ts}"
build_root = "build"
os.makedirs(build_root, exist_ok=True)
target_path = os.path.join(build_root, dir_name)
os.makedirs(target_path)

ts_compact = now_time.strftime("%y%m%d%H%M%S")

# 复制 full bin
new_name = f"yunxin_v{args.version}_{ts_compact}_full.bin"
dst_path = os.path.join(target_path, new_name)
if not os.path.isfile(OUT):
    raise SystemExit(f"Source file missing: {OUT}")
shutil.copy2(OUT, dst_path)

# 复制 ota bin
new_name_ota = f"yunxin_v{args.version}_{ts_compact}_ota.bin"
dst_ota_path = os.path.join(target_path, new_name_ota)
if not os.path.isfile("build/xiaozhi.bin"):
    raise SystemExit(f"Source file missing: build/xiaozhi.bin")
shutil.copy2("build/xiaozhi.bin", dst_ota_path)

# 复制 elf
new_name_elf = f"yunxin_v{args.version}_{ts_compact}.elf"
dst_elf_path = os.path.join(target_path, new_name_elf)
if not os.path.isfile("build/xiaozhi.elf"):
    raise SystemExit(f"Source file missing: build/xiaozhi.elf")
shutil.copy2("build/xiaozhi.elf", dst_elf_path)

# 修复了原代码中打印集合的问题
print(f"\n[OK] 打包成功！\n文件存放在: {target_path}")