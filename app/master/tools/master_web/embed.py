"""Bundle the UI independently of the daemon working directory."""
from pathlib import Path
import json
import sys


def literal(symbol, text):
    """Wrap adjacent C++ literals without splitting characters or escapes."""
    yield f'static const char {symbol}[] =\n'
    line = ''
    size = 0
    for char in text:
        escaped = r'\?' if char == '?' else json.dumps(
            char, ensure_ascii=False)[1:-1]
        width = len(escaped.encode('utf-8'))
        if size + width > 68:
            yield f'\t"{line}"\n'
            line = ''
            size = 0
        line += escaped
        size += width
    yield f'\t"{line}";\n'


root = Path(__file__).parent / 'web'
assets = [('index.html', 'html'), ('style.css', 'css'), ('app.js', 'js'),
          ('en.js', 'en_js')]
with Path(sys.argv[1]).open('w', encoding='utf-8') as out:
    for file, symbol in assets:
        text = (root / file).read_text(encoding='utf-8')
        out.writelines(literal(symbol, text))
        if symbol == 'html':
            logo = text.split('<symbol id="logo"', 1)[1].split('</symbol>')[0]
            svg = '<svg xmlns="http://www.w3.org/2000/svg"' + logo + '</svg>'
            out.writelines(literal('logo', svg))
