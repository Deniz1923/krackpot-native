"""CPU-only suite-control regressions; never query or initialize CUDA."""
import importlib.util
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))

def module():
    import optimization_suite
    return optimization_suite

class SuiteTests(unittest.TestCase):
    def test_full_workflow_and_rejected_action_resume_use_only_cpu_fakes(self):
        m=module()
        for fail_postcheck,combine in ((False,False),(True,False),(False,True)):
            with self.subTest(fail_postcheck=fail_postcheck,combine=combine),tempfile.TemporaryDirectory() as d:
                root=Path(d);prepared=root/'runs/optimization-suite/prepared.json'
                prepared.parent.mkdir(parents=True)
                configs={}
                def make_artifacts(name):
                    folder=root/name;folder.mkdir();artifacts={}
                    for kind in ('solver','hash','arithmetic','field'):
                        p=folder/kind;p.write_bytes(b'CPU fake')
                        artifacts[kind]=dict(path=str(p),sha256=m.file_hash(p))
                    return artifacts
                items=[('baseline','0'),('fast','1'),('slow','2')]+([('fast2','0')] if combine else [])
                for name,variant in items:
                    configs[name]=dict(name=name,flags=m.DEFAULTS|{'KRACKPOT_SHA_VARIANT':variant,
                                       'KRACKPOT_HASH_NOINLINE':'ON'},artifacts=make_artifacts(name))
                if combine:configs['fast2']['flags']['KRACKPOT_RIPEMD_UNROLL']='4'
                vector=root/'vectors';vector.write_bytes(b'CPU fake vectors')
                data=dict(source_sha256=m.source_fingerprint(root),configurations=configs,
                          vectors={kind:dict(path=str(vector),sha256=m.file_hash(vector),count=2) for kind in ('hash','arithmetic','field')})
                prepared.write_text(json.dumps(data));calls=[];idle_calls=0;failed=False
                def idle():
                    nonlocal idle_calls,failed
                    idle_calls+=1
                    if fail_postcheck and idle_calls==4:
                        failed=True;raise ValueError('competing CUDA at final validation')
                def fake_run(command,cwd,limit,**kwargs):
                    calls.append(command)
                    p=Path(command[0]);name=p.parent.name
                    if p.name=='hash':output='GPU hash vectors: 2 matched'
                    elif p.name=='arithmetic':output='GPU arithmetic: 2 matched'
                    elif p.name=='field':output='GPU field vectors: 2 matched'
                    elif '--selftest' in command:output='GPU pipeline selftest: all tests passed'
                    elif '--shuffle' in command:
                        state=Path(cwd)/'search-progress.dat'
                        old=state.read_text().splitlines() if state.exists() else ['KRACKPOT_PROGRESS_V3','0','0','0','0','seed','32','0','0']
                        output=f'saved permutation position {int(old[7],16)}, offset {int(old[8],16)}\nSearch stopped. Total checked this session: 1028 keys'
                        old[8]=format(int(old[8],16)+1028,'x');state.write_text('\n'.join(old)+'\n')
                    else:
                        speed={'baseline':100,'fast':105,'slow':98,'fast2':104,'combined':112}[name]
                        output=f'Synthetic benchmark: 1 batches, 2.000 seconds, {speed}.00 Mkeys/s wall'
                    return dict(output=output,samples=[{'temperature':55}],peak_c=55)
                def fake_build(config):
                    self.assertEqual(config['flags']['KRACKPOT_SHA_VARIANT'],'1')
                    self.assertEqual(config['flags']['KRACKPOT_HASH_NOINLINE'],'ON')
                    self.assertEqual(config['flags']['KRACKPOT_RIPEMD_UNROLL'],'4')
                    return config|dict(artifacts=make_artifacts('combined'))
                with contextlib.ExitStack() as stack,contextlib.redirect_stdout(io.StringIO()):
                    for name,value in (('ROOT',root),('PREPARED',prepared),('require_ac',lambda:{'AC':True}),
                                       ('require_idle',idle),('ac_sensor',lambda:lambda:{'temperature':55}),
                                       ('cool_down',lambda *a,**k:{'temperature':55}),('guarded_run',fake_run),
                                       ('build_candidate',fake_build)):
                        stack.enter_context(patch.object(m,name,value))
                    stack.enter_context(patch.object(m.subprocess,'run',return_value=subprocess.CompletedProcess([],0,'GPU Target Temperature : 87 C','')))
                    if fail_postcheck:
                        with self.assertRaisesRegex(ValueError,'final validation'):m.run_suite()
                        report_path=next(prepared.parent.glob('run-*/report.json'))
                        partial=json.loads(report_path.read_text())
                        self.assertEqual(partial['actions'],{},'rejected measurement must not be reused')
                        self.assertTrue(failed)
                        m.run_suite(report_path)
                        self.assertEqual(sum(Path(c[0]).parent.name=='baseline' and Path(c[0]).name=='hash' for c in calls),2)
                    else:
                        m.run_suite();report_path=next(prepared.parent.glob('run-*/report.json'))
                    report=json.loads(report_path.read_text())
                    self.assertTrue(report['complete'])
                    expected=['fast','fast2','combined'] if combine else ['fast']
                    self.assertEqual(report['measured_winners'],expected)
                    for name in expected:self.assertEqual(len(report['resume_verified'][name]),3)
                    self.assertNotIn('slow',report['confirmation'])

    def test_compute_guard_allows_own_pid_and_rejects_other_clients(self):
        m=module()
        m.verify_compute_ownership(123,rows='123, 30')
        with self.assertRaisesRegex(ValueError,'competing CUDA'):
            m.verify_compute_ownership(123,rows='123, 30\n456, 64')
        with self.assertRaises(ValueError):m.verify_compute_ownership(123,rows='invalid')

    def test_compute_guard_failure_stops_owned_cpu_child(self):
        from tune_kernel import guarded_run
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);marker=root/'child.pid'
            code=f'import os,time; open({str(marker)!r},"w").write(str(os.getpid())); time.sleep(30)'
            def check(pid):
                if marker.exists():
                    self.assertEqual(pid,int(marker.read_text()))
                    raise ValueError('competing CUDA client')
            with self.assertRaisesRegex(ValueError,'competing CUDA'):
                guarded_run([sys.executable,'-c',code],root,85,sensor=lambda:{'temperature':55},
                            process_check=check,process_group=True)
            with self.assertRaises(ProcessLookupError):os.kill(int(marker.read_text()),0)

    def test_ac_requires_positive_external_power_reading(self):
        m=module()
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);adapter=root/'AC';adapter.mkdir()
            (adapter/'type').write_text('Mains')
            for value in ('0','N/A',''):
                (adapter/'online').write_text(value)
                with self.subTest(value=value),self.assertRaises(ValueError):m.require_ac(root)
            (adapter/'online').write_text('1')
            self.assertTrue(m.require_ac(root)['AC'])
            (adapter/'type').write_text('Battery')
            with self.assertRaises(ValueError):m.require_ac(root)

    def test_unplugging_stops_a_running_cpu_child(self):
        m=module()
        from tune_kernel import guarded_run
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);adapter=root/'AC';adapter.mkdir()
            (adapter/'type').write_text('Mains');online=adapter/'online';online.write_text('1')
            marker=root/'child.pid'
            code=f'import os,time; open({str(marker)!r},"w").write(str(os.getpid())); open({str(online)!r},"w").write("0"); time.sleep(30)'
            with self.assertRaisesRegex(ValueError,'AC power'):
                guarded_run([sys.executable,'-c',code],root,85,
                            sensor=m.ac_sensor(root,lambda:{'temperature':55}),process_group=True)
            with self.assertRaises(ProcessLookupError):os.kill(int(marker.read_text()),0)

    def test_plan_needs_no_external_commands(self):
        result=subprocess.run([sys.executable,str(ROOT/'tools/optimization_suite.py'),'--plan'],
                              env={'PATH':''},capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        data=json.loads(result.stdout)
        self.assertEqual(len(data['candidates']),11)
        self.assertEqual(len({x['name'] for x in data['candidates']}),11)

    def test_arithmetic_batch_uses_promoted_baseline_and_isolated_knobs(self):
        result=subprocess.run([sys.executable,str(ROOT/'tools/optimization_suite.py'),
                               '--batch','arithmetic','--plan'],env={'PATH':''},
                              capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,0,result.stderr)
        configs=json.loads(result.stdout)['candidates']
        self.assertEqual([x['name'] for x in configs],['baseline','mul-column','reduce-fused'])
        baseline=configs[0]['flags']
        self.assertEqual(baseline['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(baseline['KRACKPOT_MAX_REGISTERS'],'96')
        self.assertEqual(baseline['KRACKPOT_BATCHES_PER_THREAD'],'4')
        for candidate,knob in zip(configs[1:],('KRACKPOT_MUL_COLUMN','KRACKPOT_REDUCE_FUSED')):
            self.assertEqual({k for k,v in candidate['flags'].items() if v!=baseline[k]},{knob})
            self.assertTrue(candidate['build_tag'].startswith('arithmetic-'))

    def test_pair_decision_requires_consistent_gain(self):
        m=module()
        def rows(rates):
            names=('baseline','candidate','candidate','baseline','baseline','candidate','candidate','baseline')
            return [dict(name=n,mkeys_per_second=r) for n,r in zip(names,rates)]
        summary=m.summarize_pairs(rows([100,104,104,100,100,104,104,100]),'baseline','candidate')
        self.assertTrue(summary['qualifies'])
        self.assertFalse(m.summarize_pairs(rows([100,110,99,100,100,110,110,100]),'baseline','candidate')['qualifies'])
        with self.assertRaises(ValueError):m.summarize_pairs(rows([100,104]),'baseline','candidate')

    def test_pair_summary_retains_run_context_in_both_orders(self):
        def row(name, speed, clock):
            return dict(name=name,mkeys_per_second=speed,peak_c=70,
                        samples=[dict(clock_mhz=100,watts=1),dict(clock_mhz=clock,watts=50),
                                 dict(clock_mhz=clock+20,watts=60),dict(clock_mhz=100,watts=1)])
        result=module().summarize_pairs([row('base',100,2000),row('test',110,2100),
                                         row('test',90,1900),row('base',100,2050)],'base','test')
        self.assertAlmostEqual(result['min_gain_percent'],-10)
        self.assertAlmostEqual(result['max_gain_percent'],10)
        self.assertEqual(result['pair_telemetry'][0]['test'],
                         dict(median_clock_mhz=2110,median_watts=55,peak_c=70))
        self.assertEqual(result['pair_telemetry'][1]['base']['median_clock_mhz'],2060)
        self.assertFalse(result['promising'])

    def test_geometry_batch_keeps_current_arithmetic_and_changes_one_knob(self):
        configs=module().candidates('geometry');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','reg80','reg112','batches2','batches8'])
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_MAX_REGISTERS'],'96')
        self.assertEqual(base['KRACKPOT_BATCHES_PER_THREAD'],'4')
        for c,knob in zip(configs[1:],['KRACKPOT_MAX_REGISTERS']*2+['KRACKPOT_BATCHES_PER_THREAD']*2):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{knob})
            self.assertEqual(c['build_tag'],'geometry-'+c['name'])

    def test_changed_source_or_binary_invalidates_preparation(self):
        m=module()
        with tempfile.TemporaryDirectory() as d:
            root=Path(d);(root/'src').mkdir();source=root/'src/a.c';source.write_text('original')
            binary=root/'binary';binary.write_bytes(b'prepared')
            data=dict(source_sha256=m.source_fingerprint(root),configurations={'baseline':{
                'artifacts':{'binary':{'path':str(binary),'sha256':m.file_hash(binary)}}}})
            m.validate_manifest(root,data)
            source.write_text('changed')
            with self.assertRaisesRegex(ValueError,'source'):m.validate_manifest(root,data)
            source.write_text('original');binary.write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError,'artifact'):m.validate_manifest(root,data)

    def test_boundary_batch_changes_one_function_and_preserves_promoted_settings(self):
        configs=module().candidates('boundaries');base=configs[0]['flags']
        self.assertEqual(len(configs),4)
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_MAX_REGISTERS'],'96')
        self.assertEqual(base['KRACKPOT_BATCHES_PER_THREAD'],'4')
        for c,knob in zip(configs[1:],('KRACKPOT_SHA_NOINLINE','KRACKPOT_RIPEMD_NOINLINE','KRACKPOT_INVERSE_NOINLINE')):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{knob})
            self.assertEqual(c['flags'][knob],'ON')
            self.assertEqual(c['build_tag'],'boundaries-'+c['name'])

    def test_ptx_batch_isolates_each_multiplier_on_promoted_baseline(self):
        configs=module().candidates('mul-ptx');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','product-carry','row-sweeps','column-carry'])
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'0')
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        for i,c in enumerate(configs[1:],1):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{'KRACKPOT_MUL_PTX'})
            self.assertEqual(c['flags']['KRACKPOT_MUL_PTX'],str(i))
            self.assertEqual(c['flags']['KRACKPOT_MUL_COLUMN'],'OFF')
            self.assertEqual(c['flags']['KRACKPOT_MUL_COMPACT'],'OFF')

    def test_hash_scheduling_batch_keeps_ptx_winner_and_isolates_changes(self):
        configs=module().candidates('hash-scheduling');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','sha-preadd','sha-ptx','ripemd-paired'])
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(base['KRACKPOT_SHA_VARIANT'],'0')
        for c,knob in zip(configs[1:],['KRACKPOT_SHA_SCHEDULE']*2+['KRACKPOT_RIPEMD_SCHEDULE']):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{knob})

    def test_pair_batch_preserves_winner_and_only_shares_point_inputs(self):
        configs=module().candidates('point-pairs');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','shared-inputs'])
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertEqual(base['KRACKPOT_SHA_SCHEDULE'],'0')
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'0')
        self.assertEqual({k for k,v in configs[1]['flags'].items() if v!=base[k]},{'KRACKPOT_POINT_SHARED'})

    def test_split_kernels_batch_uses_promoted_baseline_and_bounded_split_variants(self):
        configs=module().candidates('split-kernels');base=configs[0]['flags']
        self.assertEqual(configs[0]['name'],'baseline')
        self.assertEqual(base['KRACKPOT_SPLIT_KERNELS'],'OFF')
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        self.assertGreaterEqual(len(configs),5)
        for c in configs[1:]:
            self.assertEqual(c['flags']['KRACKPOT_SPLIT_KERNELS'],'ON')
            self.assertEqual(c['flags']['KRACKPOT_MUL_PTX'],'3')
            self.assertEqual(c['flags']['KRACKPOT_REDUCE_FUSED'],'ON')
            self.assertTrue(c['build_tag'].startswith('split-'))

    def test_ripemd_const_batch_keeps_promoted_baseline_and_isolates_ripemd_schedule(self):
        configs=module().candidates('ripemd-const');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','const-tables','const-interleaved','const-split-lanes'])
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'0')
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_HASH_NOINLINE'],'ON')
        for idx,c in enumerate(configs[1:],2):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{'KRACKPOT_RIPEMD_SCHEDULE'})
            self.assertEqual(c['flags']['KRACKPOT_RIPEMD_SCHEDULE'],str(idx))
            self.assertEqual(c['build_tag'],'ripemd-const-'+c['name'])

    def test_field_ptx_batch_uses_promoted_ripemd_baseline_and_isolates_knobs(self):
        configs=module().candidates('field-ptx');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','add-ptx','reduce-compact','both'])
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'3')
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        self.assertEqual(base['KRACKPOT_REDUCE_FUSED'],'ON')
        self.assertEqual(base['KRACKPOT_ADD_PTX'],'OFF')
        self.assertEqual(base['KRACKPOT_REDUCE_COMPACT'],'OFF')
        self.assertEqual({k for k,v in configs[1]['flags'].items() if v!=base[k]},{'KRACKPOT_ADD_PTX'})
        self.assertEqual({k for k,v in configs[2]['flags'].items() if v!=base[k]},{'KRACKPOT_REDUCE_COMPACT'})
        self.assertEqual({k for k,v in configs[3]['flags'].items() if v!=base[k]},{'KRACKPOT_ADD_PTX','KRACKPOT_REDUCE_COMPACT'})

    def test_square_ptx_batch_uses_promoted_field_ptx_baseline_and_isolates_square_knob(self):
        configs=module().candidates('square-ptx');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','square-auto','square-noinline','square-inline'])
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'0')
        self.assertEqual(base['KRACKPOT_ADD_PTX'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_COMPACT'],'ON')
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'3')
        self.assertEqual(base['KRACKPOT_MUL_PTX'],'3')
        for idx,c in enumerate(configs[1:],1):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{'KRACKPOT_SQUARE_PTX'})
            self.assertEqual(c['flags']['KRACKPOT_SQUARE_PTX'],str(idx))
            self.assertEqual(c['build_tag'],'square-ptx-'+c['name'])

    def test_hash_opt_batch_uses_promoted_square_baseline_and_isolates_hash_knobs(self):
        configs=module().candidates('hash-opt');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','sha-const','ripemd-early','pack-prmt','all-three'])
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'3')
        self.assertEqual(base['KRACKPOT_SHA_SCHEDULE'],'0')
        self.assertEqual(base['KRACKPOT_RIPEMD_EARLY'],'OFF')
        self.assertEqual(base['KRACKPOT_PACK_PRMT'],'OFF')
        self.assertEqual({k for k,v in configs[1]['flags'].items() if v!=base[k]},{'KRACKPOT_SHA_SCHEDULE'})
        self.assertEqual({k for k,v in configs[2]['flags'].items() if v!=base[k]},{'KRACKPOT_RIPEMD_EARLY'})
        self.assertEqual({k for k,v in configs[3]['flags'].items() if v!=base[k]},{'KRACKPOT_PACK_PRMT'})
        self.assertEqual({k for k,v in configs[4]['flags'].items() if v!=base[k]},{'KRACKPOT_SHA_SCHEDULE','KRACKPOT_RIPEMD_EARLY','KRACKPOT_PACK_PRMT'})

    def test_ripemd_early_batch_isolates_early_exit_on_promoted_baseline(self):
        configs=module().candidates('ripemd-early');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','ripemd-early'])
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'3')
        self.assertEqual(base['KRACKPOT_RIPEMD_EARLY'],'OFF')
        self.assertEqual({k for k,v in configs[1]['flags'].items() if v!=base[k]},{'KRACKPOT_RIPEMD_EARLY'})

    def test_geometry_ptx_batch_isolates_one_geometry_knob_on_promoted_baseline(self):
        configs=module().candidates('geometry-ptx');base=configs[0]['flags']
        expected_knobs={'reg80':'KRACKPOT_MAX_REGISTERS','reg128':'KRACKPOT_MAX_REGISTERS',
                        'reg0':'KRACKPOT_MAX_REGISTERS','half64':'KRACKPOT_BATCH_HALF',
                        'half256':'KRACKPOT_BATCH_HALF','batches2':'KRACKPOT_BATCHES_PER_THREAD',
                        'batches8':'KRACKPOT_BATCHES_PER_THREAD','block128':'KRACKPOT_BLOCK_SIZE'}
        self.assertEqual([c['name'] for c in configs],['baseline']+list(expected_knobs))
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'3')
        self.assertEqual(base['KRACKPOT_ADD_PTX'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_COMPACT'],'ON')
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'3')
        for c in configs[1:]:
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{expected_knobs[c['name']]})
            self.assertEqual(c['build_tag'],'geom-ptx-'+c['name'])

    def test_kernel_opt_batch_isolates_one_knob_on_promoted_baseline(self):
        configs=module().candidates('kernel-opt');base=configs[0]['flags']
        expected_knobs={'restrict-hoist':'KRACKPOT_TABLE_PLACEMENT',
                        'const-tables':'KRACKPOT_TABLE_PLACEMENT',
                        'full-batch':'KRACKPOT_FULL_BATCH_FAST',
                        'hash-reg-abi':'KRACKPOT_HASH_REG_ABI',
                        'windowed-init':'KRACKPOT_WINDOWED_INIT'}
        self.assertEqual([c['name'] for c in configs],['baseline']+list(expected_knobs))
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'3')
        self.assertEqual(base['KRACKPOT_ADD_PTX'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_COMPACT'],'ON')
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'3')
        self.assertEqual(base['KRACKPOT_TABLE_PLACEMENT'],'0')
        self.assertEqual(base['KRACKPOT_FULL_BATCH_FAST'],'OFF')
        self.assertEqual(base['KRACKPOT_HASH_REG_ABI'],'OFF')
        self.assertEqual(base['KRACKPOT_WINDOWED_INIT'],'OFF')
        for c in configs[1:]:
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{expected_knobs[c['name']]})
            self.assertEqual(c['build_tag'],'kernel-opt-'+c['name'])

    def test_int32_opt_batch_isolates_one_knob_on_promoted_baseline(self):
        configs=module().candidates('int32-opt');base=configs[0]['flags']
        expected_knobs={'safegcd':'KRACKPOT_INV_SAFEGCD',
                        'reduce-ptx':'KRACKPOT_REDUCE_PTX',
                        'lazy-mod':'KRACKPOT_LAZY_MOD'}
        self.assertEqual([c['name'] for c in configs],['baseline']+list(expected_knobs))
        self.assertEqual(base['KRACKPOT_SQUARE_PTX'],'3')
        self.assertEqual(base['KRACKPOT_ADD_PTX'],'ON')
        self.assertEqual(base['KRACKPOT_REDUCE_COMPACT'],'ON')
        self.assertEqual(base['KRACKPOT_INV_SAFEGCD'],'OFF')
        self.assertEqual(base['KRACKPOT_REDUCE_PTX'],'OFF')
        self.assertEqual(base['KRACKPOT_LAZY_MOD'],'OFF')
        for c in configs[1:]:
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{expected_knobs[c['name']]})
            self.assertEqual(c['build_tag'],'int32-opt-'+c['name'])

    def test_safegcd_opt_batch_uses_promoted_safegcd_baseline(self):
        configs=module().candidates('safegcd-opt');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],['baseline','lazy-mod','half64','half64-g8','half32-g8'])
        self.assertEqual(base['KRACKPOT_INV_SAFEGCD'],'ON')
        self.assertEqual(base['KRACKPOT_LAZY_MOD'],'OFF')
        self.assertEqual(base['KRACKPOT_BATCH_HALF'],'128')
        self.assertEqual(base['KRACKPOT_BATCHES_PER_THREAD'],'4')
        self.assertEqual({k for k,v in configs[1]['flags'].items() if v!=base[k]},{'KRACKPOT_LAZY_MOD'})
        self.assertEqual({k for k,v in configs[2]['flags'].items() if v!=base[k]},{'KRACKPOT_BATCH_HALF'})
        self.assertEqual({k for k,v in configs[3]['flags'].items() if v!=base[k]},{'KRACKPOT_BATCH_HALF','KRACKPOT_BATCHES_PER_THREAD'})
        self.assertEqual({k for k,v in configs[4]['flags'].items() if v!=base[k]},{'KRACKPOT_BATCH_HALF','KRACKPOT_BATCHES_PER_THREAD'})

    def test_fma_offload_batch_isolates_hash_fma_on_promoted_safegcd(self):
        configs=module().candidates('fma-offload');base=configs[0]['flags']
        self.assertEqual([c['name'] for c in configs],
                         ['baseline','fma-shr-add','fma-all-add','fma-rot-light','fma-rot-heavy'])
        self.assertEqual(base['KRACKPOT_INV_SAFEGCD'],'ON')
        self.assertEqual(base['KRACKPOT_RIPEMD_SCHEDULE'],'3')
        self.assertEqual(base['KRACKPOT_SHA_SCHEDULE'],'0')
        self.assertEqual(base['KRACKPOT_HASH_FMA'],'0')
        for idx,c in enumerate(configs[1:],1):
            self.assertEqual({k for k,v in c['flags'].items() if v!=base[k]},{'KRACKPOT_HASH_FMA'})
            self.assertEqual(c['flags']['KRACKPOT_HASH_FMA'],str(idx))
            self.assertEqual(c['build_tag'],'fma-offload-'+c['name'])

if __name__=='__main__':unittest.main()
