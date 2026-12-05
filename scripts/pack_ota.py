"""Package the built ESP-IDF application as one Zigbee OTA upgrade subelement."""

import hashlib
import json
from pathlib import Path
import struct
import sys

MANUFACTURER = 0xFFF1  # Private development/test identity, not a registered vendor.
IMAGE_TYPE = 0xC500
SLOT_SIZE = 0x1F0000


def pack(application: bytes) -> tuple[int, bytes]:
    # ESP image header (24 bytes), first segment header (8), app descriptor.
    if not 288 <= len(application) <= SLOT_SIZE or application[0] != 0xE9:
        raise ValueError("Invalid ESP application or image exceeds OTA slot")
    if struct.unpack_from("<I", application, 32)[0] != 0xABCD5432:
        raise ValueError("Missing ESP application descriptor")
    version_text = application[48:80].split(b"\0", 1)[0]
    name = application[80:112].split(b"\0", 1)[0]
    if name != b"catmate" or not version_text.startswith(b"catmate-"):
        raise ValueError("Not a versioned Cat Mate application")
    version = int(version_text.removeprefix(b"catmate-"))
    if not 0 < version < 0xFFFFFFFF or version_text != f"catmate-{version}".encode():
        raise ValueError("Invalid file version")
    header = struct.pack(
        "<IHHHHHIH32sI",
        0x0BEEF11E, 0x0100, 56, 0, MANUFACTURER, IMAGE_TYPE,
        version, 2, b"CatMateC500", len(application) + 62,
    )
    return version, header + struct.pack("<HI", 0, len(application)) + application


def main(path: Path) -> None:
    version, image = pack(path.read_bytes())
    directory = path.parent / "ota"
    directory.mkdir(exist_ok=True)
    output = directory / f"catmate-{version}.ota"
    if output.exists() and output.read_bytes() != image:
        raise ValueError(f"{output} already contains a different build; increment -Dota-version")
    output.write_bytes(image)
    index = [{
        "fileName": output.name,
        "fileVersion": version,
        "manufacturerCode": MANUFACTURER,
        "imageType": IMAGE_TYPE,
        "fileSize": len(image),
        "sha512": hashlib.sha512(image).hexdigest(),
        "url": output.name,
        "modelId": "CatMateC500",
    }]
    (directory / "index.json").write_text(json.dumps(index, indent=2) + "\n")
    print(output)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
