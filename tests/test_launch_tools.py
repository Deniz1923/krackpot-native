"""CPU-only checks: policy integrity, shared cursors and benchmark interpretation."""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 and not sys.argv[1].startswith('-') else ROOT / 'build/krackpot_native'


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / f'{name}.py')
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


class LaunchTests(unittest.TestCase):
    def test_launcher_carries_saved_full_progress_without_gpu_or_source_changes(self):
        m=module('run_krackpot')
        with tempfile.TemporaryDirectory() as d:
            root=Path(d)
            source=root/'search-progress.dat';target=root/'launcher.dat';exclusions=root/'excluded.txt'
            original=('KRACKPOT_PROGRESS_V1\n00000000000000400000000000000000\n'
                      '00000000000000400000000000000009\n00000000000000400000000000000003\n'
                      '60405c99f8407eaf\n')
            source.write_text(original)
            exclusions.write_text('400000000000000005 400000000000000007\n')
            command=[str(BINARY),'--range-start','400000000000000000','--range-end','400000000000000009',
                     '--exclude',str(exclusions),'--progress',str(target)]
            self.assertEqual(m.carry_full_progress(root,command),0)
            saved=target.read_bytes()
            self.assertEqual(saved.decode().splitlines()[4],'00000000000000400000000000000003')
            self.assertEqual(source.read_text(),original)
            source.write_text('corrupt\n')
            self.assertNotEqual(m.carry_full_progress(root,command),0)
            self.assertEqual(target.read_bytes(),saved)
            self.assertFalse((root/'calibration.bin').exists())

    def test_register_switch_keeps_progress_and_preview_writes_nothing(self):
        m = module('run_krackpot')
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            import shutil
            shutil.copytree(ROOT / 'config', root / 'config')
            for build in ('build', 'build-reg96'):
                (root / build).mkdir()
                (root / build / 'krackpot_native').symlink_to(BINARY)
            a, run_a, _ = m.prepare(root, '64')
            b, run_b, _ = m.prepare(root, '96')
            self.assertEqual(run_a, run_b)
            self.assertEqual(a[1:], b[1:])
            self.assertEqual(a[a.index('--progress') + 1], str(run_a / 'search-progress.dat'))
            self.assertFalse((root / 'runs').exists())
            sequential, run_seq, _ = m.prepare(root, '64', shuffled=False)
            self.assertIn('--shuffle', a)
            self.assertIn('--sequential', sequential)
            self.assertEqual(run_seq, run_a)
            self.assertEqual(sequential[sequential.index('--progress')+1],a[a.index('--progress')+1])
            excluded = next((root / 'config/coverage').glob('*/excluded.txt'))
            excluded.write_text(excluded.read_text() + '400000000000000000 400000000000000001\n')
            with self.assertRaisesRegex(ValueError, 'digest'):
                m.prepare(root, '64')

    def test_plan_runs_real_cpu_validation_without_runtime_files(self):
        import shutil
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            shutil.copytree(ROOT / 'config', root / 'config')
            (root / 'build').mkdir()
            (root / 'build/krackpot_native').symlink_to(BINARY)
            command, _, _ = module('run_krackpot').prepare(root, '64')
            result = subprocess.run(command + ['--plan'], cwd=d,
                                    capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('1180542485741789249536', result.stdout)
            self.assertNotIn('Using GPU:', result.stdout)
            self.assertFalse((root / 'runs').exists())
            self.assertFalse((root / 'calibration.bin').exists())


class BenchmarkTests(unittest.TestCase):
    def test_gpu_resume_requires_explicit_opt_in(self):
        result=subprocess.run([sys.executable,str(ROOT/'tests/test_gpu_resume.py'),str(BINARY)],
                              capture_output=True,text=True,env={'PATH':''},timeout=5)
        self.assertNotEqual(result.returncode,0)
        self.assertIn('--allow-gpu',result.stderr)

    def test_idle_guard_accepts_desktop_but_rejects_search_processes(self):
        m = module('benchmark_krackpot')
        # GPU display compositors also appear in the CUDA process query on this driver.
        self.assertEqual(m.competing_processes('1327, 7', lambda pid: '/usr/bin/kwin_wayland'), [])
        self.assertEqual(m.competing_processes('1327, 7\n4567, 32',
                                              lambda pid: '/usr/bin/kwin_wayland' if pid == 1327 else '/tmp/krackpot_native'),
                         ['4567, 32'])
        self.assertEqual(m.competing_processes('1327, 7', lambda pid: '/tmp/kwin_wayland'), ['1327, 7'])
        self.assertEqual(m.competing_processes('1327, 7', lambda pid: None, lambda pid: True), [])
        self.assertEqual(m.competing_processes('1327, 7', lambda pid: None, lambda pid: False), ['1327, 7'])

    def test_requires_explicit_opt_in_before_any_external_commands(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / 'result.json'
            result = subprocess.run([sys.executable, str(ROOT / 'tools/benchmark_krackpot.py'),
                                     '--output', str(out)], capture_output=True, text=True,
                                    env={'PATH': ''}, timeout=5)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('--allow-gpu', result.stderr)
            self.assertFalse(out.exists())

    def test_parser_requires_one_nonempty_successful_measurement(self):
        m = module('benchmark_krackpot')
        valid = ('Synthetic benchmark: 905 batches, 5.003 seconds, 758.68 Mkeys/s wall '
                 '(including host transfers); no search progress advanced.\n')
        self.assertEqual(m.parse_measurement(valid)['mkeys_per_second'], 758.68)
        for bad in ('', valid + valid, valid.replace('905 batches', '0 batches'),
                    valid.replace('758.68', '0.00')):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                m.parse_measurement(bad)

    def test_summary_uses_balanced_pairs_and_does_not_claim_noisy_win(self):
        m = module('benchmark_krackpot')
        order = ['64', '96', '96', '64', '64', '96', '96', '64']
        stable = [dict(registers=r, mkeys_per_second=100 if r == '64' else 102) for r in order]
        summary = m.summarize(stable)
        self.assertAlmostEqual(summary['median_paired_gain_percent'], 2)
        self.assertEqual(summary['pairs_won_by_96'], 4)
        self.assertEqual(summary['faster_in_all_pairs'], '96')
        for i in (2, 6):
            stable[i]['mkeys_per_second'] = 99
        self.assertIsNone(m.summarize(stable)['faster_in_all_pairs'])
        with self.assertRaises(ValueError):
            m.summarize(stable[:3])


if __name__ == '__main__':
    unittest.main()
