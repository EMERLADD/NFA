"""Build a verified engine in a private directory outside the release tree."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
REV = '1dab7b50e9cab87e40d03f0a99d724f884309c66'
UNITS = 'main model forward kernels quant gguf pool draft gpuglue dspglue'.split()
FILES = ['nord/' + n + '.c' for n in UNITS] + [
    'nord/nord.h', 'nord/tables.h', 'nord/draft.h', 'nvqb/nvqb_kernel.c']
STAGES = ['m44-base', 'm47-aio-overlap', 'm52-lossless-32k']
DIGESTS = [
    "73b36e15ba8afa331732e09a637134ebb0cf47cc9041dcbe8edd1aeff28ad90a",
    "80df29a128886b1beefca4a7d0c50f4a5db559537e4e12296a56cf783747cc0e",
    "273f78a497e4911ee1105d961a18c511fc49a0183ceed6a0449e351feec0e2e8",
    "0eea233f411b2d584645126a48630a504a4ae1227772cbef134a97306c614485",
]

SERVER = [
    ('m52d-qsa39-sparse', '0a6c9223c87f293b5d293fb5d62e18fb27b0c1b7fb0f7ef6e1a4b9f4cf2221b2'),
    ('m52-64k-fp16', 'e11529fcff2ae419b7e755be5656e7ea256279afa7231d6acd2fc8aaaaa63bc0'),
    ('b6-serve', '94b899ed4c5ee5607c5593c11aee282db5d5cc7ce167df061ae45670e47154b2'),
    ('m61-livepar-prefill-i8mm', '3f13eeae99e48423a116e05ffc51bfbab03434ddd96dffef6bb1eb268ab169af'),
    ('m62-sampling', 'f3ea1c343bd6539992385cd37a72adfd8ee158a0adb58551d50c46de4f64bdc6'),
]
CHAT_SOURCE = '160a7e1c9cabacc574f9b08e9534df35bf51ec92c9d0492ff09461c0ad0c50eb'
GATEWAY = [
    ('gateway-b6', '28afa345f694c425f267f9b4af79a707bf3f142b9b2de77f6742cd8e7ac7d2fa'),
    ('gateway-auto-compact', 'eb8c605b8df8fdd17c70c7af36c81fda32509e3ac1f59f8a76afbdb6b245bf35'),
    ('gateway-temperature', 'ac7fcc3b92cd2ff889d93647ff24b18b1f499d0d15e2a926e658ff2378bc9060'),
    ('gateway-m7-guard', '3f56157abec4b46470c030f4221d2cda40c2483605422594d042f841dda11b69'),
    ('gateway-m62', 'fc4f0f26a8a93e10793d7e811a0c8cd48f9465d5b5af73de7ce48737f308a5ad'),
]
FOCUS = '0b957d5ff494bc965831422f5bdb6023f88472def045a0f356541ef69e50095e'
LOCAL_FOCUS = '495eae9100f24568c8cb8dd00220a983dcb62eb9c86967bcd5900dfe8cc7feec'

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def verify(work, name, expected):
    sha = hashlib.sha256()
    for path in sorted(work.rglob('*')):
        if not path.is_file():
            continue
        sha.update(path.relative_to(work).as_posix().encode() + b'\0')
        sha.update(hashlib.sha256(path.read_bytes()).digest())
    if sha.hexdigest() != expected:
        raise SystemExit(f'Source mismatch at {name}. Expected upstream {REV}')
    print('Verified', name, flush=True)

def apply_stage(work, name, expected):
    subprocess.run(['git','-c','core.whitespace=-blank-at-eof','apply','--no-index',
                    '--unidiff-zero','--whitespace=error',ROOT/'patches'/(name+'.patch')],
                   cwd=work, check=True)
    verify(work, name, expected)

def function(src, signature):
    i = src.index('static ' + signature + '(')
    return src[i:src.index('\n}', i)+2] + '\n'

def build(args):
    out = args.output.resolve()
    if out == ROOT or ROOT in out.parents:
        raise SystemExit('Choose a new directory outside this repository')
    out.mkdir(mode=0o700, parents=True, exist_ok=False)
    work = out / 'engine'
    for name in FILES:
        dest = work / name
        dest.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(args.upstream / 'engine' / name, dest)
    verify(work, REV, DIGESTS[0])
    nord = work / 'nord'
    for i, name in enumerate(STAGES, 1):
        apply_stage(work, name, DIGESTS[i])
        if i == 2:
            original = (nord / 'forward.c').read_text()
            codec = (nord / 'snap.h').read_text()
    def run(*cmd, cwd=out):
        subprocess.run(cmd, cwd=cwd, check=True)
    binary = out / ('nord' if args.server64 else 'nord52')
    if args.server64:
        if args.test:
            attn = function((nord/'forward.c').read_text(), 'void attn_unit')
            (out/'attn_ref.inc').write_text(attn.replace('void attn_unit(', 'void baseline_unit('))
        for name, expected in SERVER:
            apply_stage(work, name, expected)
            if args.test and name == 'b6-serve':
                shutil.copytree(work, out/'b6')
        build_gateway(args, out)
    run('clang','--target=aarch64-linux-android29','-O3','-mcpu='+args.cpu,'-Wall',
        '-Wno-unused-function','-Werror=format',*[n+'.c' for n in UNITS],
        '-o',binary,'-lm','-lpthread',cwd=nord)
    tests = ROOT / 'tests'
    run('clang','-O2',tests/'probe_aio.c','-o','probe_aio')
    if args.test:
        flags = ['-O3','-mcpu=native','-ffunction-sections','-fdata-sections',
                 '-Wl,--gc-sections','-I',out]
        (out/'ref.inc').write_text(function(original,'int qsa_select').replace(
            'int qsa_select(', 'int qsa_reference('))
        (out/'old.inc').write_text(re.sub(r'\bsnap_(?!alloc|free|len)', 'old_snap_',
            codec[codec.index('static SnapHeader snap_header'):]))
        run('clang',*flags,'-I',nord,tests/'ordered_gdn.c','-lm','-o','ordered_gdn')
        run(out/'ordered_gdn')
        if args.server64:
            test_server(run, flags, tests, out, nord, args.tokenizer)
        else:
            run('clang',*flags,'-I',nord,tests/'ring52.c',nord/'pool.c',nord/'quant.c',
                nord/'model.c','-lm','-lpthread','-o','ring52')
            run(out/'ring52')
            # Keep the experimental window and counters out of the release engine.
            lab = out/'window-test'
            shutil.copytree(nord, lab)
            probe = lab/'probe.h'
            probe.write_text(probe.read_text().replace('int kv,','int sink,recent,sparse_rows,kv,'))
            (lab/'ref.inc').write_text(function((lab/'forward.c').read_text(),
                'void attn_unit').replace('void attn_unit(', 'void baseline_unit('))
            run('clang','-I',lab,*flags,tests/'m52c_test.c',lab/'quant.c',
                '-lm','-lpthread','-o','m52c_test')
            run(out/'m52c_test')
    binaries = [binary, out/'nordchat'] if args.server64 else [binary]
    sums = ''.join(f'{digest(b)}  {b.name}\n' for b in binaries)
    (out/'SHA256SUMS').write_text(sums)
    print('Built in',out,flush=True)
    print(sums,end='')

def build_gateway(args, out):
    chat = out/'gateway'
    chat.mkdir()
    src = chat/'nordchat.c'
    shutil.copyfile(args.upstream/'engine/chat/nordchat.c',src)
    if digest(src) != CHAT_SOURCE:
        raise SystemExit('Wrong upstream gateway revision')
    for name, expected in GATEWAY:
        apply_stage(chat, name, expected)
    header = chat/'focus.h'
    shutil.copyfile(args.focus_header or ROOT/'tools/focus.h', header)
    if digest(header) != (LOCAL_FOCUS if args.focus_header else FOCUS):
        raise SystemExit('Unexpected Focus header')
    defines = []
    if args.private_dir:
        defines.append(f'-DPRIVATE_DIR="{args.private_dir}"')
    subprocess.run(['clang','-O3','-Wall','-Wextra','-Werror',*defines,'nordchat.c',
                    '-o',out/'nordchat','-lpthread','-lm'],cwd=chat,check=True)
    (out/'private-dir').write_text(args.private_dir or '/dev/shm/qwen4-private')

def test_server(run, flags, tests, out, nord, tokenizer):
    common = ['clang',*flags,'-I',nord]
    libs = ['-lm','-lpthread']
    def check(name, *sources):
        run(*common,tests/(name+'.c'),*sources,*libs,'-o',name)
        run(out/name)
    check('ring64',nord/'pool.c',nord/'quant.c',nord/'model.c')
    check('m52d',nord/'quant.c',nord/'pool.c')
    check('bounds64',*[nord/(n+'.c') for n in UNITS[1:]])
    check('sampling',nord/'forward.c',nord/'pool.c')
    run('clang','-O3','-mcpu=native','-Dmat_mul_rows=b6','-Dnvq2_rows_batch=refnv',
        '-Dmat_act_type=refact','-c',out/'b6/nord/kernels.c','-o','base.o')
    check('i8mm',nord/'quant.c',nord/'pool.c',nord/'kernels.c','base.o')
    run('clang','-O2','-I',out/'gateway',tests/'gateway.c',*libs,'-o','gateway_test')
    run(out/'gateway_test',*([tokenizer.resolve()] if tokenizer else []))
    if tokenizer:
        run(out/'nordchat','-d',tokenizer.resolve(),'--encode','NFA')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('upstream', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--test', action='store_true')
    parser.add_argument('--server64', action='store_true', help='build M6.2 and the matching gateway')
    parser.add_argument('--cpu', choices=['native','cortex-x4'], default='native')
    parser.add_argument('--tokenizer', type=Path, help='also exercise vocab.txt and merges.txt')
    parser.add_argument('--focus-header', type=Path, help='known local Focus header for byte comparison')
    parser.add_argument('--private-dir', help='dedicated absolute tmpfs subdirectory for gateway data')
    args = parser.parse_args()
    if args.tokenizer and not (args.server64 and args.test):
        parser.error('--tokenizer requires --server64 --test')
    if (args.focus_header or args.private_dir) and not args.server64:
        parser.error('gateway options require --server64')
    if args.private_dir is not None and (
            not re.fullmatch(r'(/[a-zA-Z0-9_.-]+){2,}', args.private_dir)
            or any(part in ('.','..') for part in args.private_dir.split('/'))
            or Path(args.private_dir).name not in ('nfa-private','qwen4-private')
            or len(args.private_dir)>400):
        parser.error('choose an absolute tmpfs path ending in nfa-private or qwen4-private')
    build(args)
