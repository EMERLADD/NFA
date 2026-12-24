"""Validate a data-only profile and export a launch plan for a supervisor."""
import argparse
import json
from pathlib import Path
import re

FIELDS = set("""SOC MODEL BACKEND CTX BUDGET P4_MAX_SLOTS DECODE_CPUS PREFILL_CPUS
SOC_PAUSE_MC SOC_RESUME_MC ZONE_STOP_MC BATTERY_PAUSE_MC BATTERY_RESUME_MC
BATTERY_STOP_MC MEM_STOP_MIB""".split())

def require(condition, reason):
    if not condition:
        raise ValueError(reason)

def plan(path, rollback=False):
    p = {}
    for i, line in enumerate(path.read_text(encoding='utf8').splitlines(), 1):
        if not line or line.startswith('#'):
            continue
        key, op, value = line.partition('=')
        require(op and key in FIELDS and key not in p, f'unknown or repeated field on line {i}')
        if key.endswith('_CPUS'):
            require(not value or re.fullmatch(r'[0-9]+(,[0-9]+)*', value), key)
            p[key] = [int(s) for s in value.split(',')] if value else []
        elif key == 'P4_MAX_SLOTS' and value == 'auto':
            p[key] = value
        elif key in ('SOC','MODEL','BACKEND'):
            require(re.fullmatch(r'[A-Za-z0-9_.+-]+', value), key)
            p[key] = value
        else:
            require(re.fullmatch('[0-9]+', value), key)
            p[key] = int(value)
    require(set(p) == FIELDS, 'missing fields')
    cpus = p['DECODE_CPUS'] + p['PREFILL_CPUS']
    require(len(cpus) == len(set(cpus)) <= 64 and all(c < 1024 for c in cpus)
            and len(p['PREFILL_CPUS']) <= 16, 'invalid CPU list')
    for sensor, stop in [('SOC','ZONE_STOP_MC'), ('BATTERY','BATTERY_STOP_MC')]:
        require(0 < p[sensor+'_RESUME_MC'] < p[sensor+'_PAUSE_MC'] < p[stop], sensor)
    require(0 < p['BUDGET'] <= p['CTX'] and p['MEM_STOP_MIB'] > 0, 'invalid budget')
    result = {'profile':p, 'launch':None}
    if p['BACKEND'] == 'pending':
        require(not rollback, 'no rollback adapter yet')
        return result
    require(p['BACKEND'] in ('nord52','nord62') and p['MODEL']=='Qwen4-35B-A3B-NVQ2',
            'unsupported adapter')
    server = p['BACKEND'] == 'nord62'
    require(p['DECODE_CPUS'] and p['BUDGET']+17 <= p['CTX'], 'internal context reserve')
    if server:
        require(not rollback, 'use the separate 32K profile and binary for rollback')
        require(p['CTX']==65568 and p['BUDGET']==65536 and p['P4_MAX_SLOTS']=='auto',
                'nord62 requires the 64K budget and automatic cache limits')
    else:
        require(p['CTX'] <= 32800 and p['BUDGET'] <= 32768 and
                p['P4_MAX_SLOTS'] != 'auto' and p['P4_MAX_SLOTS'] <= 1024, 'nord52 limits')
    join = lambda ids: ','.join(map(str, ids))
    env = dict(NORD_TOPK='8', NORD_COLDLAST='1', NORD_MLOCK='hot', NORD_CACHE_LIVE='1',
               NORD_PREFILL_CPUS=join(p['PREFILL_CPUS']), NORD_DRAFTCFG='/dev/null',
               NFA_M47_LEGACY=str(int(rollback)), NFA_M52A_RING=str(int(not rollback)),
               NFA_M52B_KVONLY=str(int(not rollback)), NFA_M52_X='0', NFA_M52_PROBE='1',
               NFA_P4_MAX_SLOTS='0' if rollback else str(p['P4_MAX_SLOTS']))
    argv = ['--cpus',join(p['DECODE_CPUS']),'--batch','128','--ctx',str(p['CTX']),
            '--nvq-hot','1','--stop','248046','--sweep','0:10:1:0:0.9','--serve']
    result['launch'] = {'env':env,'argv':argv}
    if server:
        # Even an explicit positive slot limit overrides the >32K zero-slot guard.
        del env['NFA_P4_MAX_SLOTS'], env['NFA_M52_PROBE']
        env.update(NFA_M52D='1', NFA_PS_MAX_POS='16384', NFA_LIVE_PAR_MIN='64',
                   NFA_DENSE_I8MM_MIN='16', NFA_NVQB_I8MM_MIN='16')
        result['gateway'] = {
            'env': dict(NFA_CHAT_TOPK='8', NORDCHAT_IDLE_UNLOAD_SEC='0',
                        NORDCHAT_DYNAMIC_PERF='0', NORDVIS_CPUS='0-3',
                        NORDVIS_THREADS='4', NORD_IMG_TOKENS='144'),
            'argv': ['--ctx',str(p['BUDGET'])],
        }
    return result

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('file', type=Path)
    parser.add_argument('--rollback', action='store_true')
    args = parser.parse_args()
    try:
        print(json.dumps(plan(args.file, args.rollback), indent=2))
    except (ValueError, OSError) as e:
        parser.error(str(e))
