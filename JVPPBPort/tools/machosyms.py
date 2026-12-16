#!/usr/bin/env python3
# JVPPBPort, iOS build: rewrites data2c.py's / syms2s.py's GNU-style assembly
# (JVPPBPort/gen/*.s, written for Linux's assembler) as Mach-O assembly for
# Apple's assembler.
#
# Mach-O puts an underscore before every C name (gMain is _gMain), so every
# symbol these data files define or refer to gets one; C code then finds the
# tables, RAM variables and aliases under the names it expects. Everything
# else is directive syntax:
#
#   .section .data / .data.rel.ro  ->  .section __DATA,__data
#   .bss / .section .bss           ->  .section __DATA,__bss
#   .weak NAME                     ->  .weak_definition _NAME
#   .balign N                      ->  .p2align log2(N)
#   .note.GNU-stack                ->  removed
#   full-line # comments           ->  // comments
#
# Usage: machosyms.py IN.s OUT.s
import re
import sys

IDENT = re.compile(r'(?<![A-Za-z0-9_$.])([A-Za-z_][A-Za-z0-9_]*)')


def symbol(name):
    return name if name.startswith('_') else '_' + name


def expr_symbols(expr):
    # Hex numbers (0x...) don't match (the x follows a digit); '.' and
    # numbers are left alone.
    return IDENT.sub(lambda m: symbol(m.group(1)), expr)


def align_to_p2align(match):
    n = int(match.group(1))
    if n > 0 and (n & (n - 1)) == 0:
        return f'\t.p2align {n.bit_length() - 1}'
    return match.group(0)


def translate(text):
    out = []
    for line in text.split('\n'):
        stripped = line.strip()
        if 'note.GNU-stack' in line:
            continue
        if stripped.startswith('#'):
            out.append('//' + line.lstrip()[1:])
            continue
        if stripped in ('.data', '.section .data', '.section .data.rel.ro'):
            out.append('\t.section __DATA,__data')
            continue
        if stripped in ('.bss', '.section .bss'):
            out.append('\t.section __DATA,__bss')
            continue
        m = re.match(r'^(\s*)\.weak\s+(\w+)\s*$', line)
        if m:
            out.append(f'{m.group(1)}.weak_definition {symbol(m.group(2))}')
            continue
        m = re.match(r'^(\s*)\.globl\s+(\w+)\s*$', line)
        if m:
            out.append(f'{m.group(1)}.globl {symbol(m.group(2))}')
            continue
        m = re.match(r'^(\s*)\.set\s+(\w+)\s*,\s*(.*)$', line)
        if m:
            out.append(f'{m.group(1)}.set {symbol(m.group(2))}, {expr_symbols(m.group(3))}')
            continue
        m = re.match(r'^(\s*)\.(quad|long|short|word|byte)\s+(.*)$', line)
        if m:
            # Lists like ".long 0x52d918, 0x10" and symbol expressions both
            # work through expr_symbols (numbers are untouched).
            out.append(f'{m.group(1)}.{m.group(2)} {expr_symbols(m.group(3))}')
            continue
        m = re.match(r'^([A-Za-z_]\w*):\s*$', line)
        if m:
            out.append(symbol(m.group(1)) + ':')
            continue
        m = re.match(r'^\s*\.balign\s+(\d+)\s*$', line)
        if m:
            out.append(align_to_p2align(m))
            continue
        out.append(line)
    return '\n'.join(out)


def main():
    src, dst = sys.argv[1:3]
    with open(src) as f:
        text = f.read()
    with open(dst, 'w') as f:
        f.write(translate(text))


if __name__ == '__main__':
    main()
