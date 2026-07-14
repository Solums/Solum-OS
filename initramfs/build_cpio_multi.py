#!/usr/bin/env python3
"""
Build a cpio "newc" archive for Solum OS.

Usage: python3 build_cpio_multi.py <dir> <file1> <file2> ... <extra_paths>

Layout of the resulting initramfs (Linux FHS-inspired):

  System/
    Tool/                   — user programs (sh, ls, tcc, ...)
      <program>
    Library/                — shared runtime + tcc build resources
      ld.so                 — dynamic linker (PT_INTERP target)
      libc.so               — shared C library
      tcc/                  — tcc-private build resources
        lib/                — link-time objects and static libs
          libc.a            — static C library (tcc -static)
          libtcc1.a         — tcc runtime helpers
          crt1.o            — C runtime startup (_start)
          crti.o            — C runtime init stub
          crtn.o            — C runtime fini stub
        include/            — C headers for on-OS development

The tcc-private files live under /System/Library/tcc/ because:
  - /System/Tool/tcc is the tcc EXECUTABLE (a file), so we cannot
    also have a /System/Tool/tcc/ directory — they would collide.
  - Putting tcc's resources under /System/Library/tcc/ mirrors the
    FHS convention where /usr/bin/tcc is the binary and
    /usr/lib/tcc/ holds its data files.
  - Only tcc uses these files; other programs never need them.

Arguments after <dir> are interpreted as follows:
  - A bare filename (no '/')  → looked up in <dir>/<filename>,
                                placed in System/Tool/
  - A path ending in .so      → placed in System/Library/
  - A path ending in .a or .o → placed in System/Library/tcc/lib/
  - A directory path          → placed under System/Library/tcc/<basename>/
                                (used for the include/ tree)

Also includes any .solum scripts from scripts/ subdirectory into
System/Tool/.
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
    args = sys.argv[2:]

    out = b''

    # Directory entries (created upfront so they always exist).
    out += make_entry('System', b'', mode=0o040755)
    out += make_entry('System/Tool', b'', mode=0o040755)
    out += make_entry('System/Library', b'', mode=0o040755)
    out += make_entry('System/Library/tcc', b'', mode=0o040755)
    out += make_entry('System/Library/tcc/lib', b'', mode=0o040755)

    for arg in args:
        if '/' not in arg:
            # Bare filename → System/Tool/<filename>
            fname = arg
            path = os.path.join(directory, fname)
            if not os.path.isfile(path):
                print("Warning: {} not found".format(path), file=sys.stderr)
                continue
            with open(path, 'rb') as f:
                data = f.read()
            out += make_entry('System/Tool/' + fname, data, mode=0o100755)
            continue

        # Path argument: dispatch by extension / type.
        if arg.endswith('.so'):
            # Shared library → System/Library/ (runtime, loaded by ld.so)
            if not os.path.isfile(arg):
                continue
            with open(arg, 'rb') as f:
                data = f.read()
            cpio_name = 'System/Library/' + os.path.basename(arg)
            out += make_entry(cpio_name, data, mode=0o100755)
        elif arg.endswith('.a') or arg.endswith('.o'):
            # Static library / object file → System/Library/tcc/lib/
            if not os.path.isfile(arg):
                continue
            with open(arg, 'rb') as f:
                data = f.read()
            cpio_name = 'System/Library/tcc/lib/' + os.path.basename(arg)
            out += make_entry(cpio_name, data, mode=0o100644)
        elif os.path.isdir(arg):
            # Directory (e.g. include/) → System/Library/tcc/<basename>/
            dir_cpio_name = 'System/Library/tcc/' + os.path.basename(arg)
            out += make_entry(dir_cpio_name, b'', mode=0o040755)
            for root, dirs, files in os.walk(arg):
                for fname in sorted(files):
                    fpath = os.path.join(root, fname)
                    rel = os.path.relpath(fpath, arg)
                    cpio_name = dir_cpio_name + '/' + rel.replace(os.sep, '/')
                    with open(fpath, 'rb') as f:
                        data = f.read()
                    out += make_entry(cpio_name, data, mode=0o100644)
        else:
            # Unknown path type — skip with a warning.
            print("Warning: skipping unknown path {}".format(arg),
                  file=sys.stderr)

    # Include .solum scripts from scripts/ subdirectory into System/Tool/.
    scripts_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'scripts')
    if os.path.isdir(scripts_dir):
        for fname in sorted(os.listdir(scripts_dir)):
            if fname.endswith('.solum'):
                path = os.path.join(scripts_dir, fname)
                with open(path, 'rb') as f:
                    data = f.read()
                out += make_entry('System/Tool/' + fname, data, mode=0o100644)

    # Trailer.
    out += make_entry('TRAILER!!!', b'', mode=0)

    # Pad to 512-byte boundary.
    remainder = len(out) % 512
    if remainder:
        out += b'\x00' * (512 - remainder)

    sys.stdout.buffer.write(out)

if __name__ == '__main__':
    main()
