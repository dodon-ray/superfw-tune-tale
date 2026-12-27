#!/bin/sh
# SuperFW Music 播放器构建入口（转发到 mp3app/build_v077.sh）
# 用法：sh build.sh            # 工具链 arm-none-eabi-* 需在 PATH
#       ARM_PREFIX=/path/to/arm-none-eabi- sh build.sh
set -e
cd "$(dirname "$0")/mp3app"
exec sh build_v077.sh
