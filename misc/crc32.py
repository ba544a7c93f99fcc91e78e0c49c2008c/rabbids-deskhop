import sys
import struct
import binascii

FLASH_SECTOR_SIZE = 4096
MAGIC_VALUE = 0xf00d

elf_filename = sys.argv[1]
output_filename = sys.argv[2]
version = sys.argv[3]
if version == "auto":
    # Hours since 2026-01-01T00:00Z, at build time: grows with every build, so the
    # other board copies a newly flashed image (it copies when the peer is newer).
    import time
    version = str((int(time.time()) - 1767225600) // 3600)
if not 181 <= int(version) <= 65535:
    sys.exit(f"firmware version {version} out of range 181..65535")
print(f"DeskHop firmware version {version}")

with open(elf_filename, 'r+b') as f:
    data = f.read()

    data = data[:-FLASH_SECTOR_SIZE]
    crc32_value = binascii.crc32(data) & 0xFFFFFFFF

with open(output_filename, 'wb') as f:
    f.write(struct.pack('<IHI', MAGIC_VALUE, int(version), crc32_value))
