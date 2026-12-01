#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 S2Arm contributors
# 门禁间接：android/tests/vk/run.sh 默认档按 standalone/*.sh 通配逐个跑（run.sh 末段 for 循环），单独跑用 run.sh --<名>
# Production pass/draw replay, actual Vulkan images, validation required.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../../../.." && pwd)
out="$repo/build/vk-zero-mask-core"
mkdir -p "$out/shaders"
: "${S2A_LAVAPIPE_ICD:?lavapipe required}"
: "${S2A_VK_LAYER_DIR:?validation required}"
[ -f "$repo/build/c883-ndk/vulkan/vulkan_core.h" ] || { echo 'NDK 29 headers missing' >&2; exit 2; }
glslc=${GLSLC:-glslc}
for shader in zero_mask_mrt.frag zero_mask_side_effect.frag tri3.vert solid_green.frag draw_tex_discard.frag; do
    "$glslc" --target-env=vulkan1.1 "$repo/android/tests/vk/shaders/$shader" -o "$out/shaders/$shader.spv"
done
shader_dir="$repo/android/tests/vk/shaders"
for width in 2 3 4; do
    "$glslc" --target-env=vulkan1.1 -DPOS_WIDTH="$width" "$shader_dir/first_color_pos.vert" -o "$out/position.spv"
    # 对齐实际生成器的声明，执行的仍是同一组指令。
    spirv-dis "$out/position.spv" | sed '/OpCapability Shader$/a\
               OpCapability GroupNonUniformBallot\
               OpCapability GroupNonUniformArithmetic\
               OpCapability GroupNonUniformVote\
               OpCapability GroupNonUniformShuffle\
               OpCapability ImageBuffer\
               OpCapability ImageGatherExtended\
               OpCapability ImageQuery\
               OpCapability SampledBuffer\
               OpCapability DrawParameters
' | spirv-as - --target-env vulkan1.1 -o "$out/shaders/first_color_pos$width.vert.spv"
done
"$glslc" --target-env=vulkan1.1 -DPOS_WIDTH=2 -DDEPENDENT=1 "$shader_dir/first_color_pos.vert" \
    -o "$out/shaders/first_color_dependent.vert.spv"
"$glslc" --target-env=vulkan1.1 "$shader_dir/first_color_cfg.frag" -o "$out/shaders/first_color_cfg.frag.spv"
"$glslc" --target-env=vulkan1.1 -DUSE_BINDINGS=1 "$shader_dir/first_color_cfg.frag" \
    -o "$out/shaders/first_color_bindings.frag.spv"
for reject in MISSING_ALPHA WRITE_SAMPLE_MASK WRITE_DEPTH; do
    "$glslc" --target-env=vulkan1.1 -D"$reject"=1 "$shader_dir/first_color_cfg.frag" -o "$out/shaders/$reject.frag.spv"
done
"$glslc" --target-env=vulkan1.1 "$repo/android/native/nvn/blit_shaders/fullscreen.vert" -o "$out/shaders/depth_state.vert.spv"
inc=()
for d in android/tests/vkhost build/c883-ndk graphics/nvn graphics/nvn/replay graphics/nvn/gfx/nvn graphics/nvn/gfx/nvn/include android/native android/native/nvn android/native/direct runtime/include; do inc+=(-I "$repo/$d"); done
src=("$repo/android/tests/vk/t_replay_zero_mask.c")
for f in graphics/nvn/replay/rp_pass.c graphics/nvn/replay/rp_draw.c graphics/nvn/replay/rp_buf.c graphics/nvn/replay/rp_state.c graphics/nvn/replay/nvn_unimpl.c android/native/nvn/backend_vulkan.c android/native/nvn/nvn_pipe_flight.c android/native/nvn/nvn_vk_pipe_once.c android/native/direct/vk_device.c android/native/direct/gs_path.c android/native/capprobe/capprobe_host.c android/native/nvn/nvn_vk_format.c graphics/nvn/gfx/nvn/nvn_fmt_expand.c android/native/nvn/nvn_vk_bcdec.c android/native/nvn/nvn_vk_driver_cache.c android/native/direct/sha256.c; do src+=("$repo/$f"); done
cc -D_POSIX_C_SOURCE=200809L -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
    -ffunction-sections -fdata-sections -DS2A_ANDROID_VK_BACKEND_NVN_VK=1 \
    "${inc[@]}" "${src[@]}" -Wl,--gc-sections -Wl,--wrap=nvn_gpu_draw -Wl,--wrap=nvn_gpu_pass_begin -Wl,--wrap=nvn_gpu_arena_alloc -Wl,--wrap=vkGetDeviceProcAddr -Wl,--wrap=vkCreateRenderPass \
    -lvulkan -lpthread -lm -o "$out/test"
