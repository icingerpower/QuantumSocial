#!/bin/sh
# Optional English off-camera dialogue for Story Studio. No downloads at runtime.
set -eu
dest="${QS_STORY_VOICE_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/quantumsocial/story-voice}"
mkdir -p "$dest"
cd "$dest"
python3 -m venv --without-pip env
python3 -m pip --python env/bin/python install --only-binary=:all: kokoro-onnx==0.6.1
python3 -m pip --python env/bin/python install edge-tts
download_model() {
    curl -fsSL "https://github.com/thewh1teagle/kokoro-onnx/releases/download/model-files-v1.0/$1" -o "$1.part"
    printf '%s  %s\n' "$2" "$1.part" | sha256sum --check
    mv "$1.part" "$1"
}
download_model kokoro-v1.0.int8.onnx 6e742170d309016e5891a994e1ce1559c702a2ccd0075e67ef7157974f6406cb
download_model voices-v1.0.bin bca610b8308e8d99f32e6fe4197e7ec01679264efed0cac9140fe9c29f1fbf7d
