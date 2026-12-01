#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁间接：android/tests/vk/run.sh 默认档调用。
# 回放 DrawTexture：真实 VkRenderPass 附件动作，整面逐像素读回和 Khronos 同步校验。
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../.." && pwd)
if [ "$(uname -s)" = Darwin ]; then
    export S2A_VULKAN_CACHE="$repo/build/vulkan-cache"
    exec bash "$repo/tests/vulkan/run.sh" android/tests/vk/run.sh --draw-tex-core
fi
icd=
for f in /usr/share/vulkan/icd.d/lvp_icd.json /usr/share/vulkan/icd.d/lvp_icd.*.json "$HOME"/.local/share/vulkan/icd.d/lvp_icd*.json; do
    if [ -f "$f" ]; then icd=$f; break; fi
done
layer=
for d in /usr/share/vulkan/explicit_layer.d "$HOME"/.local/share/vulkan/explicit_layer.d; do
    if [ -f "$d/VkLayer_khronos_validation.json" ]; then layer=$d; break; fi
done
if [ -z "$icd" ] || [ -z "$layer" ]; then echo '【红】缺 lavapipe 或 validation layer' >&2; exit 2; fi
mkdir -p "$repo/build/vk-drawtex-tmp"
out=$(mktemp -d "$repo/build/vk-drawtex-tmp/run.XXXXXX")
trap 'rm -rf "$out"' EXIT
for shader in tri3.vert draw_tex_discard.frag; do
    "${GLSLC:-glslc}" --target-env=vulkan1.1 "$repo/android/tests/vk/shaders/$shader" -o "$out/$shader.spv"
done
rp="$repo/graphics/nvn/replay"
gfx="$repo/graphics/nvn/gfx"
cc -D_DEFAULT_SOURCE -D_POSIX_C_SOURCE=200809L -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -DS2A_ANDROID_VK_BACKEND_NVN_VK=1 -ffunction-sections -fdata-sections \
    -I "$repo/android/tests/vkhost" -I "$repo/graphics/nvn/third_party/vulkan-headers/include" \
    -I "$repo/graphics/nvn" -I "$repo/graphics/nvn/replay" -I "$repo/graphics/nvn/gfx/nvn" \
    -I "$repo/graphics/nvn/gfx/nvn/include" -I "$repo/android/native" -I "$repo/android/native/nvn" -I "$repo/android/native/direct" \
    -I "$gfx/tex" -I "$repo/runtime/include" \
    "$repo/android/tests/vk/t_replay_draw_tex.c" "$rp/rp_draw_tex.c" "$rp/rp_pass.c" "$rp/rp_res.c" "$rp/rp_state.c" "$rp/nvn_unimpl.c" \
    "$gfx/nvn/nvn_tex.c" "$gfx/nvn/nvn_dirty.c" "$gfx/tex/nvn_deswizzle.c" "$repo/android/native/capprobe/capprobe_host.c" \
    "$repo/android/native/nvn/backend_vulkan.c" "$repo/android/native/direct/vk_device.c" "$repo/android/native/direct/gs_path.c" \
    "$repo/android/native/nvn/nvn_vk_format.c" "$repo/graphics/nvn/gfx/nvn/nvn_fmt_expand.c" "$repo/android/native/nvn/nvn_vk_bcdec.c" \
    "$repo/android/native/nvn/nvn_vk_driver_cache.c" "$repo/android/native/direct/sha256.c" \
    "$repo/android/native/nvn/nvn_pipe_flight.c" "$repo/android/native/nvn/nvn_vk_pipe_once.c" \
    -Wl,--gc-sections -Wl,--wrap=nvn_gpu_caps_get -Wl,--wrap=vkCreateRenderPass -Wl,--wrap=vkGetDeviceProcAddr \
    -Wl,--wrap=vkAllocateDescriptorSets -Wl,--wrap=vkGetPhysicalDeviceFormatProperties \
    -Wl,--wrap=vkCreatePipelineCache -Wl,--wrap=vkGetPipelineCacheData \
    -Wl,--wrap=vkCreateGraphicsPipelines -Wl,--wrap=vkCreateComputePipelines -lvulkan -lpthread -lm -o "$out/test"
export VK_DRIVER_FILES=$icd VK_LAYER_PATH=$layer VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT
printf 'khronos_validation.validate_sync = true\nkhronos_validation.syncval_shader_accesses_heuristic = true\n' > "$out/vk_layer_settings.txt"
export VK_LAYER_SETTINGS_PATH="$out/vk_layer_settings.txt"
for arm in pos off neg withdraw; do
    rc=0
    timeout 180 "$out/test" "$arm" "$out" > "$out/$arm.log" 2>&1 || rc=$?
    if ! grep -q 'device: llvmpipe' "$out/$arm.log" || grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$out/$arm.log"; then
        cat "$out/$arm.log"
        echo "【红】回放 DrawTexture Vulkan 验证失败（${arm}）rc=$rc" >&2; exit 1
    fi
    case "$arm" in
        pos|off) [ "$rc" = 0 ] && grep -q "draw-tex $arm: cases=10 pixel-failures=0 unimpl-op=0" "$out/$arm.log" ;;
        neg) [ "$rc" = 0 ] && grep -qE 'draw-tex neg: cases=10 pixel-failures=[1-9][0-9]* unimpl-op=9' "$out/$arm.log" ;;
        # 负对照：撤回省载入，原正例必须红在两组实际 VkRenderPass 的 loadOp。
        withdraw) [ "$rc" = 1 ] &&
            grep -q 'full Vk loadOp=0 expected=2' "$out/$arm.log" &&
            grep -q 'full_flipped Vk loadOp=0 expected=2' "$out/$arm.log" &&
            grep -q 'FAIL replay DRAW_TEX withdraw: failures=2' "$out/$arm.log" ;;
    esac || { cat "$out/$arm.log"; echo "【红】$arm 判据未达" >&2; exit 1; }
    if [ "$arm" = withdraw ]; then echo '【负对照开始】'; fi
    cat "$out/$arm.log"
    if [ "$arm" = withdraw ]; then echo '【负对照结束】'; fi
done
echo '✓ 回放 DrawTexture：实测 VkRenderPass 载存动作、10 组整面读回、VVL 0 条和 2 个撤回负对照'
