#!/usr/bin/env python3
import re
import sys
import csv
import os
from collections import defaultdict

# Simple parser for stress_threaded output. Produces CSV(s) and a combined CSV.
# If matplotlib is available, also tries to plot throughput comparisons.

def parse_file(path, variant_name):
    runs = []
    with open(path, 'r', encoding='utf-8') as f:
        data = f.read()

    # split by blocks that start with Stress threaded
    blocks = re.split(r"\n(?=Stress threaded:)", data)
    for b in blocks:
        if not b.strip():
            continue
        m = re.search(r"Stress threaded: threads=(\d+) per_thread=(\d+)", b)
        if not m:
            continue
        threads = int(m.group(1))
        per_thread = int(m.group(2))
        # find Inserts
        mi = re.search(r"Inserts:\s*total=(\d+) time=([\-\d\.]+) ms ops/sec=([\deE\+\-\.]+)", b)
        mq = re.search(r"Queries:\s*total=(\d+) time=([\-\d\.]+) ms ops/sec=([\deE\+\-\.]+)", b)
        if not mi or not mq:
            continue
        insert_total = int(mi.group(1))
        insert_time = float(mi.group(2))
        insert_ops = float(mi.group(3))
        query_total = int(mq.group(1))
        query_time = float(mq.group(2))
        query_ops = float(mq.group(3))

        # For sharded variant, sum shard Current size blocks
        total_size = None
        shard_sizes = []
        shard_blocks = re.findall(r"--- shard\[(\d+)\] ---(.*?)========== Statistics ==========(.*?)\n================================", b, re.S)
        if shard_blocks:
            for idx, mid, stats in shard_blocks:
                msize = re.search(r"Current size:\s*(\d+)", stats)
                if msize:
                    shard_sizes.append(int(msize.group(1)))
            if shard_sizes:
                total_size = sum(shard_sizes)
        else:
            # try global current size
            mg = re.search(r"Current size:\s*(\d+)", b)
            if mg:
                total_size = int(mg.group(1))

        runs.append({
            'variant': variant_name,
            'threads': threads,
            'per_thread': per_thread,
            'insert_total': insert_total,
            'insert_time_ms': insert_time,
            'insert_ops_sec': insert_ops,
            'query_total': query_total,
            'query_time_ms': query_time,
            'query_ops_sec': query_ops,
            'total_size': total_size
        })
    return runs


def write_csv(rows, outpath):
    if not rows:
        print('No rows to write for', outpath)
        return
    keys = ['variant','threads','per_thread','insert_total','insert_time_ms','insert_ops_sec','query_total','query_time_ms','query_ops_sec','total_size']
    with open(outpath, 'w', newline='', encoding='utf-8') as csvf:
        w = csv.DictWriter(csvf, fieldnames=keys)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    print('Wrote', outpath)


def try_plot(rows, outpng):
    try:
        import matplotlib.pyplot as plt
    except Exception as e:
        print('matplotlib not available, skipping plot:', e)
        return
    # Group by variant
    grouped = defaultdict(list)
    for r in rows:
        grouped[r['variant']].append(r)
    plt.figure()
    for variant, items in grouped.items():
        items_sorted = sorted(items, key=lambda x: x['threads'])
        threads = [i['threads'] for i in items_sorted]
        ops = [i['insert_ops_sec'] for i in items_sorted]
        plt.plot(threads, ops, marker='o', label=variant)
    plt.xlabel('threads')
    plt.ylabel('insert ops/sec')
    plt.title('Insert throughput by threads')
    plt.legend()
    plt.grid(True)
    plt.savefig(outpng)
    print('Saved plot to', outpng)


if __name__ == '__main__':
    if len(sys.argv) < 3:
        print('Usage: parse_and_plot.py <outdir> <files...>')
        print('Each file should be stress_threaded output. The filename (without ext) is used as variant.')
        sys.exit(1)
    outdir = sys.argv[1]
    files = sys.argv[2:]
    os.makedirs(outdir, exist_ok=True)
    all_rows = []
    for f in files:
        variant = os.path.splitext(os.path.basename(f))[0]
        rows = parse_file(f, variant)
        if not rows:
            print('No runs found in', f)
        all_rows.extend(rows)
        write_csv(rows, os.path.join(outdir, variant + '.csv'))
    # combined
    write_csv(all_rows, os.path.join(outdir, 'combined.csv'))
    try_plot(all_rows, os.path.join(outdir, 'throughput.png'))
    print('Done')
