"""Generate RGB8 scanlines with all five PNG filters and small IDAT chunks."""
from pathlib import Path
import struct
import sys
import zlib

out = Path(sys.argv[1])


def chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload
            + struct.pack(">I", zlib.crc32(tag + payload)))


def save(name, stream):
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 240, 240, 8, 2, 0, 0, 0))
    data += b"".join(chunk(b"IDAT", stream[i:i+127]) for i in range(0, len(stream), 127))
    (out / name).write_bytes(data + chunk(b"IEND", b""))


rgb = bytearray()
filtered = bytearray()
previous = bytes(720)
for y in range(240):
    row = bytes((x * 7 + y * 13 + (x // 27) * 29) % 256 for x in range(720))
    rgb.extend(row)
    filtered.append(y % 5)
    for x, value in enumerate(row):
        left = row[x - 3] if x >= 3 else 0
        up = previous[x]
        corner = previous[x - 3] if x >= 3 else 0
        estimate = left + up - corner
        paeth = min((left, up, corner), key=lambda v: abs(v - estimate))
        prediction = (0, left, up, (left + up) // 2, paeth)[y % 5]
        filtered.append((value - prediction) % 256)
    previous = row

(out / "filters.rgb").write_bytes(rgb)
stream = zlib.compress(filtered, 9)
save("filters.png", stream)
save("bad-checksum.png", stream[:-1] + bytes([stream[-1] ^ 1]))
save("extra-row.png", zlib.compress(filtered + bytes(721), 9))
save("truncated.png", stream[:-9])
