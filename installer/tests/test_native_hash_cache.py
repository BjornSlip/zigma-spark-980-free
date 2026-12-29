"""Exercise native executable hash reuse with real temporary process identities."""
from pathlib import Path
import os,subprocess,tempfile,unittest
SOURCE=Path(__file__).resolve().parents[1]/'robot/src/zigma-free-service'

@unittest.skipUnless(os.name=='posix' and Path('/proc').exists(),'Linux process identities required')
class NativeHashCache(unittest.TestCase):
    def test_reuse_invalid_metadata_and_replacement_process(self):
        text=SOURCE.read_text()
        code=text[text.index('native_hash() ('):text.index('stop_one() {')]
        with tempfile.TemporaryDirectory() as tmp:
            ram=Path(tmp)
            children=[subprocess.Popen(['sleep','60']) for _ in range(2)]
            try:
                def run(pid):
                    script=f'''set -eu
ram={ram}
ticks() {{ awk '{{print $22}}' /proc/$1/stat; }}
sha256sum() {{ echo hash >>"$ram/calls"; command sha256sum "$@"; }}
{code}
native_hash nav {pid}
'''
                    return subprocess.check_output(['sh','-c',script],text=True).strip()
                first=run(children[0].pid)
                self.assertEqual(len(first),64)
                self.assertEqual(run(children[0].pid),first)
                self.assertEqual((ram/'calls').read_text().splitlines(),['hash'])
                (ram/'native-hash-nav').write_text(first+'\ninvalid-metadata\n')
                self.assertEqual(run(children[0].pid),first)
                self.assertEqual(len((ram/'calls').read_text().splitlines()),2)
                self.assertEqual(run(children[1].pid),first)
                self.assertEqual(len((ram/'calls').read_text().splitlines()),3)
                self.assertEqual((ram/'native-hash-nav').stat().st_mode&0o777,0o600)
            finally:
                for child in children:child.terminate();child.wait(timeout=3)
