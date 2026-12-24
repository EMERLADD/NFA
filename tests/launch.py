"""Model-free checks for the 64K adapter, shell quoting and rollback boundaries."""
from argparse import Namespace
import hashlib
import os
from pathlib import Path
import shlex
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import serve

class Launch(unittest.TestCase):
    def test_limits(self):
        text = serve.PROFILE.read_text()
        with tempfile.TemporaryDirectory() as d:
            f = Path(d)/'profile.env'
            for old,new in [('65536','65537'), ('65568','65536'), ('auto','128')]:
                f.write_text(text.replace(old,new))
                with self.assertRaises(ValueError):
                    serve.plan(f)
        with self.assertRaises(ValueError):
            serve.plan(serve.PROFILE,rollback=True)
        legacy = ROOT/'profiles/dimensity-9300-qwen4-35b/profile.env'
        self.assertEqual(serve.plan(legacy,True)['launch']['env']['NFA_M47_LEGACY'],'1')

    def test_plan(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d)
            pack = out/"device pack '1'"
            pack.mkdir()
            for name in (*serve.DENSE,'trunk-slim.gguf','nvq-rank-chat.bin','nord-mtp-h4s300.gguf',
                         'mtp2-exp-q2r.gguf','nord-draft-vocab.bin','vocab.txt','merges.txt','expert.nvq'):
                (pack/name).write_bytes(b'x')
            hashes = []
            for name in ('nord','nordchat'):
                (out/name).write_bytes(b'x')
                (out/name).chmod(0o700)
                hashes.append(hashlib.sha256(b'x').hexdigest()+'  '+name)
            (out/'SHA256SUMS').write_text('\n'.join(hashes))
            args = Namespace(build=out,pack=pack,files=None,experts=pack/'expert.nvq',
                             web=False,vision=False,agent=False,port=8080)
            run = out/'runtime'
            run.mkdir()
            with patch.dict(os.environ, NFA_P4_MAX_SLOTS='128', NFA_CHAT_TOPK='4', NORD_NOCACHE='1'):
                gateway,env = serve.prepare(args,run)
            self.assertEqual(gateway[-2:],['--ctx','65536'])
            self.assertNotIn('-H',gateway)
            self.assertNotIn('NFA_P4_MAX_SLOTS',env)
            self.assertNotIn('NORD_NOCACHE',env)
            self.assertEqual(env['NORD_TOPK'],env['NFA_CHAT_TOPK'])
            self.assertEqual(env['NFA_CHAT_TOPK'],'8')
            self.assertEqual(env['NFA_M52D'],'1')
            argv = shlex.split((run/'engine.sh').read_text().splitlines()[1])
            self.assertEqual(argv[argv.index('--experts')+1],str(args.experts))
            self.assertEqual(argv[argv.index('--ctx')+1],'65568')
            self.assertEqual(argv[-1],'--serve')
            (out/'nord').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError,'changed binary'):
                serve.prepare(args,run)

if __name__=='__main__':
    unittest.main()
