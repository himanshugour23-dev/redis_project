import os
import pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

STYLE = {"LRU": "o-", "ApproxLRU-5": "o--", "LFU": "s-", "ApproxLFU-5": "s--", "W-TinyLFU": "D-"}

if os.path.exists("results_full.csv"):
    df = pd.read_csv("results_full.csv")
    traces = list(df.trace.unique())

    # 1. hit ratio vs cache size, per trace
    fig, axes = plt.subplots(2, 3, figsize=(16, 9), sharey=False)
    for ax, tr in zip(axes.flat, traces):
        for pol, g in df[df.trace == tr].groupby("policy"):
            g = g.sort_values("cap_pct")
            ax.plot(g.cap_pct, g.hit_ratio, STYLE.get(pol, "o-"), label=pol)
        ax.set_xscale("log"); ax.set_title(tr)
        ax.set_xlabel("cache size (% of keyspace)"); ax.set_ylabel("hit ratio"); ax.grid(alpha=.3)
    axes.flat[0].legend()
    fig.tight_layout(); fig.savefig("hit_ratio_vs_size.png", dpi=150)

    # 2. hit ratio vs skew at a fixed 5% cache
    z = df[df.trace.str.startswith("zipf") & (df.cap_pct == 5)].copy()
    z["alpha"] = z.trace.str.replace("zipf-", "").astype(float)
    plt.figure(figsize=(8, 5))
    for pol, g in z.groupby("policy"):
        g = g.sort_values("alpha")
        plt.plot(g.alpha, g.hit_ratio, STYLE.get(pol, "o-"), label=pol)
    plt.xlabel("Zipf skew (alpha)"); plt.ylabel("hit ratio"); plt.title("Cache = 5% of keyspace")
    plt.grid(alpha=.3); plt.legend(); plt.tight_layout(); plt.savefig("hit_ratio_vs_skew.png", dpi=150)

    # 3. gain over LRU in percentage points, per trace (5% cache)
    p5 = df[df.cap_pct == 5].pivot(index="trace", columns="policy", values="hit_ratio")
    gain = (p5.sub(p5["LRU"], axis=0) * 100).drop(columns="LRU")
    gain.plot(kind="bar", figsize=(10, 5)); plt.ylabel("hit ratio gain over LRU (points)")
    plt.title("Cache = 5% of keyspace"); plt.grid(alpha=.3, axis="y"); plt.tight_layout()
    plt.savefig("gain_over_lru.png", dpi=150)
    print(gain.round(2))

if os.path.exists("perf.csv"):
    p = pd.read_csv("perf.csv")
    plt.figure(figsize=(8, 5)); plt.bar(p.policy, p.mops)
    plt.ylabel("Mops/s (single thread, zipf 0.99)"); plt.xticks(rotation=20)
    plt.tight_layout(); plt.savefig("throughput.png", dpi=150)

if os.path.exists("sweep.csv"):
    s = pd.read_csv("sweep.csv")
    names = list(s.sweep.unique())
    fig, axes = plt.subplots(1, len(names), figsize=(5 * len(names), 4.5))
    for ax, name in zip(axes, names):
        for tr, g in s[s.sweep == name].groupby("trace"):
            ax.plot(g.value, g.hit_ratio, "o-", label=tr)
        ax.set_xscale("log"); ax.set_title(name, fontsize=9); ax.set_ylabel("hit ratio"); ax.grid(alpha=.3)
    axes[0].legend(); fig.tight_layout(); fig.savefig("sweeps.png", dpi=150)