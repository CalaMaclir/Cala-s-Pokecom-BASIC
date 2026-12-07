#!/usr/bin/env python3
"""Deterministic 8/16 x 16 BDF -> CPF16 v1 converter and validator (stdlib only)."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib

ROOT = Path(__file__).resolve().parents[1]
MAGIC = b'CPF16\0\0\0'
HEADER = 128

def codepoint(value: int, charset: str) -> int | None:
    if value < 0:
        return None
    if charset == 'jis0208':
        hi, lo = value >> 8, value & 255
        if not (0x21 <= hi <= 0x7e and 0x21 <= lo <= 0x7e):
            return None
        try:
            return ord(bytes([hi + 128, lo + 128]).decode('euc_jp'))
        except UnicodeDecodeError:
            return None
    if charset == 'jis0201':
        if 0xa1 <= value <= 0xdf:
            return 0xff61 + value - 0xa1
        return value if value < 128 else None
    if value > 0x10ffff or 0xd800 <= value <= 0xdfff:
        return None
    return value

def bdf(path: Path, charset: str = 'auto') -> tuple[dict, int]:
    lines = path.read_bytes().decode('latin-1').splitlines()
    registry = next((s for s in lines if s.startswith('CHARSET_REGISTRY ')), '')
    if charset == 'auto':
        charset = 'jis0208' if 'JISX0208' in registry else 'jis0201' if 'JISX0201' in registry else 'unicode'
    glyphs, missing = {}, 0
    current, bitmap, in_bitmap = {}, [], False
    for line in lines:
        words = line.split()
        if not words:
            continue
        key = words[0]
        if key == 'STARTCHAR':
            current, bitmap, in_bitmap = {}, [], False
        elif key == 'ENCODING':
            current['encoding'] = int(words[1])
        elif key == 'BBX':
            current['bbx'] = tuple(map(int, words[1:5]))
        elif key == 'DWIDTH':
            current['width'] = int(words[1])
        elif key == 'BITMAP':
            in_bitmap = True
        elif key == 'ENDCHAR':
            in_bitmap = False
            cp = codepoint(current.get('encoding', -1), charset)
            if cp is None:
                missing += 1
                continue
            width = current.get('width', 0)
            gw, gh, gx, gy = current.get('bbx', (0, 0, 0, 0))
            if width not in (8, 16) or gh > 16 or gw > width or len(bitmap) != gh:
                raise ValueError(f'{path}: unsupported glyph U+{cp:04X}')
            # BDF baseline is 14px, with a 2px descender. Crop only blank space.
            rows = [0] * 16
            for y, bits in enumerate(bitmap):
                top = 14 - gy - gh + y
                for x in range(gw):
                    if bits & (1 << (((gw + 7) // 8) * 8 - 1 - x)):
                        xx = gx + x
                        if not (0 <= top < 16 and 0 <= xx < width):
                            raise ValueError(f'{path}: bitmap outside fixed cell U+{cp:04X}')
                        rows[top] |= 1 << (width - 1 - xx)
            pixels = b''.join(row.to_bytes(width // 8, 'big') for row in rows)
            if cp in glyphs:
                raise ValueError(f'{path}: duplicate U+{cp:04X}')
            glyphs[cp] = (width, pixels)
        elif in_bitmap:
            bitmap.append(int(words[0], 16))
    if not glyphs:
        raise ValueError(f'{path}: no supported glyphs')
    return glyphs, missing

def convert(sources: list[Path], output: Path, name: str, style: str, charset='auto') -> dict:
    glyphs, missing = {}, 0
    for source in sources:
        data, skipped = bdf(source, charset)
        overlap = glyphs.keys() & data.keys()
        if overlap:
            raise ValueError(f'duplicate mapping across sources: U+{min(overlap):04X}')
        glyphs.update(data)
        missing += skipped
    for text, limit in ((name, 48), (style, 16)):
        if not text or len(text.encode('ascii')) >= limit or any(ord(c)<32 or ord(c)>126 for c in text):
            raise ValueError('font name/style must be bounded printable ASCII')
    count = len(glyphs)
    if count > 65536:
        raise ValueError('too many glyphs')
    offset = HEADER + count * 12
    mapping, pixels = bytearray(), bytearray()
    for cp, (width, bitmap) in sorted(glyphs.items()):
        mapping += struct.pack('<IIB3x', cp, offset + len(pixels), width)
        pixels += bitmap
    size = offset + len(pixels)
    header = bytearray(HEADER)
    struct.pack_into('<8sHH6I4B', header, 0, MAGIC, 1, HEADER, 0, count, HEADER, offset, size, 0, 8, 16, 16, 0)
    header[40:40+len(name)] = name.encode('ascii')
    header[88:88+len(style)] = style.encode('ascii')
    result = header + mapping + pixels
    crc = zlib.crc32(result)
    struct.pack_into('<I', result, 32, crc)
    validate(bytes(result))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(result)
    return {'font': name, 'glyph_count': count, 'mapping_count': count, 'file_size': size,
            'crc32': f'{crc:08X}', 'missing_glyphs': missing,
            'sha256': hashlib.sha256(result).hexdigest()}

def validate(data: bytes) -> dict:
    if len(data)<HEADER or len(data)>3*1024*1024:
        raise ValueError('bad size')
    magic, version, header, flags, count, mapping, bitmap, size, crc, hw, fw, height, reserved = struct.unpack_from('<8sHH6I4B', data)
    if magic != MAGIC or version != 1 or header != HEADER or flags or not 0 < count <= 65536:
        raise ValueError('bad magic/version/flags/count')
    if mapping != HEADER or bitmap != HEADER + count*12 or bitmap > size or size != len(data) or (hw,fw,height,reserved)!=(8,16,16,0) or any(data[104:128]):
        raise ValueError('bad layout')
    for field in (data[40:88],data[88:104]):
        if b'\0' not in field:
            raise ValueError('unterminated metadata')
        value, padding = field.split(b'\0',1)
        if any(padding) or any(c<32 or c>126 for c in value):
            raise ValueError('bad metadata')
    if not data[40]:
        raise ValueError('empty name')
    if zlib.crc32(data[:32]+bytes(4)+data[36:]) != crc:
        raise ValueError('CRC error')
    previous, expected = -1, bitmap
    for i in range(count):
        at = mapping+i*12
        cp, offset, width = struct.unpack_from('<IIB',data,at)
        if cp<=previous or cp>0x10ffff or 0xd800<=cp<=0xdfff or offset!=expected or width not in (8,16) or any(data[at+9:at+12]):
            raise ValueError('malformed mapping')
        previous, expected = cp, expected + width*2
    if expected != size:
        raise ValueError('bad bitmap size')
    return {'glyph_count':count, 'file_size':size, 'crc32':f'{crc:08X}'}

def standard(check=False) -> list[dict]:
    source = ROOT / 'third_party/shinonome'
    output = ROOT / 'fonts/CPB/FONTS'
    reports=[]
    import tempfile
    for leaf, bdf_leaf, name, style in (
        ('SHINOGO16.CPF','shnmk16.bdf','Shinonome 16 Gothic','Gothic'),
        ('SHINOMIN16.CPF','shnmk16min.bdf','Shinonome 16 Mincho','Mincho')):
        path=output/leaf
        sources=[source/bdf_leaf,source/'shnm8x16r.bdf']
        with tempfile.TemporaryDirectory() as directory:
            target=Path(directory)/leaf if check else path
            report=convert(sources,target,name,style)
            if check and target.read_bytes()!=path.read_bytes():
                raise ValueError(f'non-reproducible font: {path}')
        report['file']=leaf
        reports.append(report)
    if not check:
        (output/'manifest.json').write_text(json.dumps(reports,indent=2)+'\n',encoding='utf-8')
    elif json.loads((output/'manifest.json').read_text()) != reports:
        raise ValueError('font manifest differs from reproduced font metadata')
    return reports

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sources',nargs='*',type=Path)
    parser.add_argument('-o','--output',type=Path)
    parser.add_argument('--name',default='CPB Custom 16')
    parser.add_argument('--style',default='Regular')
    parser.add_argument('--charset',choices=['auto','unicode','jis0208','jis0201'],default='auto')
    parser.add_argument('--standard',action='store_true')
    parser.add_argument('--check-standard',action='store_true')
    parser.add_argument('--validate',type=Path)
    args=parser.parse_args()
    if args.validate: result=validate(args.validate.read_bytes())
    elif args.standard or args.check_standard: result=standard(args.check_standard)
    elif args.sources and args.output: result=convert(args.sources,args.output,args.name,args.style,args.charset)
    else: parser.error('use --standard, --check-standard, --validate, or source.bdf -o font.CPF')
    print(json.dumps(result,indent=2))

if __name__=='__main__':
    main()
