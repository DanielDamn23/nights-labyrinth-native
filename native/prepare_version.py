"""Reads the patch-site prefixes from your own nightreign.exe (app 1.03.3) and writes
build/depth3_version.h. No original game bytes are stored in this repository."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = '9545e8732919bb6a63904cb73223641b3c4f9a67869be5722612acca413e8b3a'
# Vollständige Instruktionsgrenzen, statisch an dieser EXE geprüft.
SITES = [(0xb4e5d0, 14), (0xb5d4b0, 14), (0x6ab0a0, 16),
         (0x6ab0f0, 14), (0x6adae0, 14), (0x60ce40, 15),
         (0xa66f40, 16), (0xa69d60, 20), (0x729200, 15), (0x674c60, 17)]
# Aufrufe des Rating-Getter-Wrappers für Balken, Zähler, Nenner und Tiefensymbol.
MENU_CALLS = (0x8db350, 0x8db3f2, 0x8db416, 0x8db449)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--game-dir', required=True,
                        help=r'Folder with nightreign.exe, e.g. ...\steamapps\common\ELDEN RING NIGHTREIGN\Game')
    args = parser.parse_args()
    executable = Path(args.game_dir) / 'nightreign.exe'
    data = executable.read_bytes()
    if hashlib.sha256(data).hexdigest() != EXPECTED:
        raise ValueError('Nicht unterstützte Nightreign-EXE; DLL wird nicht gebaut.')
    pe = struct.unpack_from('<I', data, 0x3c)[0]
    if data[pe:pe + 4] != b'PE\0\0' or struct.unpack_from('<H', data, pe + 4)[0] != 0x8664:
        raise ValueError('Keine x64-PE-Datei.')
    count = struct.unpack_from('<H', data, pe + 6)[0]
    optional_size = struct.unpack_from('<H', data, pe + 20)[0]
    sections = pe + 24 + optional_size
    patches = []
    for rva, length in SITES + [(rva, 5) for rva in MENU_CALLS]:
        for i in range(count):
            at = sections + i * 40
            _, section_rva, raw_size, raw = struct.unpack_from('<IIII', data, at + 8)
            if section_rva <= rva and rva + length <= section_rva + raw_size:
                prefix = data[raw + rva - section_rva:raw + rva - section_rva + length]
                patches.append((rva, length, prefix))
                break
        else:
            raise ValueError(f'Patchadresse nicht in PE-Datei: {rva:x}')
    for rva, _, prefix in patches[len(SITES):]:
        if prefix != b'\xe8' + struct.pack('<i', 0xb66db0 - rva - 5):
            raise ValueError(f'Unerwarteter Menüaufruf bei RVA {rva:x}.')
    out = ROOT / 'build'
    out.mkdir(parents=True, exist_ok=True)
    lines = ['#pragma once', '// Generated locally; do not commit.',
             'struct PatchSite { unsigned long long rva; size_t length; unsigned char bytes[32]; };',
             'inline constexpr unsigned char expectedExeHash[] = {' +
             ','.join(f'0x{b:02x}' for b in bytes.fromhex(EXPECTED)) + '};',
             'inline constexpr PatchSite patchSites[] = {']
    for rva, length, prefix in patches[:len(SITES)]:
        lines.append('    {0x%x, %d, {%s}},' % (rva, length, ','.join(f'0x{b:02x}' for b in prefix)))
    lines.append('};')
    lines.append('inline constexpr uintptr_t menuRatingReturns[] = {' +
                 ','.join(hex(rva + 5) for rva in MENU_CALLS) + '};')
    (out / 'depth3_version.h').write_text('\n'.join(lines) + '\n', encoding='ascii')
    metadata = {'exeSha256': EXPECTED, 'app': '1.03.3', 'defaultTestDepth': 3,
                'runtimeConfiguration': 'labyrinth-depth.ini',
                'patchRvas': [hex(rva) for rva, _ in SITES],
                'menuRatingReturnRvas': [hex(rva + 5) for rva in MENU_CALLS]}
    (out / 'version.json').write_text(json.dumps(metadata, indent=2) + '\n', encoding='utf-8')
    print('Native DLL: EXE-Hash, Flag-Brücke und Menüaufrufe geprüft.')


if __name__ == '__main__':
    main()
