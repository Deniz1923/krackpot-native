#!/usr/bin/env python3
"""Summarize Nsight C-locale source CSV without double-counting inline aliases.

Counts are dynamic warp instructions or sampled warp states, not wall time.
Source lines may share a PC; their memberships are deliberately non-additive.
"""
import argparse
import collections
import csv
from pathlib import Path
import re

from benchmark_krackpot import save_report

def counter(text):
    if text in ('','-','N/A'):return None
    if not re.fullmatch(r'(?:[0-9]+|[0-9]{1,3}(?:,[0-9]{3})+)',text):
        raise ValueError(f'Expected an integer counter in C locale, got {text!r}')
    return int(text.replace(',',''))

def source_pcs(source):
    pcs={};file='';line=None;code='';metrics=[];duplicates=0
    with source.open() as f:source_rows=list(csv.reader(f))
    for row in source_rows:
        if not row:continue
        if row[0]=='File Path':file=row[1];line=None;code=''
        elif row[:4]==['Line No','Source','Address','Source']:metrics=row[4:]
        elif len(row)>=4 and row[0].isdigit():line=int(row[0]);code=row[1]
        elif len(row)>=4 and row[2].startswith('0x'):
            if len(row)!=len(metrics)+4:raise ValueError('Unexpected source CSV columns')
            pc=int(row[2],16);assembly=' '.join(row[3].split())
            values={m:counter(v) for m,v in zip(metrics,row[4:])}
            location=(file,line,code)
            if pc in pcs:
                duplicates+=1;entry=pcs[pc]
                if entry['assembly']!=assembly:raise ValueError('Conflicting instruction for repeated PC')
                for m,v in values.items():
                    if v is not None and entry['counts'].get(m) not in (None,v):
                        raise ValueError('Conflicting metric counts for repeated PC')
                    if v is not None:entry['counts'][m]=v
                entry['locations'].add(location)
            else:pcs[pc]=dict(assembly=assembly,counts=values,locations={location})
    if not pcs or not any('inst_executed' in p['counts'] for p in pcs.values()):
        raise ValueError('No per-PC instruction data found')
    return pcs,duplicates

def opcode(assembly):
    tokens=assembly.split();index=1 if tokens[0].startswith('@') else 0
    return tokens[index].split('.')[0].rstrip(';')

def inline_callsites(path,pcs):
    # Supported layout: one text section with section-relative instruction
    # offsets. Validate every PC/opcode; reject other layouts rather than guess.
    sites={};context=('<unknown>',0);text_sections=0;in_text=False
    for line in path.read_text().splitlines():
        if re.match(r'\s*\.section\s',line):
            in_text=line.strip().split()[1].startswith('.text.')
            if in_text:text_sections+=1
        if not in_text:continue
        frames=list(re.finditer(r'(?://## File|inlined at) "([^"]+)", line ([0-9]+)',line))
        if frames:context=(frames[-1][1],int(frames[-1][2]))
        instruction=re.match(r'\s*/\*([0-9a-f]+)\*/\s+(.+?);',line)
        if instruction:sites[int(instruction[1],16)]=(opcode(instruction[2]),context)
    if text_sections!=1:raise ValueError('Inline join requires exactly one GPU text section')
    base=min(pcs);result={}
    if len(sites)!=len(pcs):raise ValueError('Disassembly and source PC counts differ')
    for pc,entry in pcs.items():
        if pc-base not in sites:raise ValueError('Source PC has no disassembly offset')
        op,location=sites[pc-base]
        if op!=opcode(entry['assembly']):raise ValueError('Disassembly/source opcode mismatch')
        result.setdefault(location,collections.Counter()).update({k:v for k,v in entry['counts'].items() if v is not None})
    return [dict(file=f,line=l,counts=dict(v)) for (f,l),v in sorted(result.items(),key=lambda x:x[1].get('inst_executed',0),reverse=True)]

def analyze_source(source,raw=None,inline_sass=None):
    pcs,duplicates=source_pcs(source)
    totals=collections.Counter();source_sets={};locations={};opcodes={};ambiguous=0
    for entry in pcs.values():
        values={m:v for m,v in entry['counts'].items() if v is not None}
        totals.update(values)
        files=tuple(sorted({f or '<unknown>' for f,_,_ in entry['locations']}))
        source_sets.setdefault(files,collections.Counter()).update(values)
        if len(files)>1:ambiguous+=values.get('inst_executed',0)
        opcodes.setdefault(opcode(entry['assembly']),collections.Counter()).update(values)
        for location in entry['locations']:locations.setdefault(location,collections.Counter()).update(values)
    verified=False
    if raw is not None:
        with raw.open() as f:raw_rows=list(csv.reader(f))
        rows=iter(raw_rows)
        header=next((r for r in rows if r and r[0]=='ID'),None)
        if header is None:raise ValueError('Raw CSV header missing')
        launches=[dict(zip(header,r)) for r in rows if r and r[0].isdigit()]
        if len(launches)!=1:raise ValueError('Expected exactly one raw kernel record')
        checked=0
        for metric,total in totals.items():
            if metric not in launches[0]:continue
            expected=counter(launches[0][metric])
            if expected is not None:
                checked+=1
                if expected!=total:raise ValueError(f'Deduplicated source total disagrees with launch: {metric}')
        if not checked:raise ValueError('No shared launch/source counters to verify')
        verified=True
    def share(values):return 100*values.get('inst_executed',0)/totals['inst_executed']
    def location_rows(metric):
        return [dict(file=f,line=l,source=c,counts=dict(v),instruction_share_percent=share(v))
                for (f,l,c),v in sorted(locations.items(),key=lambda x:x[1].get(metric,0),reverse=True)[:20]]
    result=dict(unique_pcs=len(pcs),duplicate_rows=duplicates,totals=dict(totals),
        raw_totals_verified=verified,ambiguous_file_instructions=ambiguous,
        source_file_sets=[dict(files=list(k),counts=dict(v),instruction_share_percent=share(v))
                          for k,v in sorted(source_sets.items(),key=lambda x:x[1].get('inst_executed',0),reverse=True)],
        opcodes=[dict(opcode=k,counts=dict(v),instruction_share_percent=share(v))
                 for k,v in sorted(opcodes.items(),key=lambda x:x[1].get('inst_executed',0),reverse=True)],
        top_instruction_locations=location_rows('inst_executed'),
        top_sample_locations=location_rows('smsp__pcsamp_sample_count'),
        limitations=['Instruction counts are not elapsed time.',
                     'Source-location memberships overlap; only unique-PC totals and source-file sets are additive.',
                     'Sampling describes the captured workload and occupancy; do not equate it with larger dispatches.'])
    if inline_sass is not None:result['outermost_callsites']=inline_callsites(inline_sass,pcs)
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('source',type=Path);p.add_argument('--raw',type=Path,required=True)
    p.add_argument('--inline-sass',type=Path,help='nvdisasm --print-line-info-inline output; validated before joining')
    p.add_argument('--output',type=Path,required=True);args=p.parse_args()
    inputs=[args.source,args.raw]+([args.inline_sass] if args.inline_sass else [])
    if args.output.resolve() in [p.resolve() for p in inputs]:p.error('output must not overwrite input')
    result=analyze_source(args.source,args.raw,args.inline_sass);save_report(args.output,result)
    print(f'Verified {result["unique_pcs"]:,} unique PCs; removed {result["duplicate_rows"]:,} duplicate rows.')
    for row in result['source_file_sets'][:7]:
        print(f'{row["instruction_share_percent"]:.2f}% instructions: '+', '.join(Path(f).name for f in row['files']))

if __name__=='__main__':main()
