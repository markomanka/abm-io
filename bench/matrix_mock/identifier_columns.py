# SPDX-License-Identifier: Apache-2.0
"""Identifier columns of the matrix mock's N3 files, recompressed four ways.

Run `matrix_mock` first (not --quick, which deletes its files), then this from
the same directory: it reads `matrix_mock_files/` there and nothing else, and
writes nothing to disk. Needs h5py, hdf5plugin and numpy.

For each identifier column (nodes/uid, segments/uid, segments/nodes) it
reports bytes per row under LZ4 alone, as abm-io wrote it before 0.5; under
HDF5's built-in byte shuffle then LZ4; under a delta down each column then
LZ4; and under both. The delta is not an HDF5 filter: it stands for what a
change to the format would buy. It then times writing and reading one
4 x 10^6-row column, in memory, with and without the shuffle.
See docs/FINDINGS.md, "Identifier columns: a byte shuffle before LZ4".
"""
import glob
import os
import re
import time

import h5py
import hdf5plugin
import numpy as np

DIR = "matrix_mock_files"
COLUMNS = ["nodes/uid", "segments/uid", "segments/nodes"]


def stored(a, chunks, shuffle):
    with h5py.File("in-memory", "w", driver="core", backing_store=False) as m:
        d = m.create_dataset("x", data=a, chunks=chunks,
                             compression=hdf5plugin.LZ4(), shuffle=shuffle)
        return d.id.get_storage_size()


def delta(a):
    """Differences down each column, modulo 2^64; a cumulative sum undoes it."""
    d = a.copy()
    d[1:] = a[1:] - a[:-1]
    return d


def sizes():
    rounds = sorted({int(m.group(1)) for p in glob.glob(f"{DIR}/*_n3z.h5")
                     if (m := re.search(r"_r(\d+)_", p))})
    if not rounds:
        raise SystemExit(f"no N3 files in {DIR}/: run matrix_mock here first")
    picks = [(net, r, kind) for net in ("lattice", "fibres")
             for r in (rounds[0], rounds[-1]) for kind in ("n3z",)]
    picks += [("fibres", rounds[-1], "n3sz")]
    for net, r, kind in picks:
        path = f"{DIR}/{net}_r{r}_{kind}.h5"
        with h5py.File(path, "r") as f:
            group = f["structures/matrix"]
            ids = sum(group[c].id.get_storage_size() for c in COLUMNS)
            order = "spatial" if kind == "n3sz" else "identifier"
            print(f"{net}, round {r}, {order} order: identifier columns "
                  f"{100 * ids / os.path.getsize(path):.0f} % of the file "
                  "as written")
            for c in COLUMNS:
                d = group[c]
                a = d[()]
                n = a.shape[0]
                row = [stored(a, d.chunks, False), stored(a, d.chunks, True),
                       stored(delta(a), d.chunks, False),
                       stored(delta(a), d.chunks, True)]
                print(f"  {c:15s} {n:8d} rows; bytes per row: LZ4 "
                      f"{row[0] / n:.2f}, shuffle+LZ4 {row[1] / n:.2f}, "
                      f"delta+LZ4 {row[2] / n:.2f}, "
                      f"delta+shuffle+LZ4 {row[3] / n:.2f}")


def times():
    rng = np.random.default_rng(1)
    n = 4_000_000
    gaps = (rng.random(n) < 0.05).cumsum().astype(np.uint64)
    cases = {"ascending": np.arange(1, n + 1, dtype=np.uint64) + gaps,
             "shuffled order": rng.permutation(np.arange(1, n + 1,
                                                         dtype=np.uint64))}
    for name, a in cases.items():
        for shuffle in (False, True):
            w, r = [], []
            for _ in range(7):
                with h5py.File("in-memory", "w", driver="core",
                               backing_store=False) as m:
                    t = time.perf_counter()
                    d = m.create_dataset("x", data=a, chunks=(16384,),
                                         compression=hdf5plugin.LZ4(),
                                         shuffle=shuffle)
                    w.append(time.perf_counter() - t)
                    t = time.perf_counter()
                    back = d[()]
                    r.append(time.perf_counter() - t)
                    size = d.id.get_storage_size()
            assert (back == a).all()
            print(f"{name:15s} shuffle {'yes' if shuffle else 'no '}: "
                  f"{size / n:.2f} bytes per row, write "
                  f"{a.nbytes / np.median(w) / 1e9:.2f} GB/s, read "
                  f"{a.nbytes / np.median(r) / 1e9:.2f} GB/s")


if __name__ == "__main__":
    sizes()
    times()
