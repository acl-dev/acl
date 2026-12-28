"""Smoke test a clean, staged installation. Never use a running instance."""
import http.client
import json
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlencode

PREFIX = '/opt/soft/acl-master'
SERVICES = ('master_web', 'master_ctld', 'master_monitor')


def api(port, token, cmd, expected=200, **data):
    conn = http.client.HTTPConnection('127.0.0.1', port, timeout=8)
    try:
        body = json.dumps(dict(cmd=cmd, node='local', **data))
        headers = {'Authorization': 'Bearer ' + token,
                   'Content-Type': 'application/json'}
        conn.request('POST', '/api', body, headers)
        response = conn.getresponse()
        if cmd == 'metrics':
            assert response.status == expected
            return response.read().decode()
        result = json.loads(response.read())
        assert response.status == result['status'] == expected, (
            cmd, response.status, result.get('msg'))
        return result
    finally:
        conn.close()


def check_services(home):
    public = home / 'var/public'
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(5)
        client.connect(str(public / 'master_ctld.sock'))
        client.sendall(b'GET / HTTP/1.0\r\nHost: localhost\r\n\r\n')
        with http.client.HTTPResponse(client) as response:
            response.begin()
            assert response.status == 200
            assert b'master_ctld' in response.read()
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(5)
        client.connect(str(public / 'monitor.sock'))
        msg = urlencode(dict(path='/bin/true', conf='/test/packaged.cf',
                             ver='none', pid=0, rcpt='admin@localhost',
                             info='resource scope=service group= event=high '
                                  'metric=memory usage_percent=90'))
        client.sendall((msg.replace('+', '%20') + '\r\n').encode())
    log = home / 'var/log/master_monitor'
    for _ in range(60):
        if log.exists() and any('resource_alert=' in line and
                                'packaged.cf' in line for line in
                                log.read_text(errors='replace').splitlines()):
            print('master_ctld HTTP and master_monitor resource alert OK')
            return
        time.sleep(.1)
    raise AssertionError('master_monitor did not log the test alert')


def migrate(call, home):
    targets = ('master_ctld', 'master_monitor')

    def members():
        result = call('group_list')
        assert result['online'] and result['batch']
        return {m['id']: m for m in result['members']}

    def workers():
        rows = call('list')['data']
        return {Path(s['conf']).stem: sorted(p['pid'] for p in s['procs'])
                for s in rows}

    before = workers()
    assert all(len(before[name]) == 1 for name in SERVICES)
    assert not members()['master_web']['can_move']
    for name in targets:
        doc = call('config_read', id=name)
        assert not doc.get('publish')
        text = doc['content']
        end = text.rindex('}')
        updated = text[:end] + '\tmaster_resource_group = tools\n' + text[end:]
        call('config_save', id=name, revision=doc['revision'], content=updated)
    rows = members()
    for name in targets:
        row = rows[name]
        assert row['pending'] and row['can_move'] and not row['active_group']
        assert row['configured_group'] == 'tools'
        call('group_move_check', id=name, group='tools', revision=row['revision'])
    selected = ','.join(i + ':' + rows[i]['revision'] for i in targets)
    call('group_batch_check', id='tools', members=selected)
    tx = call('group_batch_move', id='tools', members=selected)['transaction']
    rows = members()
    for name in targets:
        row = rows[name]
        assert row['active_group'] == 'tools' and not row['pending']
        pid = before[name][0]
        entry = Path(f'/proc/{pid}/cgroup').read_text().strip()
        assert entry.startswith('0::/') and '/group-tools/' in entry
        leaf = Path('/sys/fs/cgroup') / entry[4:]
        assert str(pid) in (leaf / 'cgroup.procs').read_text().split()
        quota, period = map(int, (leaf.parent / 'cpu.max').read_text().split())
        assert quota * 100 == 80 * period
    assert workers() == before
    check_services(home)
    for name in targets:
        call('group_service_move', id=name, group='-', revision=rows[name]['revision'])
    rows = members()
    assert all(not rows[i]['active_group'] and not rows[i]['pending'] for i in targets)
    assert workers() == before
    print('tools batch move, kernel CPU 80%, single detach OK', tx, before)


