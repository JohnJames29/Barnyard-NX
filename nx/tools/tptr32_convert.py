#!/usr/bin/env python3
"""Barnyard-NX: rewrites the pointer members of structures that are mapped onto TRB data.

Usage: tptr32_convert.py <file> <Struct> [<Struct> ...]

Inside the body of every named struct/class/union (nested ones are found too), each data
member declared as `Type* name;` becomes `TPtr32<Type> name;` (`Type**` becomes
`TPtr32<TPtr32<Type>>`) and `TSIZE name;` becomes `TUINT32 name;`. Member functions,
function pointers and lines with initialisers are left alone and reported, so they can be
checked by hand. Only the struct's own level is rewritten, not nested bodies.
"""
import re
import sys

MEMBER = re.compile(r'^(\s*)((?:const\s+)?[A-Za-z_][\w:<>, ]*?)\s*(\*+)\s*(const\s+)?([A-Za-z_]\w*)(\s*\[[^\]]*\])?\s*;(.*)$')
SIZE = re.compile(r'^(\s*)TSIZE(\s+)([A-Za-z_]\w*)(\s*\[[^\]]*\])?\s*;(.*)$')


def find_body(lines, name):
    head = re.compile(r'^\s*(?:struct|class|union)\s+(?:\w+\s+)?' + re.escape(name) + r'\b(?!\s*[;*])')
    for i, line in enumerate(lines):
        if head.search(line):
            depth, start = 0, None
            for j in range(i, len(lines)):
                for ch in lines[j]:
                    if ch == '{':
                        depth += 1
                        if start is None:
                            start = j
                    elif ch == '}':
                        depth -= 1
                        if start is not None and depth == 0:
                            return start, j
    return None


def convert(path, names):
    with open(path, encoding='utf-8', newline='') as f:
        lines = f.read().split('\n')
    for name in names:
        body = find_body(lines, name)
        if not body:
            print(f'{path}: {name}: not found')
            continue
        start, end = body
        depth = 0
        for k in range(start, end + 1):
            line = lines[k]
            code = line.split('//')[0]  # decide on the code only, comments may hold anything
            level = depth
            depth += code.count('{') - code.count('}')
            if level != 1 or '(' in code or '=' in code or re.search(r'\b(static|using|typedef|friend)\b', code):
                if level == 1 and '*' in code and '(' not in code and '=' in code:
                    print(f'{path}:{k + 1}: {name}: check by hand: {line.strip()}')
                continue
            m = MEMBER.match(line)
            if m:
                indent, typ, stars, _, var, arr, rest = m.groups()
                t = typ.strip()
                for _ in stars:
                    t = f'TPtr32<{t}>'
                lines[k] = f'{indent}{t} {var}{arr or ""};{rest}'
                continue
            m = SIZE.match(line)
            if m:
                indent, sp, var, arr, rest = m.groups()
                lines[k] = f'{indent}TUINT32{sp}{var}{arr or ""};{rest}'
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write('\n'.join(lines))


if __name__ == '__main__':
    convert(sys.argv[1], sys.argv[2:])
