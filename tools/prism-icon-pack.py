#!/usr/bin/env python3
"""Build-time SVG -> freedesktop / GTK4 4-channel symbolic PNG icon pack builder.

Uses external `rsvg-convert` (librsvg2-bin) with a 4-channel semantic CSS stylesheet:
  - A channel: anti-aliased shape coverage (0..255)
  - R channel: error semantic weight   (.error   -> #ff0000)
  - G channel: success semantic weight (.success -> #00ff00)
  - B channel: accent semantic weight  (.accent  -> #0000ff)
  - Implicit foreground weight: 1 - (R + G + B) (.foreground / default -> #000000)

Non-symbolic SVGs (filenames not ending with '-symbolic.svg') are rasterized in full
original RGBA color without the symbolic stylesheet.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


SYMBOLIC_CSS = """\
svg { color: #000000; }
.foreground { color: #000000; }
.error { color: #ff0000 !important; }
.success { color: #00ff00 !important; }
.accent { color: #0000ff !important; }
"""

DEFAULT_SIZES = (24, 48)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Preprocess SVG icon packs into PNG assets.")
    parser.add_argument("--src", required=True, type=Path, help="Source icon theme or app icons directory")
    parser.add_argument("--out", required=True, type=Path, help="Destination output directory")
    parser.add_argument("--rsvg-convert", default="rsvg-convert", help="Path to rsvg-convert executable")
    parser.add_argument("--sizes", default="24,48", help="Comma-separated square pixel sizes (default: 24,48)")
    parser.add_argument("--stamp", type=Path, default=None, help="Optional stamp file to touch on success")
    return parser.parse_args()


def discover_svgs(src_dir: Path) -> list[tuple[Path, str, str, bool]]:
    """Return list of (svg_path, category, icon_name, is_symbolic)."""
    entries: list[tuple[Path, str, str, bool]] = []
    for svg_path in sorted(src_dir.rglob("*.svg")):
        rel = svg_path.relative_to(src_dir)
        category = rel.parent.as_posix() if rel.parent != Path(".") else "symbolic"
        if category == "src":
            category = "symbolic"
        stem = svg_path.stem
        is_symbolic = stem.endswith("-symbolic")
        entries.append((svg_path, category, stem, is_symbolic))
    return entries


def rasterize_one(
    rsvg_bin: str,
    svg_path: Path,
    out_path: Path,
    size: int,
    css_path: Path | None,
) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    if out_path.exists() and out_path.stat().st_mtime >= svg_path.stat().st_mtime:
        return
    cmd = [rsvg_bin, "-w", str(size), "-h", str(size), "-f", "png"]
    if css_path is not None:
        cmd.extend(["-s", str(css_path)])
    cmd.extend([str(svg_path), "-o", str(out_path)])
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(f"rsvg-convert failed for {svg_path}: {proc.stderr.strip()}")


def write_index_theme(src_dir: Path, out_dir: Path, categories: set[str], sizes: list[int]) -> None:
    src_theme = src_dir / "index.theme"
    if src_theme.exists():
        text = src_theme.read_text(encoding="utf-8")
        (out_dir / "index.theme").write_text(text, encoding="utf-8")
        return

    dirs: list[str] = []
    sections: list[str] = []
    for cat in sorted(categories):
        rel_dir = f"scalable/{cat}"
        dirs.append(rel_dir)
        sections.append(
            f"[{rel_dir}]\n"
            "Size=24\n"
            "MinSize=8\n"
            "MaxSize=512\n"
            "Type=Scalable\n"
        )
    for size in sizes:
        scale = 2 if size >= 48 else 1
        base_size = size // scale
        for cat in sorted(categories):
            rel_dir = f"{size}x{size}/{cat}"
            dirs.append(rel_dir)
            sections.append(
                f"[{rel_dir}]\n"
                f"Size={base_size}\n"
                f"Scale={scale}\n"
                f"Type=Fixed\n"
            )
    content = (
        "[Icon Theme]\n"
        f"Name={src_dir.name}\n"
        "Comment=Preprocessed Prism icon theme\n"
        f"Directories={','.join(dirs)}\n\n"
        + "\n".join(sections)
    )
    (out_dir / "index.theme").write_text(content, encoding="utf-8")


def main() -> int:
    args = parse_args()
    src_dir: Path = args.src.resolve()
    out_dir: Path = args.out.resolve()
    if not src_dir.is_dir():
        print(f"prism-icon-pack: source directory not found: {src_dir}", file=sys.stderr)
        return 1

    rsvg_bin = shutil.which(args.rsvg_convert) or args.rsvg_convert
    if not shutil.which(rsvg_bin):
        print(
            f"prism-icon-pack: rsvg-convert not found ('{args.rsvg_convert}'); install librsvg2-bin",
            file=sys.stderr,
        )
        return 1

    sizes = [int(s.strip()) for s in args.sizes.split(",") if s.strip()]
    if not sizes:
        sizes = list(DEFAULT_SIZES)

    out_dir.mkdir(parents=True, exist_ok=True)
    svgs = discover_svgs(src_dir)
    categories: set[str] = set()
    tasks: list[tuple[Path, Path, int, bool]] = []
    index_entries: dict[str, dict] = {}

    for svg_path, category, icon_name, is_symbolic in svgs:
        categories.add(category)
        logical_name = icon_name[:-len("-symbolic")] if is_symbolic else icon_name
        suffix = ".symbolic.png" if is_symbolic else ".png"
        rel_svg = f"scalable/{category}/{icon_name}.svg"
        svg_dest = out_dir / rel_svg
        svg_dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(svg_path, svg_dest)

        variants: dict[str, str] = {}
        for size in sizes:
            rel_out = f"{size}x{size}/{category}/{icon_name}{suffix}"
            out_path = out_dir / rel_out
            tasks.append((svg_path, out_path, size, is_symbolic))
            variants[str(size)] = rel_out
        record = {
            "symbolic": is_symbolic,
            "svg": rel_svg,
            "variants": variants,
        }
        index_entries[icon_name] = record
        if is_symbolic and logical_name not in index_entries:
            index_entries[logical_name] = record

    with tempfile.TemporaryDirectory(prefix="prism-icon-css-") as td:
        css_path = Path(td) / "symbolic.css"
        css_path.write_text(SYMBOLIC_CSS, encoding="utf-8")
        workers = max(1, min(8, os.cpu_count() or 4))
        with ThreadPoolExecutor(max_workers=workers) as pool:
            futures = [
                pool.submit(
                    rasterize_one,
                    rsvg_bin,
                    svg_path,
                    out_path,
                    size,
                    css_path if is_symbolic else None,
                )
                for svg_path, out_path, size, is_symbolic in tasks
            ]
            for fut in futures:
                fut.result()

    # Copy any pre-built PNGs verbatim (e.g., full-color app PNG icons).
    for png_path in sorted(src_dir.rglob("*.png")):
        rel = png_path.relative_to(src_dir)
        dest = out_dir / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(png_path, dest)

    write_index_theme(src_dir, out_dir, categories or {"symbolic"}, sizes)
    index_payload = {
        "theme": src_dir.name,
        "sizes": sizes,
        "icons": index_entries,
    }
    (out_dir / "icon-theme.index.json").write_text(
        json.dumps(index_payload, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )

    if args.stamp is not None:
        args.stamp.parent.mkdir(parents=True, exist_ok=True)
        args.stamp.write_text(f"packed {len(svgs)} icons\n", encoding="utf-8")

    return 0


if __name__ == "__main__":
    sys.exit(main())
