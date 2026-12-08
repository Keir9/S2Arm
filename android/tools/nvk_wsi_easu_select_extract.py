import hashlib
import re
import sys
from pathlib import Path


def section(source, first, after):
    start = source.find(first)
    end = source.find(after, start + len(first))
    if start < 0 or end < 0:
        raise SystemExit(f"Missing production section: {first!r} through {after!r}")
    return source[start:end]


def function(source, name):
    pattern = rf"^static \w+ {name}\(.*?^\}}$"
    match = re.search(pattern, source, re.MULTILINE | re.DOTALL)
    if not match:
        raise SystemExit(f"Missing production function: {name}")
    return match[0]


root, out = map(Path, sys.argv[1:3])
mode = sys.argv[3]
native = root / "android/native/nvn"
wsi = (native / "backend_vulkan_wsi.inc").read_text(encoding="utf-8")
easu = (native / "backend_vulkan_easu.inc").read_text(encoding="utf-8")
if mode == "omit_integer_guard":
    guard = "if (dw % sw == 0 && dh % sh == 0) return EASU_RECT_SKIP;"
    if easu.count(guard) != 1:
        raise SystemExit("Expected exactly one production integer-scale guard")
    easu = easu.replace(guard, "")
elif mode == "candidate":
    print("WSI_SHA256", hashlib.sha256(wsi.encode()).hexdigest())
    print("EASU_SHA256", hashlib.sha256(easu.encode()).hexdigest())
else:
    raise SystemExit(f"Unknown extraction mode: {mode}")

present = section(wsi, "\nnvn_gpu_rc nvn_gpu_present(", "\n}")
dispatch = section(present, "    int upscaled = 0, elig = 0;", "    // 内部段：")
parts = [
    section(easu, "struct easu_rects {", "// 无效矩形"),
    section(wsi, "enum wsi_single_fallback {", "static int wsi_single_fallback("),
    function(easu, "easu_opt_on"),
    function(easu, "easu_rects_prepare"),
    *(
        function(wsi, name)
        for name in (
            "wsi_compose_begin",
            "wsi_compose_end",
            "wsi_blit_rects",
            "wsi_blit_filter",
            "wsi_clear_color",
            "wsi_clear_background",
            "wsi_compose_blit",
            "wsi_compose_easu",
        )
    ),
    """static int run_present_selection(struct nvn_gpu_cmd_s *c, struct nvn_gpu_surface_s *s,
                                 uint32_t idx, struct nvn_gpu_tex_s *st,
                                 const nvn_gpu_present_desc *d, VkFormatProperties fp,
                                 int encode, int rotate, int *upscaled_result) {
    nvn_gpu_rc out = 0;
    nvn_gpu_err *err = NULL;
    struct nvn_gpu_cmd_s *ch = c;
    uint32_t sem = 0;
""",
    dispatch,
    """    *upscaled_result = upscaled;
    return ok && rotation_ok;
done:
    return 0;
}
""",
]
out.mkdir(parents=True, exist_ok=True)
(out / "nvn_wsi_easu_production.inc").write_text("\n".join(parts), encoding="utf-8")
