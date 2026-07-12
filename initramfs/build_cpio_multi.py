#!/usr/bin/env python3
"""
Build a cpio "newc" archive with directory support.

Usage: python3 build_cpio_multi.py <dir> <file1> <file2> ...

Creates a cpio archive where each file is stored as "System/Tool/<name>"
and includes directory entries for "System" and "System/Tool".
"""

import sys
import os

def hexstr(val, width):
    return format(val, '0{}x'.format(width))

def make_entry(name, data, mode=0o100755):
    magic = b'070701'
    ino = make_entry._ino
    make_entry._ino += 1
    namesize = len(name) + 1
    filesize = len(data)
    fields = [
        magic,
        hexstr(ino, 8).encode(),
        hexstr(mode, 8).encode(),
        hexstr(0, 8).encode(),         # uid
        hexstr(0, 8).encode(),         # gid
        hexstr(1, 8).encode(),         # nlink
        hexstr(0, 8).encode(),         # mtime
        hexstr(filesize, 8).encode(),  # filesize
        hexstr(0, 8).encode(),         # devmajor
        hexstr(0, 8).encode(),         # devminor
        hexstr(0, 8).encode(),         # rdevmajor
        hexstr(0, 8).encode(),         # rdevminor
        hexstr(namesize, 8).encode(),  # namesize
        hexstr(0, 8).encode(),         # check
    ]
    header = b''.join(fields)
    name_bytes = name.encode() + b'\x00'
    name_padded = name_bytes + b'\x00' * ((4 - len(name_bytes) % 4) % 4)
    data_padded = data + b'\x00' * ((4 - len(data) % 4) % 4)
    return header + name_padded + data_padded

make_entry._ino = 1

def main():
    if len(sys.argv) < 3:
        print("Usage: {} <dir> <file1> [file2] ...".format(sys.argv[0]),
              file=sys.stderr)
        sys.exit(1)

    directory = sys.argv[1]
    files = sys.argv[2:]

    out = b''

    # Directory entries.
    out += make_entry('System', b'', mode=0o040755)
    out += make_entry('System/Tool', b'', mode=0o040755)

    # File entries.
    for fname in files:
        path = os.path.join(directory, fname)
        with open(path, 'rb') as f:
            data = f.read()
        cpio_name = 'System/Tool/' + fname
        out += make_entry(cpio_name, data)

    # Trailer.
    out += make_entry('TRAILER!!!', b'', mode=0)

    # Pad to 512-byte boundary.
    remainder = len(out) % 512
    if remainder:
        out += b'\x00' * (512 - remainder)

    sys.stdout.buffer.write(out)

if __name__ == '__main__':
    main()
