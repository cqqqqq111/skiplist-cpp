Sharded SkipList
=================

This project includes a simple `ShardedSkipList<K,V>` wrapper that partitions keys across multiple independent `SkipList` instances (shards) to reduce write contention.

Key points
- Default shard count used in stress tests: 16
- No global ordered iteration is provided in the initial implementation.
- Use the `--sharded` flag in `tests/stress_threaded` to run the sharded version.

How to run the parser and plotter

```bash
# Save output of runs into text files
./bin/stress_threaded 16 20000 > out_single.txt
./bin/stress_threaded 16 20000 --sharded > out_sharded.txt

# Parse and produce CSV + PNG (matplotlib required for PNG)
python3 tools/parse_and_plot.py results out_single.txt out_sharded.txt
```

Next steps
- Add unit tests specifically for `ShardedSkipList`.
- Allow configuring shard count via CLI or env var and run parameter sweep.
- Implement merge iterator if global ordered traversal is necessary.
