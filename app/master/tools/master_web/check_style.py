"""Check C++ sources. By default scan master_web and its generated assets."""
from pathlib import Path
import re
import sys
import unicodedata


def columns(line):
    size = 0
    for char in line:
        if char == '\t':
            size += 8 - size % 8
        elif not unicodedata.combining(char):
            size += 2 if unicodedata.east_asian_width(char) in 'WF' else 1
    return size


# Skip comments, macros and literals when matching C++ braces.
tokens = re.compile(
    r'(?P<skip>//[^\n]*|/\*.*?\*/|^[ \t]*\#(?:\\\n|[^\n])*)'
    r'|R"([^\s()]{0,16})\(.*?\)\2"'
    r'|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\''
    r'|public:|protected:|private:|\w+|\S', re.M | re.S)


def functions(text):
    """Count signature through closing brace, including nested lambdas."""
    stack = []
    start = None
    parens = False
    line, offset = 1, 0
    for match in tokens.finditer(text):
        line += text.count('\n', offset, match.start())
        offset = match.start()
        if match.group('skip'):
            continue
        word = match.group()
        if word == '{':
            stack.append(start if parens else None)
        elif word == '}':
            if not stack:
                raise ValueError(f'unmatched closing brace at {line}')
            first = stack.pop()
            if first:
                yield first, line - first + 1
        elif word not in (';', 'public:', 'protected:', 'private:'):
            start = start or line
            parens |= word == '('
            continue
        start = None
        parens = False
    if stack:
        raise ValueError('unmatched opening brace')


def check(files):
    errors = []
    width = indent = 0
    longest = (0, '')
    for path in files:
        text = path.read_text(encoding='utf-8')
        for number, line in enumerate(text.splitlines(), 1):
            size = columns(line)
            prefix = columns(line[:len(line) - len(line.lstrip())])
            width = max(width, size)
            indent = max(indent, prefix)
            if size > 80 or prefix > 32:
                errors.append(f'{path}:{number} width={size} indent={prefix}')
        for start, length in functions(text):
            where = f'{path}:{start}'
            longest = max(longest, (length, where))
            if length > 200:
                errors.append(f'{where} function spans {length} lines')
    print(f'{len(files)} files, max columns {width}, indent {indent}/32, '
          f'longest function {longest[0]} lines at {longest[1]}')
    for error in errors:
        print(error, file=sys.stderr)
    return int(bool(errors))


if __name__ == '__main__':
    sources = [Path(arg) for arg in sys.argv[1:]]
    if not sources:
        sources = [p for p in Path('.').iterdir()
                   if p.suffix in ('.cpp', '.h')]
    sys.exit(check(sorted(sources)))
