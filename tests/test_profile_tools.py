"""CPU-only checks for profiling provenance and owned-process monitoring."""
import os
import signal
import subprocess
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import profile_kernel as profile
from benchmark_krackpot import build_configuration

class ProfileTests(unittest.TestCase):
    def test_bundle_runs_sequentially_and_stops_on_failure(self):
        with patch.object(profile.subprocess,'Popen') as run:
            run.return_value.wait.return_value=0;run.return_value.poll.return_value=0
            profile.profile_bundle(Path('/ncu'),Path('/solver'))
            self.assertEqual([c.args[0][c.args[0].index('--analysis')+1] for c in run.call_args_list],['basic','stalls','source'])
        with patch.object(profile.subprocess,'Popen') as run:
            run.return_value.wait.return_value=1;run.return_value.poll.return_value=1
            with self.assertRaises(subprocess.CalledProcessError):profile.profile_bundle(Path('/ncu'),Path('/solver'))
            self.assertEqual(run.call_count,1)

    def test_terminating_bundle_stops_its_current_cpu_controller(self):
        with tempfile.TemporaryDirectory() as d:
            folder=Path(d);marker=folder/'child.pid';stopped=folder/'stopped'
            child=folder/'child.py'
            child.write_text('import os,signal,time,sys\n'
                f'def stop(*a):\n open({str(stopped)!r},"w").close()\n sys.exit(143)\n'
                'signal.signal(signal.SIGTERM,stop)\n'
                f'open({str(marker)!r},"w").write(str(os.getpid()))\ntime.sleep(30)\n')
            code=(f'import sys;sys.path.insert(0,{str(ROOT/"tools")!r});import profile_kernel as p;'
                  f'p.__file__={str(child)!r};sys.argv=["bundle","--ncu",{sys.executable!r},"--binary",'
                  f'{sys.executable!r},"--analysis","all","--allow-gpu"];p.main()')
            parent=subprocess.Popen([sys.executable,'-c',code],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            try:
                deadline=time.monotonic()+3
                while not marker.exists() and time.monotonic()<deadline:time.sleep(0.01)
                self.assertTrue(marker.exists())
                parent.terminate();parent.wait(timeout=3)
                self.assertEqual(parent.returncode,143)
                self.assertTrue(stopped.exists())
                with self.assertRaises(ProcessLookupError):os.kill(int(marker.read_text()),0)
            finally:
                if parent.poll() is None:parent.kill();parent.wait(timeout=3)
                if marker.exists():
                    try:os.kill(int(marker.read_text()),signal.SIGKILL)
                    except ProcessLookupError:pass

    def test_source_and_software_profiles_are_bounded_and_do_not_request_basic_set(self):
        for analysis in ('source','software'):
            command,keys=profile.profile_command(Path('/ncu'),Path('/solver'),Path('/report'),analysis)
            self.assertEqual(keys,4194304)
            self.assertNotIn('--set',command)
            self.assertIn('inst_executed',command[command.index('--metrics')+1])
            self.assertEqual(command[command.index('--launch-count')+1],'1')
            self.assertEqual(command[command.index('--benchmark')+1],'0.001')
        command,keys=profile.profile_command(Path('/ncu'),Path('/solver'),Path('/report'),'basic')
        self.assertEqual(keys,67108864)
        self.assertIn('basic',command)

    def test_configuration_records_promoted_hash_and_diagnostic_flags(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)
            (p/'CMakeCache.txt').write_text('KRACKPOT_HASH_NOINLINE:BOOL=ON\n'
                'KRACKPOT_SHA_VARIANT:STRING=0\nKRACKPOT_BLOCK_SIZE:STRING=64\n'
                'KRACKPOT_RIPEMD_UNROLL:STRING=16\nKRACKPOT_MUL_COMPACT:BOOL=OFF\n'
                'CMAKE_CUDA_FLAGS:STRING=-lineinfo\n')
            config=build_configuration(p/'binary')
            self.assertEqual(config['KRACKPOT_HASH_NOINLINE'],'ON')
            self.assertEqual(config['CMAKE_CUDA_FLAGS'],'-lineinfo')
            self.assertEqual(len(config),6)

    def test_profiler_process_group_allows_child_but_rejects_foreign_client(self):
        profile.verify_profiler_ownership(100,rows='200, 32\n201, 64',get_group=lambda pid:100)
        with self.assertRaisesRegex(ValueError,'competing CUDA'):
            profile.verify_profiler_ownership(100,rows='200, 32',get_group=lambda pid:101)
        with self.assertRaises(ValueError):profile.verify_profiler_ownership(100,rows='invalid')
        def missing(pid):raise ProcessLookupError()
        with self.assertRaises(ValueError):profile.verify_profiler_ownership(100,rows='200, 32',get_group=missing)

if __name__=='__main__':unittest.main()
