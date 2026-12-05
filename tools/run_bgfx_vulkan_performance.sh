#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
forgecad_binary="$repo_root/forgecad-release/forgecad"
if [[ ! -x "$forgecad_binary" ]]; then
    printf '%s\n' 'Compilare ForgeCAD Release con il supporto bgfx/Vulkan prima dell’avvio.' >&2
    exit 1
fi

export FORGECAD_RENDERER="${FORGECAD_RENDERER:-bgfx-vulkan}"
exec powerprofilesctl launch --profile performance --appid it.forgecad.ForgeCAD \
    --reason 'Viewport 3D ForgeCAD con bgfx' \
    python3 "$repo_root/tools/with_nvidia_performance.py" "$forgecad_binary" "$@"
