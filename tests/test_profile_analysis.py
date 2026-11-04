"""CPU regression: Nsight inline-source aliases must not inflate counters."""
import csv
from pathlib import Path
import sys
import subprocess
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))

class AnalysisTests(unittest.TestCase):
    def test_cli_does_not_overwrite_inline_disassembly_input(self):
        with tempfile.TemporaryDirectory() as d:
            folder=Path(d);source,raw=self.fixture(folder);inline=folder/'inline.sass'
            text=(' .section .text.kernel,"ax",@progbits\n'
                  '/*0000*/ IMAD R0, R1, R2, R3 ;\n'
                  '/*0010*/ @P0 SHF.R R0, R1, R2, R3 ;\n')
            inline.write_text(text)
            result=subprocess.run([sys.executable,str(Path(__file__).resolve().parents[1]/'tools/analyze_profile.py'),
                str(source),'--raw',str(raw),'--inline-sass',str(inline),'--output',str(inline)],capture_output=True,text=True)
            self.assertNotEqual(result.returncode,0)
            self.assertEqual(inline.read_text(),text)

    def test_inline_callsites_join_unique_pcs_only_after_opcode_validation(self):
        from analyze_profile import analyze_source
        with tempfile.TemporaryDirectory() as d:
            folder=Path(d);source,raw=self.fixture(folder);inline=folder/'inline.sass'
            text=(' .section .text.kernel,"ax",@progbits\n'
                  ' .sectioninfo @"SHI_REGISTERS=96"\n'
                  '//## File "a.h", line 5 inlined at "kernel.cu", line 12\n'
                  '//## File "kernel.cu", line 12\n'
                  '/*0000*/ IMAD R0, R1, R2, R3 ;\n'
                  '//## File "kernel.cu", line 20\n'
                  '/*0010*/ @P0 SHF.R R0, R1, R2, R3 ;\n')
            inline.write_text(text)
            result=analyze_source(source,raw,inline)
            sites=result['outermost_callsites']
            self.assertEqual(sum(s['counts']['inst_executed'] for s in sites),15)
            self.assertEqual(sites[0]['line'],12)
            self.assertEqual(sites[0]['counts']['inst_executed'],10)
            inline.write_text(text.replace('SHF.R','IADD3'))
            with self.assertRaisesRegex(ValueError,'opcode'):analyze_source(source,raw,inline)

    def fixture(self,folder,alias_count='10',raw_total='15'):
        source=folder/'source.csv';raw=folder/'raw.csv'
        with source.open('w') as f:
            w=csv.writer(f)
            for filename,line,pc,opcode,count,threads in (
                ('a.h','5','0x100','IMAD R0, R1, R2, R3','10','320'),
                ('kernel.cu','12','0x100','IMAD R0, R1, R2, R3',alias_count,'320'),
                ('b.h','8','0x110','@P0 SHF.R R0, R1, R2, R3','5','160')):
                w.writerows([['File Path',filename],['Function Name','kernel'],
                    ['Line No','Source','Address','Source','inst_executed','thread_inst_executed_true'],
                    [line,'source code','-','-',count,threads],['','',''+pc,opcode,count,threads]])
        with raw.open('w') as f:
            csv.writer(f).writerows([['ID','inst_executed','thread_inst_executed_true'],['','inst','inst'],['0',raw_total,'480']])
        return source,raw

    def test_deduplicates_pc_counts_and_keeps_ambiguous_source_membership(self):
        from analyze_profile import analyze_source
        with tempfile.TemporaryDirectory() as d:
            source,raw=self.fixture(Path(d));result=analyze_source(source,raw)
            self.assertEqual(result['totals']['inst_executed'],15)
            self.assertEqual(result['duplicate_rows'],1)
            self.assertEqual(result['unique_pcs'],2)
            self.assertEqual(result['ambiguous_file_instructions'],10)
            self.assertTrue(result['raw_totals_verified'])
            self.assertEqual(result['opcodes'][0]['opcode'],'IMAD')

    def test_conflicting_aliases_or_launch_totals_fail_closed(self):
        from analyze_profile import analyze_source
        with tempfile.TemporaryDirectory() as d:
            for alias,total in (('11','15'),('10','16'),('10,5','15')):
                source,raw=self.fixture(Path(d),alias,total)
                with self.subTest(alias=alias,total=total),self.assertRaises(ValueError):analyze_source(source,raw)

if __name__=='__main__':unittest.main()
