#!/usr/bin/env python3
"""Convert a Wii U RPX/RPL (Cafe OS ELF) into a plain ELF for REA.

REA's PowerPC lane accepts only standard ELF32 big-endian ET_EXEC files.
RPX/RPL files (`.rpx`, `.rpl`, and WUPS `.wps`) use e_type 0xFE01, OSABI
0xCA, no program headers, and may have zlib-compressed sections (section
flag 0x08000000: a 4-byte big-endian inflated size, then the zlib stream).

This script writes a copy with:
- standard ELF header (ET_EXEC, OSABI 0) and one PT_LOAD segment for every
  allocated, file-backed section, at the section's original virtual address;
- decompressed section data and plain section types;
- RPX relocations applied to the copy (RPL_RELOC_ADDR32 1, LO16 4, HI16 5,
  HA16 6, REL24 10, REL14 11), using the same formulas as the Cafe OS loader
  (Cemu `RPLLoader_ApplySingleReloc`). Out-of-range branches, such as calls
  to imported functions in `.fimport_*` at 0xc0008xxx, get a 16-byte
  far-jump trampoline in a new executable `.tramp` section within branch
  range. Each trampoline is a global function symbol named after the import
  (`nn_nim_QuerySchedulerStatus`, `coreinit_MCP_Open`, ...), so the
  decompiler shows call names and callers;
- .rodata marked read-only (RPX sets SHF_WRITE on it);
- the original .symtab/.strtab and section names when present;
- alignment that keeps each segment congruent (p_vaddr % p_align ==
  p_offset % p_align).

The input file is never changed. Open the output copy in REA with
`open_binary` and `provider_id: "ghidra"`.

Usage: python3 tools/rpx2elf.py <input.rpx|.rpl|.wps> <output.elf>
"""
import os
import struct
import sys
import zlib

SHF_WRITE = 0x1
SHF_ALLOC = 0x2
SHF_EXECINSTR = 0x4
SHF_RPL_ZLIB = 0x08000000
SHT_NULL = 0
SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_STRTAB = 3
SHT_RELA = 4
SHT_NOBITS = 8
SHT_REL = 9
SHT_RPL_EXPORTS = 0x80000001
SHT_RPL_IMPORTS = 0x80000002
SHT_RPL_CRCS = 0x80000003
SHT_RPL_FILEINFO = 0x80000004
ET_EXEC = 2
EM_PPC = 20
EHDR = struct.Struct('>16sHHIIIIIHHHHHH')
SHDR = struct.Struct('>IIIIIIIIII')
PHDR = struct.Struct('>IIIIIIII')
SYM = struct.Struct('>IIIBBH')
RELA = struct.Struct('>IIi')

RPL_RELOC_ADDR32 = 1
RPL_RELOC_LO16 = 4
RPL_RELOC_HI16 = 5
RPL_RELOC_HA16 = 6
RPL_RELOC_REL24 = 10
RPL_RELOC_REL14 = 11
REL24_RANGE = 0x01FFFFFC
TRAMPOLINE_SIZE = 16


def align_up(value, alignment):
    return (value + alignment - 1) & ~(alignment - 1)


def section_alignment(section, loaded):
    """Pick an alignment that divides the address (so segment congruence holds)."""
    align = section['align']
    if align <= 0 or (align & (align - 1)) != 0:
        align = 4
    align = min(max(align, 4), 4096)
    if loaded:
        while align > 1 and section['addr'] % align:
            align //= 2
        if section['addr'] % align:
            align = 1
    return align


def read_cstring(data, offset):
    if data is None or offset < 0 or offset >= len(data):
        return ''
    end = data.find(b'\0', offset)
    if end < 0:
        end = len(data)
    return data[offset:end].decode('latin1')


def parse_symbols_from(symtab, sections):
    """Return [(name, value, size, info, other, shndx)] for one .symtab."""
    if symtab is None or symtab['orig_type'] != SHT_SYMTAB or symtab['data'] is None:
        return []
    if symtab['link'] >= len(sections):
        return []
    strtab = sections[symtab['link']]
    strings = strtab['data'] or b''
    symbols = []
    data = symtab['data']
    for offset in range(0, len(data) - SYM.size + 1, SYM.size):
        name, value, size, info, other, shndx = SYM.unpack_from(data, offset)
        symbols.append((read_cstring(strings, name), value, size, info, other, shndx))
    return symbols