export VK_ICD_FILENAMES="$S2A_LAVAPIPE_ICD" VK_LAYER_PATH="$S2A_VK_LAYER_DIR" VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
export VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT
for dq in 0 1; do
    set +e
    timeout 120 "$out/test" "$out/shaders" "$dq" 2>&1 | tee "$out/dq$dq.log"
    rc=${PIPESTATUS[0]}
    set -e
    if [ "$rc" -ne 0 ] || grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$out/dq$dq.log" ||
       ! grep -q 'zero-mask cases=7 pixel-failures=0' "$out/dq$dq.log" ||
       ! grep -q 'ordinary-first-color cases=17 pixel-failures=0' "$out/dq$dq.log" ||
       ! grep -q 'ordinary-first-color winding cases=32 native=0 pixel-failures=0' "$out/dq$dq.log"; then
        echo "【红】zero-mask DQ=$dq rc=$rc or validation failure" >&2; exit 1
    fi
    log="$out/native-dq$dq.log"
    if ! S2A_TEST_NATIVE_FIRST_COLOR=1 timeout 120 "$out/test" "$out/shaders" "$dq" > "$log" 2>&1 ||
       grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$log" ||
       ! grep -q 'ordinary-first-color winding cases=32 native=1 pixel-failures=0' "$log"; then
        cat "$log"
        exit 1
    fi
    grep -E 'ordinary-first-color drs-.*(VkRenderArea|inside=)' "$log"
    echo "✓ 绕向与视口 DQ=${dq}：真实 DONT_CARE 与哨兵两档，各 32 例整面读回，VUID/SyncVal 0"
done

# 错误把局部载入区域放大到整面，旧颜色的外侧 193 个像素必须被哨兵污染。
rc=0
log="$out/force-drs-full-area.log"
S2A_TEST_FORCE_DRS_FULL_AREA=1 timeout 120 "$out/test" "$out/shaders" 0 > "$log" 2>&1 || rc=$?
if [ "$rc" -ne 2 ] || ! grep -q 'drs-area: inside=63/63 outside=0/193' "$log" ||
   ! grep -q 'drs-area: sentinels=193 pixel-failures=193' "$log" ||
   grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$log"; then
    cat "$log"
    exit 1
fi
echo '【负对照开始】'
grep -E 'drs-area: (inside=|sentinels=)' "$log"
echo '【负对照结束】'
echo '✓ 精确区域外扩负控：内侧正确 63/63，外侧哨兵污染 193/193'

# 负对照：撤回省载入，普通全屏三角形保持同一组像素，但载入动作断言应变红。
rc=0
S2A_TEST_WITHDRAW_FIRST_COLOR=1 timeout 120 "$out/test" "$out/shaders" 0 > "$out/withdraw-first-color.log" 2>&1 || rc=$?
if [ "$rc" -ne 2 ] || ! grep -q 'ordinary-first-color triangle: load=0 expected=2' "$out/withdraw-first-color.log" ||
   grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$out/withdraw-first-color.log"; then
    cat "$out/withdraw-first-color.log"
    exit 1
fi
echo '✓ 普通首笔颜色载入：撤回优化红在全屏三角形 loadOp，DQ 开关两档读回绿'

# 负对照：故意把窄裁剪当作全覆盖，整面哨兵必须暴露未写入区域。
rc=0
S2A_TEST_FORCE_PARTIAL_ELIDE=1 timeout 120 "$out/test" "$out/shaders" 0 > "$out/force-partial-elide.log" 2>&1 || rc=$?
if [ "$rc" -ne 2 ] || ! grep -q 'ordinary-first-color scissor: sentinels=128 pixel-failures=128' "$out/force-partial-elide.log" ||
   grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$out/force-partial-elide.log"; then
    cat "$out/force-partial-elide.log"
    exit 1
fi
echo '✓ 普通首笔整面哨兵：强制跳过窄裁剪载入，128 个未覆盖像素变红'

# 把被剔除的整面绘制误认为覆写。全幅仍是底色，换成哨兵会让 256 个像素全红。
rc=0
S2A_TEST_FORCE_CULLED_ELIDE=1 timeout 120 "$out/test" "$out/shaders" 0 > "$out/force-culled-elide.log" 2>&1 || rc=$?
if [ "$rc" -ne 2 ] ||
   ! grep -q 'ordinary-first-color back-cw-negative: sentinels=256 pixel-failures=256' "$out/force-culled-elide.log" ||
   grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$out/force-culled-elide.log"; then
    cat "$out/force-culled-elide.log"
    exit 1
fi
echo '✓ 错误放行背面剔除，整面哨兵 256/256 错像素'

# 错误放行狭小视口、未覆盖整面的 strip，或忽略 Y 重排改变的绕向。
for row in 'viewport 128' 'viewport-fractional-short 16' 'viewport-negative-cull 256' \
           'strip-incomplete 128' 'swizzle-back-reject 256'; do
    read -r fixture pixels <<< "$row"
    log="$out/force-coverage-$fixture.log"
    rc=0
    S2A_TEST_FORCE_COVERAGE_GAP="$fixture" timeout 120 "$out/test" "$out/shaders" 0 > "$log" 2>&1 || rc=$?
    if [ "$rc" -ne 2 ] ||
       ! grep -q "ordinary-first-color $fixture: sentinels=$pixels pixel-failures=$pixels" "$log" ||
       grep -qE 'Validation Error|VUID-|SYNC-HAZARD-' "$log"; then
        cat "$log"
        exit 1
    fi
    echo "✓ 覆盖负控 ${fixture}：$pixels 个哨兵像素保留"
done
