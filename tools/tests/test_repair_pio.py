from pathlib import Path
import importlib.util
import os
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('repair_pio', ROOT/'tools/build/repair_pio.py')
m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)

class Repair(unittest.TestCase):
    def test_backup_constraints_and_visible_commands(self):
        with tempfile.TemporaryDirectory(prefix='pio repair ') as tmp:
            root = Path(tmp); penv = root/'penv'; penv.mkdir()
            (penv/'old').write_text('keep')
            packages = root/'packages'; packages.mkdir(); (packages/'keep').write_text('keep')
            constraints = root/'constraints.txt'; constraints.write_text('pioarduino==6.1.19\n')
            with patch.object(m, 'run') as run:
                backup = m.repair(root, 'current-python', constraints)
            self.assertEqual((backup/'old').read_text(), 'keep')
            self.assertEqual((packages/'keep').read_text(), 'keep')
            self.assertEqual(len(run.call_args_list), 6)
            for call in run.call_args_list:
                self.assertEqual(call.kwargs['env']['PIP_CONSTRAINT'], str(constraints))
                self.assertEqual(call.kwargs['env']['UV_CONSTRAINT'], str(constraints))
                self.assertNotIn('stdout', call.kwargs)
                self.assertNotIn('stderr', call.kwargs)
            install = run.call_args_list[2].args[0]
            self.assertIn('pioarduino==6.1.19', install)
            self.assertIn('uv>=0.1.0', install)
            self.assertNotIn('platformio==6.1.19', install)
            self.assertEqual(run.call_args_list[0].args[0][:3], ['current-python','-m','venv'])

    def test_failure_keeps_backup_and_propagates(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); (root/'penv').mkdir(); (root/'penv/old').write_text('keep')
            constraints = root/'constraints.txt'; constraints.touch()
            with patch.object(m, 'run', side_effect=subprocess.CalledProcessError(106, ['python'])):
                with self.assertRaises(subprocess.CalledProcessError):
                    m.repair(root, 'python', constraints)
            backups = list(root.glob('penv.before-horizon-*'))
            self.assertEqual(len(backups), 1)
            self.assertEqual((backups[0]/'old').read_text(), 'keep')

    def test_requires_confirmation_and_constraints_before_changes(self):
        with self.assertRaises(SystemExit): m.main([])
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); (root/'penv').mkdir()
            with self.assertRaises(RuntimeError): m.repair(root, 'python', root/'missing')
            self.assertTrue((root/'penv').exists())
            self.assertFalse(list(root.glob('penv.before-horizon-*')))

    def test_core_dir_uses_platformio_not_assumed_home(self):
        with tempfile.TemporaryDirectory() as tmp:
            with patch.object(m.subprocess, 'run', return_value=subprocess.CompletedProcess([],0,tmp+'\n','')) as run:
                self.assertEqual(m.core_directory('python'),Path(tmp).resolve())
            self.assertIn('ProjectConfig',run.call_args.args[0][-1])

if __name__ == '__main__': unittest.main()
