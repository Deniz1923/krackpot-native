import importlib.util
import os
import signal
import subprocess
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import tempfile
import time
import unittest

ROOT=Path(__file__).resolve().parents[1]

def module():
    spec=importlib.util.spec_from_file_location('tune_kernel',ROOT/'tools/tune_kernel.py')
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m

class ThermalTests(unittest.TestCase):
    def test_profiler_accepts_both_report_formats_and_rejects_missing_or_empty(self):
        import profile_kernel as p
        with tempfile.TemporaryDirectory() as d:
            folder=Path(d)
            for suffix in ('.ncu-rep','.ncu-repz'):
                with self.subTest(suffix=suffix):
                    path=folder/('kernel'+suffix)
                    path.write_bytes(b'counter report')
                    self.assertEqual(p.find_counter_report(folder),path)
                    path.unlink()
            with self.assertRaises(ValueError):p.find_counter_report(folder)
            (folder/'kernel.ncu-repz').touch()
            with self.assertRaises(ValueError):p.find_counter_report(folder)

    def test_controller_cancellation_during_group_cleanup_still_kills_descendant(self):
        with tempfile.TemporaryDirectory() as d:
            marker=Path(d)/'grandchild.pid';term=Path(d)/'term'
            child=('import os,signal,time; '
                   f'signal.signal(signal.SIGTERM,lambda *a:open({str(term)!r},"w").close()); '
                   f'open({str(marker)!r},"w").write(str(os.getpid())); time.sleep(30)')
            parent=('import subprocess,sys,time; from pathlib import Path; '
                    f'subprocess.Popen([sys.executable,"-c",{child!r}]); p=Path({str(marker)!r}); '
                    '\nwhile not p.exists(): time.sleep(0.01)')
            code=(f'import sys,signal; sys.path.insert(0,{str(ROOT/"tools")!r}); import tune_kernel as m; '
                  'from pathlib import Path; signal.signal(signal.SIGTERM,m.handle_termination); '
                  f'm.guarded_run([{sys.executable!r},"-c",{parent!r}],Path({d!r}),85,'
                  'sensor=lambda:{"temperature":55},process_group=True)')
            controller=subprocess.Popen([sys.executable,'-c',code])
            try:
                deadline=time.monotonic()+3
                while not term.exists() and time.monotonic()<deadline:time.sleep(0.01)
                self.assertTrue(term.exists(),'process-group cleanup did not start')
                controller.send_signal(signal.SIGTERM);controller.wait(timeout=3)
                self.assertEqual(controller.returncode,143)
                status=Path(f'/proc/{int(marker.read_text())}/stat')
                deadline=time.monotonic()+1
                while status.exists() and status.read_text().split()[2]!='Z' and time.monotonic()<deadline:time.sleep(0.01)
                self.assertTrue(not status.exists() or status.read_text().split()[2]=='Z')
            finally:
                if controller.poll() is None:controller.kill();controller.wait(timeout=3)
                if marker.exists():
                    try:os.kill(int(marker.read_text()),signal.SIGKILL)
                    except ProcessLookupError:pass

    def test_profiler_descendant_stopped_even_after_parent_exits(self):
        m=module()
        with tempfile.TemporaryDirectory() as d:
            marker=Path(d)/'grandchild.pid'
            # The profiler may exit while its CUDA child is still alive. Make
            # that child ignore TERM to exercise the group KILL fallback too.
            child=('import os,signal,time; signal.signal(signal.SIGTERM,signal.SIG_IGN); '
                   f'open({str(marker)!r},"w").write(str(os.getpid())); time.sleep(30)')
            parent=('import subprocess,sys,time; from pathlib import Path; '
                    f'subprocess.Popen([sys.executable,"-c",{child!r}]); '
                    f'p=Path({str(marker)!r}); '
                    '\nwhile not p.exists(): time.sleep(0.01)')
            try:
                m.guarded_run([sys.executable,'-c',parent],Path(d),85,
                              sensor=lambda:{'temperature':55},process_group=True)
                pid=int(marker.read_text())
                # An orphan zombie is no longer running and cannot use CUDA.
                status=Path(f'/proc/{pid}/stat')
                deadline=time.monotonic()+1
                while status.exists() and status.read_text().split()[2]!='Z' and time.monotonic()<deadline:
                    time.sleep(0.01)
                self.assertTrue(not status.exists() or status.read_text().split()[2]=='Z')
            finally:
                if marker.exists():
                    try:os.kill(int(marker.read_text()),signal.SIGKILL)
                    except ProcessLookupError:pass

    def test_failed_solution_backup_preserves_original(self):
        import verify_kernel_resume as v
        import shutil
        scratch=None
        try:
            with tempfile.TemporaryDirectory() as d:
                folder=Path(d);report={}
                (folder/'found-during-resume.txt').write_text('existing backup')
                with self.assertRaises(RuntimeError):
                    with v.resume_directory(folder/'report.json',report) as scratch:
                        (scratch/'solution.txt').write_text('test secret')
                self.assertEqual((scratch/'solution.txt').read_text(),'test secret')
                self.assertEqual((folder/'found-during-resume.txt').read_text(),'existing backup')
                self.assertEqual(report['preserved_scratch'],str(scratch))
        finally:
            if scratch is not None:shutil.rmtree(scratch)
    def test_timed_stop_allows_native_graceful_exit(self):
        m=module()
        code='import signal,time; signal.signal(signal.SIGINT,lambda *a:exit(0)); print("ready",flush=True); time.sleep(30)'
        with tempfile.TemporaryDirectory() as d:
            result=m.guarded_run([sys.executable,'-c',code],Path(d),85,sensor=lambda:{'temperature':55},stop_after=0.2)
            self.assertIn('ready',result['output'])
    def test_cutoff_uses_absolute_device_limits_not_tlimit_offsets(self):
        m=module()
        self.assertEqual(m.temperature_ceiling('GPU Target Temperature Specification : 87 C\nGPU Max Operating T.Limit Temp Specification : 0 C'),85)
        self.assertEqual(m.temperature_ceiling('GPU Max Operating Temp : 83 C'),81)
        self.assertEqual(m.temperature_ceiling('GPU Target Temperature : N/A'),65)
        with self.assertRaises(ValueError):m.check_temperature({'temperature':85},85)
    def test_controller_sigterm_reaps_its_child(self):
        with tempfile.TemporaryDirectory() as d:
            marker=Path(d)/'child.pid'
            child=f'import os,time; open({str(marker)!r},"w").write(str(os.getpid())); time.sleep(30)'
            code=(f'import sys,signal; sys.path.insert(0,{str(ROOT/"tools")!r}); import tune_kernel as m; '
                  f'from pathlib import Path; signal.signal(signal.SIGTERM,m.handle_termination); '
                  f'm.guarded_run([{sys.executable!r},"-c",{child!r}],Path({d!r}),65,sensor=lambda:{{"temperature":55}},timeout=30)')
            controller=subprocess.Popen([sys.executable,'-c',code])
            try:
                deadline=time.monotonic()+3
                while not marker.exists() and time.monotonic()<deadline:time.sleep(0.01)
                self.assertTrue(marker.exists())
                controller.send_signal(signal.SIGTERM);controller.wait(timeout=3)
                self.assertEqual(controller.returncode,143)
                with self.assertRaises(ProcessLookupError):os.kill(int(marker.read_text()),0)
            finally:
                if controller.poll() is None:controller.kill();controller.wait(timeout=3)

    def test_invalid_or_hot_sensor_rejected(self):
        m=module()
        self.assertEqual(m.parse_sensor('55, 20.5, 2400')['temperature'],55)
        for value in ('N/A, 20, 2400','nan, 20, 2400','55','-1, 20, 2400'):
            with self.subTest(value=value),self.assertRaises(ValueError):m.parse_sensor(value)
        with self.assertRaises(ValueError):m.check_temperature({'temperature':65},65)

    def test_hot_start_never_launches_child(self):
        m=module()
        with tempfile.TemporaryDirectory() as d:
            marker=Path(d)/'started'
            with self.assertRaises(ValueError):
                m.guarded_run([sys.executable,'-c',f'open({str(marker)!r},"w").close()'],Path(d),65,
                              sensor=lambda:{'temperature':65})
            self.assertFalse(marker.exists())

    def test_overheat_or_sensor_failure_stops_own_cpu_child(self):
        m=module()
        for failure in ('heat','sensor'):
            with self.subTest(failure=failure),tempfile.TemporaryDirectory() as d:
                marker=Path(d)/'child.pid'
                code=f'import os,time; open({str(marker)!r},"w").write(str(os.getpid())); time.sleep(30)'
                calls=0
                def sensor():
                    nonlocal calls
                    calls+=1
                    if calls==1:return {'temperature':55}
                    deadline=time.monotonic()+2
                    while not marker.exists() and time.monotonic()<deadline:time.sleep(0.01)
                    self.assertTrue(marker.exists(),'CPU test child did not start')
                    if failure=='sensor':raise ValueError('sensor unavailable')
                    return {'temperature':65}
                with self.assertRaises(ValueError):
                    m.guarded_run([sys.executable,'-c',code],Path(d),65,sensor=sensor)
                pid=int(marker.read_text())
                with self.assertRaises(ProcessLookupError):os.kill(pid,0)

if __name__=='__main__':unittest.main()
