#!/bin/sh
# Fetch the dependencies into deps/, at the versions tested.
#   tools/get_deps.sh           everything but JieLi's toolchain
#   tools/get_deps.sh --jieli   also JieLi's toolchain (make fm1, make firmware; Docker on macOS)
set -e
cd "$(dirname "$0")/.."
mkdir -p deps

clone() {   # dir url ref
    [ -d "deps/$1/.git" ] || git clone -q "$2" "deps/$1"
    git -C "deps/$1" checkout -q "$3"
}
get() {     # file url sha256
    [ -f "$1" ] || curl -fsSL -o "$1" "$2"
    echo "$3  $1" | shasum -a 256 -c --quiet
}

clone Z80 https://github.com/redcode/Z80.git ec037b0e3bbdd5342f99936e407e19d8eafe71a9
clone fm1-dock https://github.com/joakimeriksson/fm1-dock.git v1.0.1
clone fm1-emu https://github.com/joakimeriksson/fm1-emu.git 3e94cf0170479ca49b8d6a2228c84d41cfb4cf0f

mkdir -p deps/fm1-dock-release deps/fm1-emu-web deps/fm1-emu-bin deps/ac79-sdk/cpu/wl82/tools/cfg
get deps/fm1-dock-release/fm1-dock-1.0.1.fwsc \
    https://github.com/joakimeriksson/fm1-dock/releases/download/v1.0.1/fm1-dock-1.0.1.fwsc \
    3c3a6afd47af11de3b654bcb3a4a1bb2ed95159835da036e8f4f7c84c00616d1
get deps/fm1-emu-web/fm1_web.wasm "https://joakimeriksson.github.io/fm1-emu/fm1_web.wasm?v=3e94cf0" \
    77218ba7187bccecdd94731a10dc54128194336678a026ebdf71d62e86f27880
if [ "$(uname -s)-$(uname -m)" = Darwin-arm64 ]; then   # fm1-live (make emu, make fw-emu): macOS arm64 only here
    get deps/fm1-emu-bin/fm1-emu.tar.gz \
        https://github.com/joakimeriksson/fm1-emu/releases/download/v0.5.1/fm1-emu-0.5.1-macos-arm64.tar.gz \
        b5df55e1450210ae88be4ddfa903e608fa495a58bf72775d30047308e48b9895
    tar -xzf deps/fm1-emu-bin/fm1-emu.tar.gz -C deps/fm1-emu-bin
fi

SDK=https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK/raw/AC79NN_SDK_V1.2.1_2023-12-13/cpu/wl82/tools
T=deps/ac79-sdk/cpu/wl82/tools
get $T/uboot.boot $SDK/uboot.boot 4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4
get $T/cfg_tool.bin $SDK/cfg_tool.bin 276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b
get $T/cfg/eq_cfg_hw.bin $SDK/cfg/eq_cfg_hw.bin 41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d

if [ "$1" = --jieli ]; then
    fw/tools/get_toolchain.sh "$PWD/deps/jieli"
fi
echo "deps/: ok"
