"""Launch the shipped priority wrappers with inherited nice values, without robots."""
import os
from pathlib import Path
import re
import subprocess
import unittest

SOURCE = Path(__file__).resolve().parents[1] / 'robot/src'


@unittest.skipUnless(os.name == 'posix' and os.geteuid() == 0,
                     'Requires Linux root to raise an inherited nice 19 to 10')
class RuntimePriority(unittest.TestCase):
    def test_all_launch_paths_set_absolute_priority_and_preserve_arguments(self):
        wrappers = []
        for name in ('zigma-free-service', 'zigma-mode-backend'):
            source = (SOURCE / name).read_text()
            self.assertNotIn('nohup nice -n', source)
            wrappers.extend(re.findall(r"nohup sh -c '([^']+)' zigma-priority", source))
        self.assertEqual(len(wrappers), 4)
        probe = ('import os,sys; print(os.getpriority(os.PRIO_PROCESS,0)); '
                 'print(repr(sys.argv[1:]))')
        for wrapper in wrappers:
            for inherited in (0, 10, 19):
                with self.subTest(inherited=inherited, wrapper=wrapper):
                    result = subprocess.run(
                        ['sh', '-c', wrapper, 'zigma-priority', 'python3', '-c', probe,
                         'robot with spaces', '$(must-not-execute)', ''],
                        preexec_fn=lambda: os.setpriority(os.PRIO_PROCESS, 0, inherited),
                        capture_output=True, text=True, timeout=5, check=True)
                    self.assertEqual(result.stdout.splitlines(),
                                     ['10', "['robot with spaces', '$(must-not-execute)', '']"])


if __name__ == '__main__':
    unittest.main()
