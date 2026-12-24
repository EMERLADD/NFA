"""Start a foreground, loopback-only M6.2 gateway from a private build directory."""
import argparse
import hashlib
import os
from pathlib import Path
import shlex
import stat
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from profile import plan, require

PROFILE = Path(__file__).resolve().parents[1]/'profiles/dimensity-9300-qwen4-64k/profile.env'
DENSE = ('router-e256.gguf', 'd4-hc.gguf', 'd-qkv-iq4.gguf', 'dense-qkv.gguf')

def asset(path):
    require(path.is_file() and path.stat().st_size > 0 and os.access(path,os.R_OK),
            f'missing or unreadable asset: {path.name}')
    return str(path)

def prepare(args, run):
    cfg = plan(PROFILE)
    out = args.build.resolve()
    pack = args.pack.resolve()
    files = args.files.resolve() if args.files else pack
    require(len(os.fsencode(run)) < 460, 'choose a shorter build path')
    require(',' not in str(pack), 'dense model paths cannot contain commas')
    hashes = (out/'SHA256SUMS').read_text().splitlines()
    for name in ('nord','nordchat'):
        path = out/name
        require(os.access(path,os.X_OK) and
                hashlib.sha256(path.read_bytes()).hexdigest()+'  '+name in hashes,
                f'incomplete build or changed binary: {name}')

    env = {k:v for k,v in os.environ.items() if not k.startswith(('NORD','NFA_'))}
    env.update(cfg['launch']['env'])
    env.update(cfg['gateway']['env'])
    env['NORD_BIN'] = str(out/'nord')
    for name in ('vocab.txt','merges.txt'):
        (run/name).symlink_to(asset(files/name))
    if args.web:
        for name in ('index.html','screen.html','tok.js','vocab.json.gz'):
            (run/name).symlink_to(asset(files/name))
    if args.agent:
        (run/'agent_mode').touch()
        if (files/'agent_rules.txt').exists():
            (run/'agent_rules.txt').symlink_to(asset(files/'agent_rules.txt'))
    if args.vision:
        env['NORDVIS_BIN'] = asset(files/'nordvis')
        require(os.access(env['NORDVIS_BIN'], os.X_OK), 'nordvis must be executable')
        env['NORDVIS_MMPROJ'] = asset(files/'mmproj-qwen4.gguf')
        (run/'vocab-qwen4.gguf').symlink_to(asset(files/'vocab-qwen4.gguf'))
    else:
        env['NORDVIS_BIN'] = '/dev/null'

    engine = [env['NORD_BIN'], '-m', asset(pack/'trunk-slim.gguf'),
              '--experts', asset(args.experts.resolve()), '--nvq-rank', asset(pack/'nvq-rank-chat.bin'),
              '--mtp', asset(pack/'nord-mtp-h4s300.gguf'), '--mtp-experts', asset(pack/'mtp2-exp-q2r.gguf'),
              '--dense', ','.join(asset(pack/name) for name in DENSE),
              '--vocab', asset(pack/'nord-draft-vocab.bin'), *cfg['launch']['argv']]
    (run/'serve').touch()
    (run/'engine.sh').write_text('[ "$1" = --serve ] || exit 2\nexec '+shlex.join(engine)+'\n')
    gateway = [str(out/'nordchat'), '-p', str(args.port), '-d', str(run), *cfg['gateway']['argv']]
    return gateway,env

def private_ram(out):
    # The gateway periodically removes expired files. Reserve an exclusive directory.
    ram = Path((out/'private-dir').read_text())
    require(ram.is_absolute() and ram.name in ('nfa-private','qwen4-private'),
            'choose a dedicated nfa-private or qwen4-private tmpfs directory')
    info = ram.lstat()
    require(stat.S_ISDIR(info.st_mode) and info.st_uid==os.geteuid() and not info.st_mode & 0o077,
            'private RAM directory must be owned by the gateway and mode 0700')
    fs = subprocess.check_output(['stat','-f','-c','%T',ram],text=True).strip()
    require(fs=='tmpfs', 'private RAM directory requires tmpfs')
    require(not any(ram.iterdir()), 'use an empty dedicated gateway RAM directory')
    return ram

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('build',type=Path)
    p.add_argument('pack',type=Path)
    p.add_argument('--experts',type=Path,required=True)
    p.add_argument('--files',type=Path,help='tokenizer and optional gateway assets (default: pack)')
    p.add_argument('--port',type=int,default=8080)
    p.add_argument('--agent',action='store_true')
    p.add_argument('--web',action='store_true',help='serve trusted local web assets from the files directory')
    p.add_argument('--vision',action='store_true')
    p.add_argument('--snapshots',action='store_true',help='enable three lazy tmpfs snapshot slots')
    p.add_argument('--check',action='store_true',help='validate files and tokenizer without loading weights or binding a port')
    args = p.parse_args()
    try:
        require(0 < args.port <= 65535,'invalid port')
        with tempfile.TemporaryDirectory(prefix='session-',dir=args.build.resolve()) as tmp:
            gateway,env = prepare(args,Path(tmp))
            if args.check:
                ids = subprocess.check_output([*gateway,'--encode','NFA'],env=env,text=True)
                require(ids.split()==['45','3505'], 'unexpected tokenizer output for NFA')
                print('PASS build, asset paths and tokenizer. No RAM or weight-content validation in this check.')
                return
            ram = private_ram(args.build)
            if args.snapshots:
                with tempfile.TemporaryDirectory(dir=ram) as snaps:
                    env.update(NORD_SNAP_DIR=snaps,NORD_SNAP_LAZY='1',NORD_SNAP_SLOTS='3')
                    subprocess.run(gateway,env=env,check=True)
            else:
                subprocess.run(gateway,env=env,check=True)
    except (ValueError,OSError,subprocess.CalledProcessError) as e:
        p.error(str(e))

if __name__ == '__main__':
    main()
