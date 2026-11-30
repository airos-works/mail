#!/usr/bin/env python3
"""Run Mail's Proton tests natively: real engine, disposable local Proton API.

Copies the engine test binary (tools/build-proton-fixture.sh) and Mail's two
test programs into the VM, then runs the Bridge fork's TestMailClient (IMAP,
SMTP and store code through the engine) and TestMailWindow (the real windows).
"""
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parent.parent
PORT = os.environ.get('MAIL_VM_PORT', '2258')
KEY = os.environ.get('MAIL_VM_KEY', str(ROOT / '../summit/.vm/airos-x86_64/id_ed25519'))
KNOWN = os.environ.get('MAIL_VM_KNOWN_HOSTS', str(ROOT / '.cache/vm/known_hosts'))
BUILD = Path(os.environ.get('MAIL_BUILD', str(ROOT / 'build-haiku')))
ENGINE = Path(os.environ.get('MAIL_PROTON_BUILD', str(ROOT / '.cache/proton-engine')))
OPTIONS = ['-i', KEY, '-o', 'IdentitiesOnly=yes', '-o', 'BatchMode=yes', '-o', f'UserKnownHostsFile={KNOWN}', '-o', 'ConnectTimeout=10']
SSH = ['ssh', *OPTIONS, '-p', PORT, 'user@127.0.0.1']
SCP = ['scp', '-O', '-C', *OPTIONS, '-P', PORT]
GUEST = '/boot/home/mail-check'


def main():
    subprocess.run([*SSH, f'mkdir -p {GUEST}/proton-shots {GUEST}/proton-tmp'], check=True)
    for path in [BUILD / 'mail_proton_tests', BUILD / 'mail_native_proton', ENGINE / 'mailengine.test']:
        subprocess.run([*SCP, str(path), f'user@127.0.0.1:{GUEST}/{path.name}.new'], check=True)
    command = (f'cd {GUEST} && for f in mail_proton_tests mail_native_proton mailengine.test; do mv $f.new $f || exit 1; done && '
               f'env -u FEATURE_TEST_HOST_URL TMPDIR={GUEST}/proton-tmp MAIL_PROTON_CLIENT={GUEST}/mail_proton_tests '
               f'MAIL_PROTON_UI_CLIENT={GUEST}/mail_native_proton MAIL_PROTON_SCREENSHOTS={GUEST}/proton-shots '
               "./mailengine.test -test.run '^TestMail(Client|Window)$' -test.v -test.timeout 10m > proton-mail.log 2>&1; "
               "mail_test_status=$?; grep -a -e '^--- ' -e 'checks passed' -e 'Native Proton' -e 'FAIL' -e 'panel says' proton-mail.log; exit $mail_test_status")
    result = subprocess.run([*SSH, command], check=False, timeout=660)
    (ROOT / '.cache/vm').mkdir(parents=True, exist_ok=True)
    subprocess.run([*SCP, f'user@127.0.0.1:{GUEST}/proton-mail.log', str(ROOT / '.cache/vm/proton-mail.log')], check=True)
    subprocess.run([*SCP, '-r', f'user@127.0.0.1:{GUEST}/proton-shots', str(ROOT / '.cache/vm/')], check=False)
    raise SystemExit(result.returncode)


if __name__ == '__main__':
    main()
