#!/usr/bin/env python3
"""Run Mail's Proton engine client against a scripted engine.

As the test runner (the default), start the test client with this script as its
engine. With --engine, be that engine: speak the helper's line protocol, keep
signed-in users in the settings directory, and follow the script that the
usernames select. No Proton service, no mail and no real account is involved.
"""
import base64
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def engine(settings: Path) -> int:
    saved = settings / 'users.json'
    users = json.loads(saved.read_text()) if saved.exists() else []
    log = settings / 'requests.log'
    pending = None

    def send(event):
        sys.stdout.write(json.dumps(event) + '\n')
        sys.stdout.flush()

    def state():
        send({'event': 'state', 'ready': True, 'online': True, 'imapPort': 1143, 'smtpPort': 1025,
              'certificate': '-----BEGIN CERTIFICATE-----\nZmFrZQ==\n-----END CERTIFICATE-----\n',
              'version': 'fixture', 'users': users})

    def login(step, **extra):
        send({'event': 'login', 'step': step, 'username': pending['username'] if pending else '', **extra})

    def finish():
        nonlocal pending
        name = pending['username']
        user = {'id': 'id-' + name, 'username': name, 'addresses': [name + '@proton.test', name + '@pm.test'],
                'state': 'connected', 'password': 'local-' + name, 'synced': False, 'syncing': False, 'progress': 0}
        users[:] = [u for u in users if u['id'] != user['id']] + [user]
        saved.write_text(json.dumps(users))
        login('done', user=user['id'])
        pending = None
        state()
        send({'event': 'sync', 'user': user['id'], 'state': 'progress', 'progress': 0.5, 'remaining': 4})
        user['synced'] = True
        user['progress'] = 1
        saved.write_text(json.dumps(users))
        send({'event': 'sync', 'user': user['id'], 'state': 'finished', 'progress': 1})
        state()

    for line in sys.stdin:
        request = json.loads(line)
        with log.open('a') as out:
            out.write(json.dumps({k: v for k, v in request.items() if k not in ('vaultKey', 'password')}) + '\n')
        op = request['op']
        if op == 'start':
            if len(base64.b64decode(request.get('vaultKey', ''))) < 32:
                send({'event': 'error', 'code': 'request', 'message': 'The vault key is too short.', 'fatal': True})
                return 1
            if os.environ.get('PROTON_FIXTURE_OFFLINE'):
                send({'event': 'state', 'ready': False, 'online': False, 'imapPort': 1143, 'smtpPort': 1025,
                      'certificate': '', 'version': 'fixture', 'users': [dict(u, state='locked', password='') for u in users]})
            else:
                state()
        elif op == 'login':
            pending = {'username': request['username']}
            name = request['username']
            if name == 'crash':
                os._exit(3)
            if request['password'] != 'secret':
                login('error', code='bad-credentials', message='The username or password is not correct.')
                pending = None
            elif name == 'captcha' and not request.get('verified'):
                login('human-verification', url='https://verify.proton.test/?methods=captcha&token=fixture')
            elif name == 'twofactor':
                login('2fa')
            elif name == 'twopasswords':
                login('mailbox-password')
            else:
                finish()
        elif op == '2fa':
            if not pending:
                send({'event': 'login', 'step': 'error', 'code': 'no-login', 'message': 'No sign-in is waiting.'})
            elif request['code'] != '123456':
                login('2fa', code='bad-code', message='That code is not correct.')
            else:
                finish()
        elif op == 'mailbox-password':
            if request['password'] != 'mailbox':
                login('mailbox-password', code='bad-mailbox-password', message='That mailbox password is not correct.')
            else:
                finish()
        elif op == 'abort':
            pending = None
        elif op in ('logout', 'remove'):
            for user in users:
                if user['id'] == request['user']:
                    user.update(state='signed-out', password='')
            if op == 'remove':
                users[:] = [u for u in users if u['id'] != request['user']]
            saved.write_text(json.dumps(users))
            state()
        elif op == 'state':
            state()
        elif op == 'quit':
            return 0
    return 0


def main() -> int:
    if len(sys.argv) > 1 and sys.argv[1] == '--engine':
        arguments = sys.argv[2:]
        settings = Path(arguments[arguments.index('--settings') + 1])
        Path(arguments[arguments.index('--cache') + 1]).mkdir(parents=True, exist_ok=True)
        settings.mkdir(parents=True, exist_ok=True)
        return engine(settings)
    client = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix='mail-proton-') as directory:
        result = subprocess.run([client, 'scripted', sys.executable, str(Path(__file__).resolve()), directory], timeout=120)
        return result.returncode


if __name__ == '__main__':
    sys.exit(main())
