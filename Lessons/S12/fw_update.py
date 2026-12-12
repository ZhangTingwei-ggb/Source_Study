"""Bootloader host: inspect a plan or send one image with stop-and-wait requests."""

import argparse
import struct
import time
from pathlib import Path


def calculate_crc(data):
    crc = 0xFFFF
    for value in data:
        crc ^= value
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    return crc


def build_frame(command, payload=b""):
    body = bytes((command, len(payload))) + payload
    return b"\xAA" + body + struct.pack("<H", calculate_crc(body))


def read_frame(connection, timeout=5.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if connection.read(1) != b"\xAA":
            continue
        header = connection.read(2)
        if len(header) != 2 or header[1] > 130:
            continue
        tail = connection.read(header[1] + 2)
        if len(tail) != header[1] + 2:
            continue
        if calculate_crc(header + tail[:-2]) == int.from_bytes(tail[-2:], "little"):
            return header[0], tail[:-2]
    raise TimeoutError("No valid Bootloader response; reset into its command window")


def require_ack(connection, command, payload=b""):
    connection.write(build_frame(command, payload))
    connection.flush()
    reply_command, reply = read_frame(connection)
    if reply_command != 0x90 or reply != b"\x00":
        raise RuntimeError(f"Request 0x{command:02X} rejected: {reply_command:02X} {reply.hex()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--file", required=True, type=Path)
    parser.add_argument("--port")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    image = args.file.read_bytes()
    if len(image) % 2:
        image += b"\xFF"
    if not 8 <= len(image) <= 224 * 1024:
        parser.error("Image must contain 8..229376 bytes after even-length padding")
    image_crc = calculate_crc(image)
    start = struct.pack("<IH", len(image), image_crc)
    print(f"Size: {len(image)} bytes; CRC16: 0x{image_crc:04X}; packets: {(len(image) + 127) // 128}")
    if args.dry_run:
        print("START:", build_frame(0x10, start).hex(" "))
        print("DATA0:", build_frame(0x11, b"\x00\x00" + image[:128]).hex(" "))
        print("END:  ", build_frame(0x12).hex(" "))
        return
    if not args.port:
        parser.error("Specify --port for an upload, or use --dry-run")
    import serial

    with serial.Serial(args.port, 115200, timeout=0.2) as connection:
        connection.write(build_frame(0x13))
        command, status = read_frame(connection)
        if command != 0x93 or len(status) != 11:
            raise RuntimeError("The peer did not identify as this Bootloader")
        require_ack(connection, 0x10, start)
        for sequence, offset in enumerate(range(0, len(image), 128)):
            require_ack(connection, 0x11, struct.pack("<H", sequence) + image[offset:offset + 128])
        require_ack(connection, 0x12)
    print("Image accepted. Bootloader resets, verifies, and installs the App.")


if __name__ == "__main__":
    main()
