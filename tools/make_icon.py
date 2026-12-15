import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path
from PIL import Image


def main():
    root = Path(__file__).resolve().parent.parent
    assets = root / "assets"
    svg_path = assets / "logo.svg"
    png_path = assets / "logo-1024.png"
    ico_path = assets / "watsup.ico"

    local_app = os.environ.get("LOCALAPPDATA", "")
    chrome_exe = Path(local_app) / "Chromium" / "Application" / "chrome.exe"
    if not chrome_exe.is_file():
        raise FileNotFoundError(f"Chromium not found: {chrome_exe}")
    if not svg_path.is_file():
        raise FileNotFoundError(f"SVG not found: {svg_path}")

    tmp_dir = Path(tempfile.gettempdir()) / "watsup-iconbuild"
    if tmp_dir.exists():
        shutil.rmtree(tmp_dir, ignore_errors=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)
    profile_dir = tmp_dir / "profile"
    profile_dir.mkdir(parents=True, exist_ok=True)

    html_path = tmp_dir / "render.html"
    svg_uri = svg_path.resolve().as_uri()
    html_path.write_text(
        '<html><body style="margin:0;background:transparent">'
        f'<img src="{svg_uri}" style="display:block;width:1024px;height:1024px">'
        "</body></html>",
        encoding="utf-8",
    )

    try:
        cmd = [
            str(chrome_exe),
            "--headless=new",
            "--disable-gpu",
            "--hide-scrollbars",
            "--default-background-color=00000000",
            f"--user-data-dir={profile_dir}",
            "--window-size=1024,1024",
            f"--screenshot={png_path}",
            html_path.resolve().as_uri(),
        ]
        res = subprocess.run(cmd, timeout=90, capture_output=True, text=True)
        if res.returncode != 0 or not png_path.is_file():
            raise RuntimeError(
                f"Headless Chromium failed (rc={res.returncode}): {res.stderr}"
            )

        img = Image.open(png_path).convert("RGBA")
        if img.size != (1024, 1024):
            if img.width >= 1024 and img.height >= 1024:
                img = img.crop((0, 0, 1024, 1024))
                img.save(png_path)
            else:
                raise RuntimeError(f"Unexpected PNG size: {img.size}")

        corner_alpha = img.getpixel((0, 0))[3]
        if corner_alpha != 0:
            raise RuntimeError(f"Expected transparent corner alpha=0, got {corner_alpha}")

        sizes = [
            (16, 16),
            (20, 20),
            (24, 24),
            (32, 32),
            (40, 40),
            (48, 48),
            (64, 64),
            (96, 96),
            (128, 128),
            (256, 256),
        ]
        img.save(ico_path, format="ICO", sizes=sizes)

        data = ico_path.read_bytes()
        count = struct.unpack_from("<H", data, 4)[0]
        print(f"Generated {png_path} ({img.size[0]}x{img.size[1]}, corner_alpha={corner_alpha})")
        print(f"Generated {ico_path} ({len(data)} bytes, {count} entries):")
        for i in range(count):
            off = 6 + 16 * i
            w, h, _, _, planes, bpp, size, img_off = struct.unpack_from("<BBBBHHII", data, off)
            rw = 256 if w == 0 else w
            rh = 256 if h == 0 else h
            print(f"  [{i}] {rw}x{rh} bpp={bpp} size={size} off={img_off}")
    finally:
        shutil.rmtree(tmp_dir, ignore_errors=True)


if __name__ == "__main__":
    main()