def parse_symbols(sections):
    for symtab in sections:
        if symtab['orig_type'] == SHT_SYMTAB:
            return parse_symbols_from(symtab, sections)
    return []


def import_library(sections, symbols, shndx):
    """Library name of an import section (first string after its 8-byte header)."""
    if 0 <= shndx < len(sections):
        section = sections[shndx]
        if section['orig_type'] == SHT_RPL_IMPORTS and section['data'] is not None:
            return read_cstring(section['data'], 8)
    return ''


def friendly_import_name(mangled, library):
    """Short readable name for a CodeWarrior-mangled import symbol."""
    if not mangled:
        return None
    name = mangled
    rest = ''
    if name.startswith('__ct__'):
        short, rest = 'ctor', name[6:]
    elif name.startswith('__dt__'):
        short, rest = 'dtor', name[6:]
    else:
        short, sep, rest = name.partition('__')
        if not sep:
            rest = ''
    parts = []
    if rest.startswith('Q'):
        pos = 1
        digits = ''
        while pos < len(rest) and rest[pos].isdigit():
            digits += rest[pos]
            pos += 1
        if digits:
            count = int(digits)
            if pos < len(rest) and rest[pos] == '_':
                pos += 1
            ok = True
            for _ in range(count):
                num = ''
                while pos < len(rest) and rest[pos].isdigit():
                    num += rest[pos]
                    pos += 1
                if not num:
                    ok = False
                    break
                length = int(num)
                part = rest[pos:pos + length]
                if len(part) != length:
                    ok = False
                    break
                parts.append(part)
                pos += length
            if not ok:
                parts = []
    if parts:
        base = '_'.join(parts + ([short] if short else []))
    else:
        base = (library + '_' if library else '') + name.lstrip('_')
    cleaned = ''.join(ch if (ch.isalnum() or ch == '_') else '_' for ch in base)
    return cleaned or None


def trampoline_code(dest):
    """Far jump through r11/ctr, same sequence as Cemu's loader."""
    lo = dest & 0xFFFF
    ha = ((dest >> 16) + ((dest >> 15) & 1)) & 0xFFFF
    return struct.pack('>IIII',
                       (14 << 26) | (11 << 21) | lo,
                       (15 << 26) | (11 << 21) | (11 << 16) | ha,
                       0x7D6903A6,  # mtctr r11
                       0x4E800420)  # bctr


def load_ranges(sections):
    ranges = []
    for section in sections:
        if (section['flags'] & SHF_ALLOC) and section['addr'] != 0 and section['size']:
            ranges.append((section['addr'], section['addr'] + section['size']))
    ranges.sort()
    merged = []
    for start, end in ranges:
        if merged and start <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], end))
        else:
            merged.append((start, end))
    return merged


def pick_trampoline_base(ranges, size, call_sites):
    """Find a free 64 KB-aligned block within REL24 range of every call site."""
    min_p, max_p = min(call_sites), max(call_sites)

    def reachable(base):
        return (max_p - base <= REL24_RANGE and base - min_p <= REL24_RANGE
                and abs((base + size - 1) - min_p) <= REL24_RANGE
                and abs((base + size - 1) - max_p) <= REL24_RANGE)

    gaps = []
    cursor = 0
    for start, end in ranges:
        if start > cursor:
            gaps.append((cursor, start))
        cursor = max(cursor, end)
    gaps.append((cursor, 0xFFFFFF00))
    for gap_start, gap_end in gaps:
        for raw in (align_up(gap_start, 0x10000),
                    align_up(max(gap_start, max_p + 1), 0x10000)):
            if raw + size <= gap_end and reachable(raw):
                return raw
    raise ValueError('no reachable address for import trampolines')


