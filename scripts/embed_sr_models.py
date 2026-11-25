"""根据 sdkconfig 生成供固件嵌入的 ESP-SR 模型包。"""

from __future__ import annotations

import argparse
import shutil
import sys
from pathlib import Path


def main() -> None:
    """复制已启用的 WakeNet 模型并生成 srmodels.bin。"""
    parser = argparse.ArgumentParser(description="生成固件内嵌的 ESP-SR WakeNet 模型")
    parser.add_argument("--sdkconfig", required=True, type=Path)
    parser.add_argument("--esp-sr", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()

    enabled_models = []
    with args.sdkconfig.open("r", encoding="utf-8-sig") as sdkconfig:
        for line in sdkconfig:
            option, separator, value = line.strip().partition("=")
            if separator and value == "y" and option.startswith("CONFIG_SR_WN_"):
                model_name = option.removeprefix("CONFIG_SR_WN_").lower()
                if model_name.endswith("_multi"):
                    model_name = model_name[:-6]
                enabled_models.append(model_name)

    if not enabled_models:
        raise RuntimeError("sdkconfig 未启用任何 ESP-SR WakeNet 模型")

    model_root = args.esp_sr / "model" / "wakenet_model"
    output_dir = args.output.parent
    if output_dir.exists():
        shutil.rmtree(output_dir)
    output_dir.mkdir(parents=True)

    for model_name in enabled_models:
        source = model_root / model_name
        if not source.is_dir():
            raise FileNotFoundError(f"ESP-SR 模型目录不存在: {source}")
        shutil.copytree(source, output_dir / model_name)

    sys.path.insert(0, str(args.esp_sr / "model"))
    from pack_model import pack_models

    pack_models(str(output_dir), args.output.name)


if __name__ == "__main__":
    main()
