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

def verify(work, stage):
    sha = hashlib.sha256()
    for path in sorted(work.glob('*/*')):
        sha.update(path.relative_to(work).as_posix().encode() + b'\0')
        sha.update(hashlib.sha256(path.read_bytes()).digest())
    if sha.hexdigest() != DIGESTS[stage]:
        raise SystemExit(f'Source mismatch at stage {stage}. Expected upstream {REV}')
    print('Verified', ([REV] + STAGES)[stage], flush=True)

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
    verify(work, 0)
    nord = work / 'nord'
    for i, name in enumerate(STAGES, 1):
        subprocess.run(['git','-c','core.whitespace=-blank-at-eof','apply','--no-index','--unidiff-zero','--whitespace=error',
                        ROOT / 'patches' / (name+'.patch')], cwd=work, check=True)
        verify(work, i)
        if i == 2:
            original = (nord / 'forward.c').read_text()
            codec = (nord / 'snap.h').read_text()
    def run(*cmd, cwd=out):
        subprocess.run(cmd, cwd=cwd, check=True)
    run('clang','--target=aarch64-linux-android29','-O3','-mcpu=native','-Wall',
        '-Wno-unused-function','-Werror=format',*[n+'.c' for n in UNITS],
        '-o',out/'nord52','-lm','-lpthread',cwd=nord)
    tests = ROOT / 'tests'
    run('clang','-O2',tests/'probe_aio.c','-o','probe_aio')
    if args.test:
        flags = ['-O3','-mcpu=native','-ffunction-sections','-fdata-sections',
                 '-Wl,--gc-sections','-I',out]
        (out/'ref.inc').write_text(function(original,'int qsa_select').replace(
            'int qsa_select(', 'int qsa_reference('))
        (out/'old.inc').write_text(re.sub(r'\bsnap_(?!alloc|free|len)', 'old_snap_',
            codec[codec.index('static SnapHeader snap_header'):]))
        run('clang',*flags,'-I',nord,tests/'ring52.c',nord/'pool.c',nord/'quant.c',
            nord/'model.c','-lm','-lpthread','-o','ring52')
        run('clang',*flags,'-I',nord,tests/'ordered_gdn.c','-lm','-o','ordered_gdn')
        run(out/'ordered_gdn')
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
    print('Built',out/'nord52')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('upstream', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--test', action='store_true')
    build(parser.parse_args())