def apply_relocations(sections, shstr_index):
    """Apply RPX RELA sections in place and add named import trampolines."""
    symbols = parse_symbols(sections)
    relas = []
    for index, section in enumerate(sections):
        if section['orig_type'] == SHT_RELA and section['data']:
            relas.append((index, section))
    if not relas:
        return 0, 0

    # Pass 1: apply all in-range relocations, collect far branches.
    buffers = {}        # target section index -> bytearray being patched
    far = {}            # dest -> {'name': ..., 'sites': [(section index, off, p)]}
    far_order = []
    count = 0
    for index, rela in relas:
        if rela['link'] >= len(sections) or sections[rela['link']]['orig_type'] != SHT_SYMTAB:
            raise ValueError('relocation section %d has no symbol table' % index)
        rel_symbols = parse_symbols_from(sections[rela['link']], sections)
        target_index = rela['info']
        if target_index >= len(sections):
            raise ValueError('relocation section %d: bad target section' % index)
        target = sections[target_index]
        if target_index not in buffers:
            if target['data'] is None:
                raise ValueError('relocation section %d: target section has no data' % index)
            buffers[target_index] = bytearray(target['data'])
        buf = buffers[target_index]
        for offset in range(0, len(rela['data']) - RELA.size + 1, RELA.size):
            r_offset, r_info, r_addend = RELA.unpack_from(rela['data'], offset)
            r_type = r_info & 0xFF
            r_sym = r_info >> 8
            if r_type == 0:
                continue
            if r_sym >= len(rel_symbols):
                raise ValueError('relocation at %#x: bad symbol index %d' % (r_offset, r_sym))
            name, value, _, _, _, shndx = rel_symbols[r_sym]
            dest = (value + r_addend) & 0xFFFFFFFF
            at = r_offset - target['addr']
            if at < 0 or at + 2 > len(buf):
                raise ValueError('relocation at %#x is outside %s' % (r_offset, target['name']))
            if r_type == RPL_RELOC_ADDR32:
                if at + 4 > len(buf):
                    raise ValueError('ADDR32 relocation at %#x is outside section' % r_offset)
                struct.pack_into('>I', buf, at, dest)
            elif r_type == RPL_RELOC_LO16:
                struct.pack_into('>H', buf, at, dest & 0xFFFF)
            elif r_type == RPL_RELOC_HI16:
                struct.pack_into('>H', buf, at, (dest >> 16) & 0xFFFF)
            elif r_type == RPL_RELOC_HA16:
                struct.pack_into('>H', buf, at, ((dest >> 16) + ((dest >> 15) & 1)) & 0xFFFF)
            elif r_type == RPL_RELOC_REL24:
                if at + 4 > len(buf):
                    raise ValueError('REL24 relocation at %#x is outside section' % r_offset)
                distance = (dest - r_offset) & 0xFFFFFFFF
                if distance & 3:
                    raise ValueError('unaligned REL24 relocation at %#x' % r_offset)
                if (distance >> 25) not in (0, 0x7F):
                    entry = far.get(dest)
                    if entry is None:
                        entry = {
                            'name': friendly_import_name(name, import_library(sections, rel_symbols, shndx)),
                            'original': name,
                            'sites': [],
                        }
                        far[dest] = entry
                        far_order.append(dest)
                    entry['sites'].append((target_index, at, r_offset))
                else:
                    word = struct.unpack_from('>I', buf, at)[0]
                    word = (word & ~0x03FFFFFC) | (distance & 0x03FFFFFC)
                    struct.pack_into('>I', buf, at, word)
            elif r_type == RPL_RELOC_REL14:
                distance = (dest - r_offset) & 0xFFFFFFFF
                if (distance & ~0x7FFF) not in (0xFFFF8000, 0):
                    raise ValueError('REL14 relocation out of range at %#x' % r_offset)
                word = struct.unpack_from('>I', buf, at)[0]
                word = (word & ~0xFFFC) | (distance & 0xFFFC)
                struct.pack_into('>I', buf, at, word)
            else:
                raise ValueError('unsupported relocation type %d at %#x' % (r_type, r_offset))
            count += 1

    if not far_order:
        for target_index, buf in buffers.items():
            sections[target_index]['data'] = bytes(buf)
        return count, 0

    # Pass 2: build the trampoline section and point far branches at it.
    call_sites = [site[2] for dest in far_order for site in far[dest]['sites']]
    size = len(far_order) * TRAMPOLINE_SIZE
    base = pick_trampoline_base(load_ranges(sections), size, call_sites)
    tramp_data = bytearray()
    tramp_symbols = []
    used_names = set()

    for dest in far_order:
        entry = far[dest]
        address = base + len(tramp_data)
        tramp_data += trampoline_code(dest)
        name = entry['name'] or 'import_%08x' % dest
        unique = name
        suffix = 2
        while unique in used_names:
            unique = '%s_%d' % (name, suffix)
            suffix += 1
        used_names.add(unique)
        tramp_symbols.append((unique, address, dest))
        for target_index, at, site in entry['sites']:
            distance = address - site
            if abs(distance) > REL24_RANGE:
                raise ValueError('trampoline at %#x is out of range of %#x' % (address, site))
            buf = buffers[target_index]
            word = struct.unpack_from('>I', buf, at)[0]
            word = (word & ~0x03FFFFFC) | (distance & 0x03FFFFFC)
            struct.pack_into('>I', buf, at, word)
    for target_index, buf in buffers.items():
        sections[target_index]['data'] = bytes(buf)

    # Symbols need a section index; append the .tramp section first.
    if shstr_index is None or shstr_index >= len(sections):
        raise ValueError('no section-name string table')
    shstr = sections[shstr_index]
    if shstr['data'] is None:
        shstr['data'] = b''
    section_name_off = len(shstr['data'])
    shstr['data'] = shstr['data'] + b'.tramp\0'
    shstr['size'] = len(shstr['data'])

    tramp_index = len(sections)
    sections.append({
        'name': section_name_off, 'type': SHT_PROGBITS, 'orig_type': SHT_PROGBITS,
        'flags': SHF_ALLOC | SHF_EXECINSTR, 'addr': base, 'data': bytes(tramp_data),
        'size': len(tramp_data), 'link': 0, 'info': 0, 'align': 16, 'entsize': 0,
    })

    symtab = next(s for s in sections if s['orig_type'] == SHT_SYMTAB)
    strtab = sections[symtab['link']]
    if strtab['data'] is None:
        strtab['data'] = b''
    strings = bytearray(strtab['data'])
    new_syms = bytearray()
    for name, address, _ in tramp_symbols:
        name_off = len(strings)
        strings += name.encode('latin1', 'replace') + b'\0'
        new_syms += SYM.pack(name_off, address, TRAMPOLINE_SIZE, 0x12, 0, tramp_index)
    strtab['data'] = bytes(strings)
    strtab['size'] = len(strings)
    symtab['data'] = symtab['data'] + bytes(new_syms)
    symtab['size'] = len(symtab['data'])
    return count, len(far_order)


