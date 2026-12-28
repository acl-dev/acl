"""Run after make. Exercise the installed tree from an unrelated cwd."""
import http.client
import json
import os
import shutil
import socket
import subprocess
import tempfile
import time
from pathlib import Path


def check_help(port, home, source):
    def api(cmd, doc=None, status=200, token='a' * 64):
        payload = dict(cmd=cmd, node='local')
        if doc is not None:
            payload['doc'] = doc
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=3)
        try:
            conn.request('POST', '/api', json.dumps(payload), {
                'Authorization': 'Bearer ' + token,
                'Content-Type': 'application/json'})
            response = conn.getresponse()
            assert response.status == status, (cmd, doc, response.status)
            return response.read()
        finally:
            conn.close()

    docs = home / 'doc'
    api('help_list', status=401, token='')
    api('help_read', 'README.md', 401, token='')
    api('help_list', status=404)
    docs.mkdir()
    paths = list((source.parents[1] / 'doc').glob('*.md'))
    for path in paths:
        shutil.copyfile(path, docs / path.name)
    (docs / 'private.txt').write_text('private')
    (docs / 'link.md').symlink_to(docs / 'private.txt')
    (docs / '.hidden.md').write_text('hidden')
    (docs / 'too-big.md').write_bytes(b'a' * (1024 * 1024 + 1))
    os.link(docs / 'private.txt', docs / 'hardlink.md')
    listing = json.loads(api('help_list'))
    assert {x['name'] for x in listing['data']} == {p.name for p in paths}
    for path in paths:
        assert api('help_read', path.name) == path.read_bytes()
    for name in ('../test.md', '/README.md', 'sub/file.md'):
        api('help_read', name, 400)
    for name in ('link.md', 'private.txt', '.hidden.md', 'missing.md',
                 'too-big.md', 'hardlink.md'):
        api('help_read', name, 404)
    (docs / 'README.md').write_text('# Updated')
    assert api('help_read', 'README.md') == b'# Updated'
    print('OK authenticated help, bilingual content and path restrictions')


def check(tmp):
    source = Path(__file__).resolve().parent
    subprocess.run(['sh', 'setup.sh', tmp, '/opt/soft/acl-master'],
                   cwd=source, check=True)
    home = tmp / 'opt/soft/acl-master'
    web = home / 'conf/web'
    cfg_text = (home / 'conf/service/master_web.cf').read_text()
    assert 'web_root = /opt/soft/acl-master/conf/web' in cfg_text
    assert 'web_doc_root = /opt/soft/acl-master/doc' in cfg_text
    assert not (home / 'web').exists()
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    cfg = tmp / 'test.cf'
    access = tmp / 'test.access'
    access.write_text(f'node local {tmp}/offline.sock\n'
                      f'user test viewer local {"a" * 64}\n')
    access.chmod(0o600)
    cfg.write_text(f'web_access_file = {access}\nweb_doc_root = {home}/doc\n')
    server = subprocess.Popen([home / 'sbin/master_web', 'alone', cfg,
                               f'127.0.0.1|{port}'], cwd=tmp)

    def get(url, status=200):
        conn = http.client.HTTPConnection('127.0.0.1', port, timeout=3)
        try:
            conn.request('GET', url)
            response = conn.getresponse()
            assert response.status == status, (url, response.status)
            return response.read()
        finally:
            conn.close()

    try:
        for _ in range(80):
            assert server.poll() is None
            try:
                assert get('/health') == b'ok\n'
                break
            except ConnectionRefusedError:
                time.sleep(0.05)
        for name in ('index.html', 'style.css', 'app.js', 'en.js', 'logo.svg',
                     'help.js', 'markdown-it.min.js'):
            assert get('/' + name) == (source / 'web' / name).read_bytes()
        check_help(port, home, source)
        get('/doc/README.md', 404)
        assert get('/') == get('/index.html')
        (web / 'index.html').write_bytes(b'updated')
        assert get('/') == b'updated'
        (web / 'private').write_bytes(b'private')
        get('/private', 404)
        (web / 'app.js').unlink()
        get('/app.js', 404)
        (web / 'app.js').symlink_to(web / 'private')
        get('/app.js', 404)
        print('OK installed assets, live refresh, missing files and symlinks')
    finally:
        server.terminate()
        server.wait(timeout=5)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        check(Path(folder))
