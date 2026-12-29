#!/usr/bin/env python3
"""Build the display with firmware-compatible LVGL 9.5.0 and render every glyph."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def run(cmd):
    result = subprocess.run([str(c) for c in cmd], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError("Command failed: " + " ".join(map(str, cmd)) + "\n" + result.stdout)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--lvgl", type=Path, default=ROOT / "managed_components/lvgl__lvgl")
    parser.add_argument("--out", type=Path, default=Path("/tmp/hb-display-test"))
    args = parser.parse_args()
    lvgl = args.lvgl.resolve()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    version = (lvgl / "lv_version.h").read_text()
    for key, value in (("MAJOR", 9), ("MINOR", 5), ("PATCH", 0)):
        import re
        assert re.search(rf"#define LVGL_VERSION_{key}\s+{value}\b", version), "LVGL 9.5.0 is required"

    flags = [
        "-DLV_CONF_PATH=\"" + str(ROOT / "tools/host_lvgl/lv_conf.h") + "\"",
        "-I" + str(ROOT / "tools/host_lvgl"),
        "-I" + str(ROOT / "main"),
        "-I" + str(lvgl),
        "-I" + str(lvgl.parent),
    ]
    objects = out / "obj"
    objects.mkdir(exist_ok=True)

    def compile_lvgl(pair):
        index, source = pair
        obj = objects / f"{index}.o"
        if not obj.exists() or obj.stat().st_mtime < source.stat().st_mtime:
            run(["gcc", "-O1", "-w", *flags, "-c", source, "-o", obj])
        return obj

    sources = sorted((lvgl / "src").rglob("*.c"))
    with ThreadPoolExecutor(max_workers=8) as pool:
        objs = list(pool.map(compile_lvgl, enumerate(sources)))
    library = out / "liblvgl.a"
    library.unlink(missing_ok=True)
    run(["ar", "rcs", library, *objs])

    files = [
        ROOT / "tools/host_lvgl/test_display.c",
        ROOT / "main/images/generated/hb_exact_background.c",
        ROOT / "main/images/generated/hb_exact_splash.c",
        ROOT / "main/images/fonts/hb_exact_hashrate.c",
        ROOT / "main/images/fonts/hb_exact_stats.c",
        ROOT / "main/images/fonts/hb_exact_footer.c",
        ROOT / "main/lv_font_portfolio-6x8.c",
    ]
    binary = out / "test_display"
    run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
         "-DLV_LVGL_H_INCLUDE_SIMPLE", *flags, *files, library, "-lm", "-o", binary])
    subprocess.run([str(binary), str(out)], check=True)


if __name__ == "__main__":
    main()
