#!/usr/bin/env python3
"""Offline conversion of p71.site exact chunk IDs into an immutable exclusion policy."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile

PUZZLE_START=1<<70
PUZZLE_END=1<<71
SOURCE='https://p71.site/ranges/puzzle71/cleared-download?duration=ALL'

def decimal(value):
    if not isinstance(value,str) or not re.fullmatch(r'[0-9]+',value):
        raise ValueError('expected an exact decimal chunk ID/count')
    return int(value)

def hexadecimal(value):
    if not isinstance(value,str) or not re.fullmatch(r'[0-9a-fA-F]{1,32}',value):
        raise ValueError('masked, abbreviated or invalid hex value')
    return int(value,16)

def convert(meta, ids_text, samples):
    if meta.get('collectionName')!='puzzle71':raise ValueError('wrong puzzle collection')
    start,end,chunk=(hexadecimal(meta[k]) for k in ('startHex','endHex','chunkSizeHex'))
    total=decimal(meta['totalRangesDecimal'])
    if start!=PUZZLE_START or end!=PUZZLE_END or chunk<=0 or total*chunk!=end-start:
        raise ValueError('metadata does not partition the complete Puzzle #71 interval')
    lines=[s.strip() for s in ids_text.splitlines() if s.strip()]
    if not lines or len(lines)>1000000:raise ValueError('empty or excessive export')
    ids=sorted({decimal(s) for s in lines})
    if ids[0]<1 or ids[-1]>total:raise ValueError('chunk ID outside one-based metadata bounds')
    if not samples:raise ValueError('sample boundaries are required to confirm numbering/end convention')
    for sample in samples:
        n=decimal(sample['rangeNumber'])
        if n not in ids:raise ValueError('sample is absent from this export')
        if hexadecimal(sample['startHex'])!=start+(n-1)*chunk or hexadecimal(sample['endHex'])!=start+n*chunk:
            raise ValueError('sample does not confirm one-based IDs and exclusive end boundaries')
    merged=[]
    for n in ids:
        low=start+(n-1)*chunk
        high=low+chunk-1
        if merged and low==merged[-1][1]+1:merged[-1]=(merged[-1][0],high)
        else:merged.append((low,high))
    text=''.join(f'{low:018x} {high:018x}\n' for low,high in merged)
    return text,dict(unique_chunks=len(ids),export_rows=len(lines),merged_intervals=len(merged),
        excluded_keys=len(ids)*chunk,coverage_percent=100*len(ids)/total,
        metadata_cleared_count=decimal(meta['clearedCountDecimal']),
        metadata_count_matches_export=decimal(meta['clearedCountDecimal'])==len(ids))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--meta',type=Path,required=True)
    p.add_argument('--ids',type=Path,required=True)
    p.add_argument('--samples',type=Path,required=True)
    p.add_argument('--output',type=Path,required=True)
    a=p.parse_args()
    raw=a.ids.read_bytes()
    text,stats=convert(json.loads(a.meta.read_text()),raw.decode('utf-8-sig'),json.loads(a.samples.read_text()))
    if a.output.exists():p.error('output exists; snapshots are immutable—choose another directory')
    stats.update(source_url=SOURCE,metadata_url='https://p71.site/ranges/puzzle71/meta',
        retrieved_at_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
        source_sha256=hashlib.sha256(raw).hexdigest(),
        exclusions_sha256=hashlib.sha256(text.encode()).hexdigest(),
        trust='Third-party reported coverage, not proof of exhaustive scanning; incomplete global coverage.',
        source_boundary_convention='One-based IDs; source endHex is exclusive; output endpoints inclusive.')
    a.output.parent.mkdir(parents=True,exist_ok=True)
    temp=Path(tempfile.mkdtemp(prefix='.coverage-import-',dir=a.output.parent))
    try:
        (temp/'excluded.txt').write_text(text)
        (temp/'metadata.json').write_text(json.dumps(stats,indent=2)+'\n')
        shutil.copyfile(a.meta,temp/'source-meta.json')
        shutil.copyfile(a.ids,temp/'source-ids.txt')
        shutil.copyfile(a.samples,temp/'source-samples.json')
        os.rename(temp,a.output)
    finally:
        if temp.exists():shutil.rmtree(temp)
    print(json.dumps(stats,indent=2))

if __name__=='__main__':main()