def exercise(call, home, existing):
    check_services(home)
    entries = {row['id'] for row in call('config_list')['data']}
    assert entries == {'main', *SERVICES}, entries
    for name in sorted(entries):
        key = dict(id=name)
        doc = call('config_read', **key)
        text = doc['content']
        call('config_backup', revision=doc['revision'], **key)
        version = call('config_read', **key)['data'][0]['version']
        edited = text + '\n# test edit\n'
        args = dict(key, content=edited, revision=doc['revision'])
        call('config_save', **args)
        call('config_save', expected=409, **args)
        changed = call('config_read', **key)
        assert changed['content'] == edited
        call('config_restore', revision=changed['revision'],
             version=version, **key)
        assert call('config_read', **key)['content'] == text
        print(name, 'read, backup, save, stale rejection, restore OK')

    result = call('group_list')
    assert {g['id'] for g in result['data']} == set(existing)
    live = bool(result.get('online'))
    if sys.platform == 'linux':
        assert live, 'expected online Linux resource groups'
    prefix = 'group_live_' if live else 'group_'

    def revision(name):
        return next(row['revision'] for row in call('group_list')['data']
                    if row['id'] == name)

    if live:
        call('group_live_create', id='tools',
             content='resource_group = tools\nresource_cpu_percent = 80\n')
        migrate(call, home)
        call('group_live_delete', id='tools', revision=revision('tools'))

    parent = 'resource_group = parent\nresource_cpu_percent = 80\n'
    child = 'resource_group = child\nresource_parent = parent\n'
    call(prefix + 'create', id='parent', content=parent)
    call(prefix + 'create', id='child', content=child)
    call(prefix + 'update', id='parent', revision=revision('parent'),
         content=parent.replace('80', '70'))
    if live:
        # Empty groups are inactive until the first service binds.
        probe = home / 'probe.cf'
        probe.write_text("""master_disable = no
master_service = probe
master_type = none
master_command = /bin/sleep
master_args = 90
master_owner = nobody
master_parent_death_signal = TERM
master_resource_group = child
master_prefork = 1
master_maxproc = 1
""")
        ctl = [home / 'bin/master_ctl', '-s', home / 'var/public/master.sock']
        def control(action):
            subprocess.run(ctl + ['-a', action, '-f', probe], check=True,
                           stdout=subprocess.DEVNULL, timeout=10)
        control('start')
        try:
            stats = call('resource_stat', group='parent')['data']
            row = next(item for item in stats if item.get('group') == 'parent')
            assert row['cpu_limit_percent'] == 70, row
        finally:
            control('stop')
        time.sleep(1)
    for name in ['child', 'parent']:
        call(prefix + 'delete', id=name, revision=revision(name))
    assert {g['id'] for g in call('group_list')['data']} == set(existing)
    print(prefix, 'nested create, quota edit, delete OK')


def test(installed, existing=()):
    service = installed / 'conf/service'
    for directory in (service.parent, service):
        assert not directory.stat().st_mode & 0o022, directory
    if (installed.resolve() == Path(PREFIX).resolve() or
            {p.stem for p in service.iterdir()} != set(SERVICES) or
            {f.name for f in (installed / 'conf/resource').iterdir()} !=
            {name + '.cf' for name in existing}):
        raise ValueError('Use a clean, isolated installation')
    with tempfile.TemporaryDirectory(prefix='aclweb-', dir='/tmp') as tmp:
        home = Path(tmp).resolve()
        for directory in ['conf', 'libexec', 'sbin', 'bin']:
            shutil.copytree(installed / directory, home / directory)
        for directory in ['log', 'pid', 'private', 'public']:
            (home / 'var' / directory).mkdir(parents=True)
        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            port = sock.getsockname()[1]
        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            ctl_port = sock.getsockname()[1]
        conf = home / 'conf'
        assert (conf / 'resource').stat().st_mode & 0o777 == 0o700
        for name in ['main.cf', *(f'service/{s}.cf' for s in SERVICES),
                     'master_web.access',
                     'master_web.access.deploy']:
            path = conf / name
            if name.startswith('master_web.access'):
                assert path.stat().st_mode & 0o777 == 0o600
            text = path.read_text().replace(PREFIX, str(home))
            assert '{install_path}' not in text
            text = text.replace('127.0.0.1:8290', f'127.0.0.1:{ctl_port}')
            path.write_text(text.replace('127.0.0.1|8088', f'127.0.0.1|{port}'))
        assert (conf / 'master_web.access.deploy').read_text().strip() == (
            f'groups local {home}/conf/resource')
        token = next(row.split()[4] for row in
                     (conf / 'master_web.access').read_text().splitlines()
                     if row.startswith('user admin '))
        def call(cmd, **data):
            return api(port, token, cmd, **data)
        log = home / 'var/log/acl_master'
        proc = subprocess.Popen([home / 'libexec/acl_master', '-k', '-c',
                                 conf, '-l', log], cwd=home)
        try:
            for _ in range(100):
                assert proc.poll() is None, proc.returncode
                try:
                    call('group_list')
                    break
                except (OSError, http.client.HTTPException):
                    time.sleep(.1)
            if not existing:
                metrics = call('metrics')
                assert 'acl_master_resource_info{' in metrics
                assert 'master_web.cf' in metrics
                print('Prometheus samples available on first launch')
            exercise(call, home, existing)
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=15)


if __name__ == '__main__':
    test(Path(sys.argv[1]))
