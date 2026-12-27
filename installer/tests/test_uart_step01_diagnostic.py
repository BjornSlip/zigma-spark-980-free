"""Check that UART bootstrap reports startup script hashes independently of profile selection."""
import importlib.util
from pathlib import Path
import subprocess
import unittest

HERE = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('zigma_uart_step01', HERE/'computer/uart_step01.py')
uart_step01 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(uart_step01)


class UartStep01Diagnostic(unittest.TestCase):
    def test_startup_scripts_always_in_component_inventory(self):
        script = uart_step01.bootstrap_script('ssh-ed25519 AAAA test')
        subprocess.run(['sh', '-n'], input=script, text=True, check=True)
        self.assertIn('status=unreadable', script)
        for name in ('S50app', 'S60wifi'):
            path = f'/root/etc/init.d/{name}'
            self.assertIn(f'report_component {name} {path}', script)
            lines = uart_step01.structured_report(
                f'ZIGMA_COMPONENT name={name} status=present path={path} sha256=' + 'a' * 64)
            self.assertEqual(len(lines), 1)


if __name__ == '__main__':
    unittest.main()
