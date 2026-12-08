import glob, json, os
import numpy as np, pandas as pd
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from scipy.optimize import curve_fit

R = "runs/"
OUT = "fig/"
import os; os.makedirs(OUT, exist_ok=True)
res = {}

plt.rcParams.update({"font.family": "sans-serif", "font.size": 7, "axes.linewidth": 0.6,
                     "xtick.major.width": 0.6, "ytick.major.width": 0.6, "axes.spines.top": False,
                     "axes.spines.right": False, "legend.frameon": False})
CA, CB, CE = "#2a6fdb", "#e0662b", "#444444"

# Experimental means read off Fig. 2 of Perna et al. (2012) (approximate)
expA = np.array([(0,0),(1,5),(3,60),(6,165),(9,225),(12,265),(15,320),(20,400),(25,465),(29,492),(34,485),(40,440),(45,400),(50,370),(55,345),(59,333)])
expB = np.array([(0,0),(5,3),(7,10),(10,40),(13,80),(15,120),(17,180),(20,235),(23,270),(26,285),(29,293),(32,283),(36,275),(40,250),(45,225),(50,195),(55,180),(59,170)])

def load_occ(cfg):
    fs = [f for f in sorted(glob.glob(R + f"{cfg}_s*_occ.csv")) if os.path.exists(f.replace("_occ.csv","_pher.f32"))]
    return [pd.read_csv(f) for f in fs]

occ = {c: load_occ(c) for c in "ABCD"}
for c in "ABCD":
    d = occ[c]
    if not d: continue
    arena = np.array([x.in_arena.values[:3600] for x in d]); border = np.array([x.near_border.values[:3600] for x in d])
    res[f"{c}_n"] = len(d)
    for tm in [1, 5, 10, 30, 59]:
        res[f"{c}_arena_{tm}min"] = [float(arena[:, tm*60].mean()), float(arena[:, tm*60].std())]
        res[f"{c}_border_{tm}min"] = [float(border[:, tm*60].mean()), float(border[:, tm*60].std())]
    # entered by 60 s vs analytic expectation (no returns): 1000(1-(1-1e-3)^600)
    entered = np.array([x.in_arena.values[60] + x.returned.values[60] for x in d])
    res[f"{c}_entered60s"] = [float(entered.mean()), float(entered.std())]
    # mass balance
    rel = [abs(x.pher_total.values[-1] - x.deposited_total.values[-1]) / x.deposited_total.values[-1] for x in d]
    res[f"{c}_massbalance_maxrel"] = float(max(rel))
    res[f"{c}_returned_60min"] = float(np.mean([x.returned.values[-1] for x in d]))
res["entered60s_expected"] = 1000 * (1 - (1 - 1e-3) ** 600)

# evaporation check (config C): reconstruct deposition per second and decay analytically
evap_err = []
for x in occ["C"]:
    dep = np.diff(x.deposited_total.values, prepend=0.0)
    lam = np.log(2) / 1800.0
    P = np.zeros(len(dep))
    for i in range(1, len(dep)):
        P[i] = P[i-1] * np.exp(-lam) + dep[i] * np.exp(-lam * 0.5)
    evap_err.append(float(np.max(np.abs(P[600:] - x.pher_total.values[600:]) / x.pher_total.values[600:])))
res["C_evap_model_maxrel"] = max(evap_err) if evap_err else None

# ---------- Figure: occupancy ----------
figC, axsAll = plt.subplots(1, 4, figsize=(7.0, 1.62))
axs = axsAll[2:]
t = np.arange(3600) / 60
for ax, key, exp, ttl in [(axs[0], "in_arena", expA, "Ants in the arena"), (axs[1], "near_border", expB, "Ants near the border")]:
    for c, col, lab in [("A", CA, "Eq. 3, contacts off"), ("B", CB, "Eq. 3, contacts on"), ("D", "#3b9c5a", "Variant, contacts off")]:
        m = np.array([x[key].values[:3600] for x in occ[c]])
        ax.plot(t, m.mean(0), color=col, lw=1.1, label=lab)
        ax.fill_between(t, m.mean(0) - m.std(0), m.mean(0) + m.std(0), color=col, alpha=0.18, lw=0)
    ax.plot(exp[:, 0], exp[:, 1], color=CE, lw=1.1, ls="--", label="Experiment")
    ax.set_xlim(0, 60); ax.set_ylim(0, 1000); ax.set_xlabel("Time (min)"); ax.set_ylabel("Number of ants"); ax.set_title(ttl, fontsize=7)
axs[1].legend(loc="center right", bbox_to_anchor=(1.03, 0.56), fontsize=5.3, handlelength=1.5, labelspacing=0.3)

# ---------- Figure: trail images ----------
seed = 1
wins = [0, 10, 25, 55]
fig, axs = plt.subplots(2, 4, figsize=(5.6, 2.95))
for r, c in enumerate("AB"):
    for k, w in enumerate(wins):
        im = np.fromfile(R + f"{c}_s{seed}_img{w}.u16", dtype=np.uint16).reshape(500, 500).astype(float)
        yy, xx = np.mgrid[0:500, 0:500] - 249.5
        img = np.log1p(im)
        img[np.hypot(xx, yy) > 250] = np.nan
        ax = axs[r, k]
        ax.imshow(img, cmap="gray_r", vmin=0, vmax=np.nanpercentile(img, 99.7), interpolation="bilinear")
        ax.add_patch(plt.Circle((249.5, 249.5), 250, fill=False, lw=0.5, color="k"))
        ax.set_xticks([]); ax.set_yticks([]); [s.set_visible(False) for s in ax.spines.values()]
        if r == 0: ax.set_title(f"{w}–{w+5} min", fontsize=7.5)
        if k == 0: ax.set_ylabel("Contacts off" if c == "A" else "Contacts on", fontsize=7.5)
