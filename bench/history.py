"""Isolate Relay's SQLite query from rendering and event-loop costs."""
import json
from pathlib import Path
import random
import re
import sqlite3
import statistics
import time

from measure import ROOT, cpu


def benchmark():
    source = (ROOT / "apps/relay/storage.rj").read_text()
    recent, filtered = re.findall(r'prepare\("(SELECT body FROM [^"]+)"\)', source)
    queries = dict(original=(filtered, (0, "")), empty_filter=(recent, (0,)))
    con = sqlite3.connect(":memory:")
    try:
        for query in re.findall(r'execute\("(CREATE [^"]+)"\)', source):
            con.execute(query)
        records = [(i % 3, f"{i:06} " + "x" * 121) for i in range(12000)]
        con.executemany("INSERT INTO relay(room,body) VALUES(?,?)", records)
        messages = [(text,) for room, text in reversed(records) if room == 0]
        for sql, args in queries.values():
            assert con.execute(sql, args).fetchall() == messages[:80]
        assert con.execute(filtered, (0, messages[511][0])).fetchall() == [messages[511]]
        assert not con.execute(filtered, (0, messages[512][0])).fetchall()
        samples = {key: [] for key in queries}
        order = list(queries)
        rng = random.Random(675)
        for _ in range(15):
            rng.shuffle(order)
            for key in order:
                sql, args = queries[key]
                start = time.perf_counter_ns()
                for _ in range(200):
                    con.execute(sql, args).fetchall()
                samples[key].append((time.perf_counter_ns() - start) / 200000)
        return dict(cpu=cpu(), sqlite=sqlite3.sqlite_version, samples_us=samples,
                    median_us={k: statistics.median(v) for k, v in samples.items()})
    finally:
        con.close()


if __name__ == "__main__":
    print(json.dumps(benchmark(), indent=2))
