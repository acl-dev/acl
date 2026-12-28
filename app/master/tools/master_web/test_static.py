"""Run after make. Exercise the installed tree from an unrelated cwd."""
import http.client
import socket
import subprocess
import tempfile
import time
from pathlib import Path


def check(tmp):
    source = Path(__file__).resolve().parent
    subprocess.run(['sh', 'setup.sh', tmp, '/opt/soft/acl-master'],
                   cwd=source, check=True)
    home = tmp / 'opt/soft/acl-master'
    web = home / 'conf/web'
    cfg_text = (home / 'conf/service/master_web.cf').read_text()
    assert 'web_root = /opt/soft/acl-master/conf/web' in cfg_text
    assert not (home / 'web').exists()
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    cfg = tmp / 'test.cf'
    cfg.write_text('web_access_file = ' + str(tmp / 'test.access') + '\n')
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
        for name in ('index.html', 'style.css', 'app.js', 'en.js', 'logo.svg'):
            assert get('/' + name) == (source / 'web' / name).read_bytes()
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
