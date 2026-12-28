# SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
# SPDX-License-Identifier: MIT

import sys
from pathlib import Path

from ds_store import DSStore
from mac_alias import Alias

ASSETS = Path(__file__).resolve().parent
BACKGROUND = ASSETS / "dmg-background.tiff"
ICON = ASSETS / "dmg-volume.icns"
# 对齐 generate_ds_store.applescript 和原始背景中的两个图标框.
POSITIONS = {"Deskflow.app": (144, 190), "Applications": (455, 190)}


def build(app: Path, output: Path) -> None:
    from dmgbuild import build_dmg

    build_dmg(
        str(output.resolve()),
        "Deskflow",
        settings={
            "format": "UDZO",
            "filesystem": "HFS+",
            "files": [str(app)],
            "symlinks": {"Applications": "/Applications"},
            "icon": str(ICON),
            "background": str(BACKGROUND),
            "window_rect": ((200, 120), (600, 400)),
            "sidebar_width": 0,
            "show_icon_preview": True,
            "icon_size": 100,
            "text_size": 16,
            "icon_locations": POSITIONS,
        },
    )


def verify(mount: Path) -> None:
    if (mount / "Applications").readlink() != Path("/Applications"):
        raise ValueError("Invalid Applications link")
    if (mount / ".VolumeIcon.icns").read_bytes() != ICON.read_bytes():
        raise ValueError("Unexpected volume icon")
    with DSStore.open(str(mount / ".DS_Store"), "r") as store:
        root = store["."]
        if root["icvl"][1] != b"icnv" or root["bwsp"]["WindowBounds"] != "{{200, 120}, {600, 400}}":
            raise ValueError("Invalid Finder window")
        view = root["icvp"]
        if view["iconSize"] != 100 or view["textSize"] != 16 or view["arrangeBy"] != "none":
            raise ValueError("Unexpected icon layout")
        alias = Alias.from_bytes(view["backgroundImageAlias"])
        if view["backgroundType"] != 2 or alias.target.filename != ".background.tiff":
            raise ValueError("Invalid Finder background reference")
        if (mount / ".background.tiff").read_bytes() != BACKGROUND.read_bytes():
            raise ValueError("Missing original drag-and-drop instructions")
        for name, position in POSITIONS.items():
            if store[name]["Iloc"] != position or not (mount / name).is_dir():
                raise ValueError(f"Missing or misplaced {name}")
    print(f"Verified Finder layout 600x400, {POSITIONS}, /Applications and original background")


if __name__ == "__main__":
    if sys.argv[1] == "build":
        build(Path(sys.argv[2]), Path(sys.argv[3]))
    elif sys.argv[1] == "verify":
        verify(Path(sys.argv[2]))
    else:
        raise SystemExit("Expected build or verify")
