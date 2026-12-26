"""Fail closed on release contents, including ignored files and Git index drift."""
from pathlib import Path
import hashlib
import ipaddress
import os
import re
import stat
import subprocess
import sys
import unicodedata

ROOT = Path(__file__).resolve().parents[1]
ALLOW = set("""
.gitignore LICENSE NOTICE README.md README.zh-CN.md
docs/SERVER64.md docs/M8.md docs/BENCHMARKS.md docs/MEMORY-BUDGET-32K.md docs/GATEWAY-COMPACT-DESIGN.md docs/M7-ON-DEVICE-LORA.md
patches/m44-base.patch patches/m47-aio-overlap.patch patches/m52-lossless-32k.patch patches/m52d-qsa39-sparse.patch patches/m52-64k-fp16.patch patches/route-c-i8mm.patch patches/m61-livepar-prefill-i8mm.patch patches/gateway-auto-compact.patch patches/m53-int8-kv-128k.patch patches/gateway-m7-guard.patch
patches/b6-serve.patch patches/m62-sampling.patch patches/m53-on-m62.patch patches/gateway-b6.patch patches/gateway-temperature.patch patches/gateway-m62.patch
profiles/dimensity-9300-qwen4-64k/profile.env
tools/focus.h tools/serve.py tests/launch.py
tests/bounds64.c tests/gateway.c tests/i8mm.c tests/m52d.c tests/ring64.c tests/sampling.c
tests/ordered_gdn.c tests/ring52.c tests/probe_aio.c tests/m52c_test.c tests/window.h tests/mode.h
profiles/dimensity-9300-qwen4-35b/profile.env profiles/dimensity-9300-qwen4-35b/README.md
profiles/snapdragon-778g-minicpm5-15b/profile.env profiles/snapdragon-778g-minicpm5-15b/README.md
profiles/generic-android/profile.env
tools/build.py tools/profile.py tools/bypass-charging-mt6375.sh tools/audit_privacy.py
""".split())
DIRS = {str(p) for name in ALLOW for p in Path(name).parents}
LIMIT = 512 * 1024
RULES = {
    'IPv4': r'(?<!\d)(?:\d{1,3}\.){3}\d{1,3}(?!\d)',
    'private path': r'/(?:data/(?:data|user|local)|home|Users|sdcard|storage/emulated)/|[~]/|\\[U]sers\\|u\d+_a\d+|[.]ssh/[^\s]+|(?:ssh|scp)\s+[\w.-]+@',
    'host': r'old' + r'phone|qwen4[-]work|k[7]0[-]locality|^[+\- \t]*(?:HostName|IdentityFile|Host)\s+\S+',
    'device': r'(?:adb\s+-s|(?:ro\.serialno|serial(?:no|number)?|imei|android_id|device_id)\s*[:=])\s*["\x27]?[\w.-]{4,}|\b(?:[0-9a-f]{2}:){5}[0-9a-f]{2}\b',
    'personal': r'货[代运]|发[票]|提[单]|箱[单]|装箱[清单]|微[信]|保[活]|聊[天]记录|ma[u]s|we[c]hat|wei[x]in|fre[i]ght|invo[i]ce|bill\sof\slading|packing\slist|chat[_ -]?log|运[单]|报[关]|订[舱]|清[关]',
    'key': r'-----BEGIN [^-]*(?:PRIVATE KEY|OPENSSH)|ssh-(?:rsa|ed25519)\s+[\w+/]{20,}|(?:github_pat_|gh[pousr]_|sk-|xox[baprs]-|AKIA|AIza)[\w-]{12,}|eyJ[\w-]{8,}\.[\w-]+\.[\w-]+',
    'auth': r'(?:bearer\s+|(?:authorization|cookie|passw(?:or)?d|passwd|secret|(?:access|refresh|auth)?[_-]?token|api[_ -]?key|client[_-]?secret|x-api-key|private[_-]?key)["\x27]?\s*[:=]\s*["\x27]?)[^\s"\'{},;]{3,}|://[^/\s]+:[^/\s]+@',
    'ssh': r'^[+\- \t]*(?:ProxyJump|ProxyCommand|UserKnownHostsFile|AuthorizedKeysFile|Match\s+host)\s+\S+',
    'opaque': r'(?<![a-z0-9_])[a-z0-9+/]{80,}={0,2}(?![a-z0-9_])',
    'contact': r'[\w.+-]+@[\w.-]+\.[a-z]{2,}\b|(?<!\d)1[3-9]\d{9}(?!\d)',
    'archive': r'\.(?:gguf|nvq|bin|so|o|a|zip|tar|gz|xz|apk|pyc|safetensors|pem|p12|key)$',
}
RULES = {name:re.compile(value,re.I) for name,value in RULES.items()}
V6 = re.compile(r'(?<![\w:])[\da-fA-F:]*:[\da-fA-F:]*:[\da-fA-F:]+(?![\w:])')

def matches(line, filename=False):
    line = unicodedata.normalize('NFKC',line)
    for tag, rule in RULES.items():
        if (tag != 'archive' or filename) and rule.search(line):
            yield tag
    for value in V6.findall(line):
        try:
            ipaddress.IPv6Address(value)
        except ValueError:
            continue
        yield 'IPv6'

def audit(root):
    errors = []
    blobs = {}
    total = 0
    def visit(folder):
        nonlocal total
        for f in sorted(folder.iterdir()):
            name = f.relative_to(root).as_posix()
            meta = f.lstat()
            if name == '.git' and stat.S_ISDIR(meta.st_mode):
                continue
            label = name if name in ALLOW or name in DIRS else '<unlisted>'
            def warn(reason):
                errors.append(f'{label} {reason}')
            for reason in matches(name, True):
                warn(reason)
            if stat.S_ISDIR(meta.st_mode):
                if name not in DIRS:
                    warn('directory')
                visit(f)
                continue
            if name not in ALLOW:
                warn('not allowlisted')
            if not stat.S_ISREG(meta.st_mode) or meta.st_nlink != 1:
                warn('link or special file')
                continue
            if meta.st_size > LIMIT:
                warn('oversize')
                continue
            data = f.read_bytes()
            total += len(data)
            blobs[name] = hashlib.sha1(b'blob %d\0' % len(data) + data).hexdigest()
            try:
                body = data.decode('utf-8')
            except UnicodeDecodeError:
                warn('binary')
                continue
            if any(c not in '\t\n\r' and unicodedata.category(c) in ('Cc','Cf') for c in body):
                warn('binary or hidden control')
            for i, line in enumerate(body.splitlines(),1):
                for reason in matches(line):
                    warn(f'line {i} {reason}')
    visit(root)
    for name in sorted(ALLOW - blobs.keys()):
        errors.append(name + ' missing')
    if (root/'.git').is_dir():
        index = {}
        rows = subprocess.check_output(['git','ls-files','--stage','-z'], cwd=root)
        for row in rows.split(b'\0'):
            if row:
                meta, name = row.split(b'\t',1)
                mode, oid, stage = meta.split()
                if mode not in (b'100644',b'100755') or stage != b'0':
                    errors.append('unexpected index entry')
                index[os.fsdecode(name)] = oid.decode()
        if index != blobs:
            errors.append('Git index differs from scanned files')
        print(f'index={len(index)}')
    print(f'files={len(blobs)} bytes={total} alerts={len(errors)}')
    for error in errors[:40]:
        print(error)
    return int(bool(errors))

if __name__ == '__main__':
    sys.exit(audit(ROOT))