plt.tight_layout(pad=0.2, h_pad=0.2, w_pad=0.2)
plt.savefig(OUT + "trails.pdf"); plt.savefig(OUT + "trails.png", dpi=200)

# ---------- trail concentration metric ----------
def concentration(im, frac=0.02):
    v = np.sort(im.ravel())[::-1]; n = int(frac * (np.pi * 250 ** 2))
    return v[:n].sum() / v.sum()
for c in "ABCD":
    for w in [10, 25, 55]:
        vals = [concentration(np.fromfile(f, dtype=np.uint16).astype(float)) for f in sorted(glob.glob(R + f"{c}_s*_img{w}.u16"))]
        if vals: res[f"{c}_conc2pct_{w}"] = [float(np.mean(vals)), float(np.std(vals))]

# ---------- turning response ----------
def load_turns(cfg):
    arr = [np.fromfile(f, dtype=np.float32).reshape(-1, 5) for f in sorted(glob.glob(R + f"{cfg}_s*_turns.bin")) if os.path.exists(f.replace("_turns.bin","_pher.f32"))]
    return np.concatenate(arr)
def f_turn(X, A0, T0):
    L, Rr = X
    return A0 * (L - Rr) / (L + Rr + T0)
axs = axsAll[:2]
for c, col, lab in [("A", CA, "Eq. 3"), ("D", "#3b9c5a", "Variant")]:
    T = load_turns(c)
    T = T[T[:, 4] > 150]  # exclude 2.5 cm border band
    alpha, L, Rr = T[:, 1], T[:, 2], T[:, 3]
    p, _ = curve_fit(f_turn, (L, Rr), alpha, p0=(30, 10), maxfev=20000)
    res[f"{c}_fit_A0_T0"] = [float(p[0]), float(p[1])]
    res[f"{c}_n_turn_events"] = int(len(alpha))
    res[f"{c}_alpha_sd"] = float(alpha.std())
    S = L + Rr
    for lo, hi in [(0, 50), (50, 500), (500, 1e9)]:
        m = (S >= lo) & (S < hi)
        res[f"{c}_alpha_sd_LR_{lo}_{int(min(hi,1e6))}"] = float(alpha[m].std())
        res[f"{c}_frac_LR_{lo}_{int(min(hi,1e6))}"] = float(m.mean())
    # binned mean turning angle vs Weber ratio, for L+R >= 50
    m = S >= 50
    ratio = (L[m] - Rr[m]) / S[m]
    bins = np.linspace(-1, 1, 11); idx = np.digitize(ratio, bins) - 1
    mu = [alpha[m][idx == i].mean() for i in range(10)]
    se = [alpha[m][idx == i].std() / np.sqrt((idx == i).sum()) for i in range(10)]
    ctr = 0.5 * (bins[1:] + bins[:-1])
    axs[0].errorbar(ctr, mu, yerr=se, color=col, marker="o", ms=2.5, lw=0.9, label=lab, capsize=0)
    # SD of alpha by L+R
    edges = np.logspace(0, 4, 17); sds = []; cs = []
    for i in range(16):
        mm = (S >= edges[i]) & (S < edges[i + 1])
        if mm.sum() > 200: sds.append(alpha[mm].std()); cs.append(np.sqrt(edges[i] * edges[i + 1]))
    axs[1].plot(cs, sds, color=col, marker="o", ms=2.5, lw=0.9, label=lab)
xs = np.linspace(-1, 1, 50)
axs[0].plot(xs, 30.8 * xs, color=CE, ls="--", lw=0.9, label=r"Model gain $A$")
axs[0].set_xlabel(r"$(L-R)/(L+R)$"); axs[0].set_ylabel(r"Mean $\alpha$ (deg)"); axs[0].legend(loc="lower right", fontsize=5.3, handlelength=1.5)
axs[1].axhline(35, color=CE, ls="--", lw=0.9, label="Experiment")
axs[1].set_xscale("log"); axs[1].set_xlabel(r"Measured $L+R$ (units)"); axs[1].set_ylabel(r"SD of $\alpha$ (deg)"); axs[1].legend(loc="center right", bbox_to_anchor=(1.03, 0.66), fontsize=5.3, handlelength=1.5, labelspacing=0.3)
axsAll[0].set_title("Turning response", fontsize=7); axsAll[1].set_title("Spread of turning angles", fontsize=7)
for ax, l in zip(axsAll, "ABCD"):
    ax.text(-0.3, 1.04, l, transform=ax.transAxes, fontsize=9, fontweight="bold")
figC.tight_layout(pad=0.3, w_pad=1.2)
figC.savefig(OUT + "verification.pdf"); figC.savefig(OUT + "verification.png", dpi=200)

# model-side sensing statistics
for c in "ABD":
    ss = [pd.read_csv(f) for f in sorted(glob.glob(R + f"{c}_s*_sense.csv")) if os.path.exists(f.replace("_sense.csv","_pher.f32"))]
    for mnt in [1, 10, 30, 59]:
        r = [s[s.minute == mnt].iloc[0] for s in ss]
        res[f"{c}_model_LRlt50_min{mnt}"] = float(np.mean([x.LR_below_50 / x.turn_events for x in r]))
        res[f"{c}_model_medianLR_min{mnt}"] = float(np.mean([x.median_LR for x in r]))
json.dump(res, open(OUT + "results.json", "w"), indent=1)
print(json.dumps(res, indent=1))