def convert(src, dst):
    with open(src, 'rb') as f:
        data = f.read()
    if len(data) < EHDR.size:
        raise ValueError('file is smaller than an ELF header')
    (ident, e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags,
     e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx) = EHDR.unpack_from(data, 0)
    if ident[:4] != b'\x7fELF' or ident[4] != 1 or ident[5] != 2:
        raise ValueError('not a 32-bit big-endian ELF')
    if e_machine != EM_PPC:
        raise ValueError('not PowerPC (e_machine=%d)' % e_machine)
    if e_type == ET_EXEC and e_phnum > 0:
        raise ValueError('already a standard ET_EXEC ELF with program headers')
    if e_shentsize != SHDR.size or e_shnum == 0:
        raise ValueError('bad section header table')
    if e_shoff + e_shnum * SHDR.size > len(data):
        raise ValueError('section header table runs past end of file')

    sections = []
    for i in range(e_shnum):
        name, stype, flags, addr, off, size, link, info, align, entsize = SHDR.unpack_from(
            data, e_shoff + i * SHDR.size)
        payload = None
        if stype not in (SHT_NULL, SHT_NOBITS) and size:
            raw = data[off:off + size]
            if len(raw) != size:
                raise ValueError('section %d runs past end of file' % i)
            if flags & SHF_RPL_ZLIB:
                if len(raw) < 4:
                    raise ValueError('section %d has a short zlib header' % i)
                expected = struct.unpack_from('>I', raw, 0)[0]
                try:
                    payload = zlib.decompress(raw[4:])
                except zlib.error as exc:
                    raise ValueError('section %d: bad zlib data: %s' % (i, exc))
                if len(payload) != expected:
                    raise ValueError('section %d inflated to %d bytes, expected %d'
                                     % (i, len(payload), expected))
            else:
                payload = raw
        sections.append({
            'name': name, 'type': stype, 'orig_type': stype,
            'flags': flags & ~SHF_RPL_ZLIB,
            'addr': addr, 'data': payload,
            'size': len(payload) if payload is not None else size,
            'link': link, 'info': info, 'align': align, 'entsize': entsize,
        })

    # RPX/RPL sets SHF_WRITE on .rodata; force it read-only for better analysis.
    names = None
    if 0 <= e_shstrndx < len(sections):
        names = sections[e_shstrndx]['data']
        if names is not None:
            for section in sections:
                start = section['name']
                end = names.find(b'\0', start) if start < len(names) else -1
                if end > start and names[start:end] == b'.rodata':
                    section['flags'] &= ~SHF_WRITE

    # Apply relocations while section roles are still the original ones.
    reloc_count, tramp_count = apply_relocations(sections, e_shstrndx)

    # Symbol and string tables are file metadata, not mapped memory.
    for section in sections:
        if section['orig_type'] in (SHT_SYMTAB, SHT_STRTAB):
            section['flags'] &= ~SHF_ALLOC
            section['addr'] = 0

    # Cafe OS section types and relocation sections become plain data for the
    # ELF loader. Relocations were applied above, so the ELF loader must not
    # apply them a second time.
    for section in sections:
        if section['orig_type'] in (SHT_RPL_EXPORTS, SHT_RPL_IMPORTS, SHT_RPL_CRCS,
                                    SHT_RPL_FILEINFO, SHT_REL, SHT_RELA):
            section['type'] = SHT_PROGBITS

    shnum = len(sections)
    loads = []
    for section in sections:
        loaded = (section['flags'] & SHF_ALLOC) != 0 and section['addr'] != 0
        section['palign'] = section_alignment(section, loaded)
        if loaded:
            loads.append(section)

    cursor = align_up(EHDR.size + len(loads) * PHDR.size, 16)
    for section in sections:
        if section['type'] == SHT_NULL:
            section['off'] = 0
            continue
        cursor = align_up(cursor, section['palign'])
        section['off'] = cursor
        if section['data'] is not None:
            cursor += len(section['data'])
    shoff = align_up(cursor, 16)
    out = bytearray(shoff + shnum * SHDR.size)

    ident = b'\x7fELF' + bytes([1, 2, 1, 0, 0]) + bytes(7)
    EHDR.pack_into(out, 0, ident, ET_EXEC, EM_PPC, 1, e_entry, EHDR.size, shoff,
                   e_flags, EHDR.size, PHDR.size, len(loads), SHDR.size, shnum, e_shstrndx)

    for i, section in enumerate(sections):
        SHDR.pack_into(out, shoff + i * SHDR.size, section['name'], section['type'],
                       section['flags'], section['addr'], section['off'], section['size'],
                       section['link'], section['info'], section['align'], section['entsize'])
        if section['data'] is not None:
            out[section['off']:section['off'] + len(section['data'])] = section['data']

    phoff = EHDR.size
    for section in loads:
        pflags = 4
        if section['flags'] & SHF_WRITE:
            pflags |= 2
        if section['flags'] & SHF_EXECINSTR:
            pflags |= 1
        filesz = 0 if section['data'] is None else len(section['data'])
        PHDR.pack_into(out, phoff, 1, section['off'], section['addr'], section['addr'],
                       filesz, section['size'], pflags, section['palign'])
        phoff += PHDR.size

    with open(dst, 'wb') as f:
        f.write(out)
    return len(loads), shnum, len(out), reloc_count, tramp_count


def main(argv):
    if len(argv) != 3:
        print('usage: rpx2elf.py <input.rpx|.rpl|.wps> <output.elf>', file=sys.stderr)
        return 2
    src, dst = argv[1], argv[2]
    if os.path.abspath(src) == os.path.abspath(dst):
        print('error: output must be a different file; the input is never changed', file=sys.stderr)
        return 2
    try:
        os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
        nph, nsh, total, nrel, ntramp = convert(src, dst)
    except (OSError, ValueError) as exc:
        print('error: %s' % exc, file=sys.stderr)
        return 1
    print('wrote %s: %d PT_LOAD segments, %d sections, %d bytes, %d relocations, %d import trampolines'
          % (dst, nph, nsh, total, nrel, ntramp))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
