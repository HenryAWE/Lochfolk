#!/usr/bin/env python3
"""Create malformed ZIP archives for mount_archive() tests.

The `evil_*` archives contain entries whose names must be rejected by the
virtual file system: an absolute name, a ".." traversal, or a "." component.
Mounting any of them must throw instead of mounting the entry outside (or with
a literal dot component inside) the mount point.

`evil_mixed.zip` places a safe entry before an unsafe one: validation must
happen before anything is mounted, so a rejected archive leaves no partially
populated mount point behind.

The `corrupt_*` archives have valid entry names but damaged metadata or data:
`corrupt_crc.zip` flips a payload byte without updating the CRC,
`corrupt_size.zip` claims a larger uncompressed size than it stores, and
`corrupt_huge_size.zip` claims 2 GiB for a tiny entry while also inflating the
compressed-size bound. Reading any of them must fail instead of returning
wrong/short data or allocating from the claimed size.
"""

import os
import struct
import sys
import zipfile


def make_archive(output: str, entries: list[tuple[str, bytes]]) -> None:
    os.makedirs(os.path.dirname(output), exist_ok=True)
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_STORED) as zf:
        for name, data in entries:
            zf.writestr(name, data)


def patch_central_entry_sizes(
    output: str,
    compressed_size=None,
    uncompressed_size=None,
) -> None:
    with open(output, "rb") as f:
        data = bytearray(f.read())

    central = data.find(b"PK\x01\x02")
    if central < 0:
        raise OSError(f"{output}: central directory entry not found")

    if compressed_size is not None:
        struct.pack_into("<I", data, central + 20, compressed_size)
    if uncompressed_size is not None:
        struct.pack_into("<I", data, central + 24, uncompressed_size)

    with open(output, "wb") as f:
        f.write(data)


def corrupt_payload(output: str) -> None:
    with open(output, "rb") as f:
        data = bytearray(f.read())

    local = data.find(b"PK\x03\x04")
    if local < 0:
        raise OSError(f"{output}: local file header not found")

    name_len = struct.unpack_from("<H", data, local + 26)[0]
    extra_len = struct.unpack_from("<H", data, local + 28)[0]
    payload = local + 30 + name_len + extra_len
    if payload >= len(data):
        raise OSError(f"{output}: payload not found")

    data[payload] ^= 0x20

    with open(output, "wb") as f:
        f.write(data)


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <output-dir>", file=sys.stderr)
        return 2

    output_dir = os.path.abspath(sys.argv[1])

    try:
        make_archive(
            os.path.join(output_dir, "evil_absolute.zip"),
            [("/evil_absolute.txt", b"pwned")],
        )
        make_archive(
            os.path.join(output_dir, "evil_parent.zip"),
            [("../evil_parent.txt", b"pwned")],
        )
        make_archive(
            os.path.join(output_dir, "evil_dot.zip"),
            [("./evil_dot.txt", b"pwned")],
        )
        make_archive(
            os.path.join(output_dir, "evil_mixed.zip"),
            [("good.txt", b"good"), ("../evil.txt", b"pwned")],
        )

        corrupt_crc = os.path.join(output_dir, "corrupt_crc.zip")
        make_archive(corrupt_crc, [("payload.txt", b"PAYLOAD-0123456789")])
        corrupt_payload(corrupt_crc)

        corrupt_size = os.path.join(output_dir, "corrupt_size.zip")
        make_archive(corrupt_size, [("payload.txt", b"PAYLOAD-0123456789")])
        patch_central_entry_sizes(corrupt_size, uncompressed_size=28)

        corrupt_huge_size = os.path.join(output_dir, "corrupt_huge_size.zip")
        make_archive(
            corrupt_huge_size,
            [("payload.txt", b"PAYLOAD-0123456789")],
        )
        patch_central_entry_sizes(
            corrupt_huge_size,
            compressed_size=0x80000000,
            uncompressed_size=0x80000000,
        )
    except OSError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
