"""Trains the synthanim stability (value) network on an episode dataset.

The net predicts P(the episode does not recover | state row): every
committed state row from the push onset on, plus the last row before it,
labelled with the episode's `recovered`. Episodes are split into train,
validation and test sets, so no episode is in two. Validation picks the
best epoch; the reported metrics are on the test set. The inputs are state
only (no time since the push); value_features mirrors the C++
synthanim::valueFeatures exactly. The weights go to a text file that
synthanim::ValueNet loads (layout in valuenet.h).

    python -I tools/synthanim/train_value.py DATASET_DIR --out FILE.net
        [--parity FILE.txt]
"""

import argparse
import math
import os
import random
import sys

import numpy as np
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dataset  # noqa: E402

FORMAT = "synthanim-valuenet"
FORMAT_VERSION = 1


def feature_count(dofs, contacts):
    return 2 * dofs + 2 * contacts + 2


def value_features(rows, dofs, contacts, effort):
    """Features of state rows (n x row size), as synthanim::valueFeatures:
    q without the root x, v, contact flags, normal forces, margin (0
    without support), support flag, effort."""
    rows = np.asarray(rows, dtype=np.float32)
    q = rows[:, 2:1 + dofs]
    rest = rows[:, 1 + dofs:1 + 2 * dofs + 2 * contacts]
    margin = rows[:, -1]
    support = np.isfinite(margin)
    return np.concatenate([
        q,
        rest,
        np.where(support, margin, 0.0)[:, None],
        support[:, None],
        np.full((len(rows), 1), effort),
    ], axis=1).astype(np.float32)


def load(root, stride):
    """Per episode: (raw rows, effort, features, label)."""
    episodes = []
    layout = None
    for path in dataset.episode_paths(root):
        ep = dataset.read_episode(path, rollouts=False)
        if layout is None:
            layout = (ep.dofs, ep.contacts)
        elif layout != (ep.dofs, ep.contacts):
            raise ValueError("%s: different model layout" % path)
        rows = np.asarray(ep.states, dtype=np.float32)
        onset = ep.config["push_time"] if ep.config["has_push"] else 0.0
        first = max(int(np.searchsorted(rows[:, 0], onset)) - 1, 0)
        rows = rows[first::stride]
        effort = np.float32(ep.config["effort"])
        label = 0.0 if ep.labels["recovered"] else 1.0
        episodes.append((rows, effort,
                         value_features(rows, ep.dofs, ep.contacts, effort),
                         label, rows[:, 0] - onset))
    if not episodes:
        raise ValueError("%s: no finished episodes" % root)
    return layout, episodes


def stack(episodes):
    x = np.concatenate([e[2] for e in episodes])
    y = np.concatenate([np.full(len(e[2]), e[3], np.float32)
                        for e in episodes])
    since = np.concatenate([e[4] for e in episodes])
    return x, y, since


def auc(p, y):
    """Mann-Whitney AUC, ties counted half."""
    order = np.argsort(p, kind="mergesort")
    ranks = np.empty(len(p))
    sp = p[order]
    i = 0
    while i < len(sp):
        j = i
        while j + 1 < len(sp) and sp[j + 1] == sp[i]:
            j += 1
        ranks[order[i:j + 1]] = 0.5 * (i + j) + 1.0
        i = j + 1
    pos = y > 0.5
    npos, nneg = int(pos.sum()), int((~pos).sum())
    if npos == 0 or nneg == 0:
        return float("nan")
    return (ranks[pos].sum() - npos * (npos + 1) / 2.0) / (npos * nneg)


def report(name, p, y, out=sys.stdout):
    eps = 1e-7
    bce = -np.mean(y * np.log(p + eps) + (1 - y) * np.log(1 - p + eps))
    acc = np.mean((p > 0.5) == (y > 0.5))
    print("%-8s bce %.4f  accuracy %.3f  auc %.3f"
          % (name, bce, acc, auc(p, y)), file=out)


def calibration(p, y, bins=10, out=sys.stdout):
    print("  calibration: predicted range, rows, mean predicted, "
          "observed", file=out)
    for b in range(bins):
        lo, hi = b / bins, (b + 1) / bins
        sel = (p >= lo) & ((p < hi) | (b == bins - 1))
        if sel.any():
            print("    %.1f-%.1f %6d  %.3f  %.3f"
                  % (lo, hi, sel.sum(), p[sel].mean(), y[sel].mean()),
                  file=out)


def make_net(inputs, hidden, activation):
    layers = []
    width = inputs
    for h in hidden:
        layers.append(torch.nn.Linear(width, h))
        layers.append(torch.nn.Tanh() if activation == "tanh"
                      else torch.nn.ReLU())
        width = h
    layers.append(torch.nn.Linear(width, 1))
    return torch.nn.Sequential(*layers)


def train(net, xt, yt, xv, yv, args):
    opt = torch.optim.Adam(net.parameters(), lr=args.lr,
                           weight_decay=args.weight_decay)
    loss_fn = torch.nn.BCEWithLogitsLoss()
    best = (math.inf, None)
    n = len(xt)
    for epoch in range(args.epochs):
        net.train()
        perm = torch.randperm(n)
        for i in range(0, n, args.batch):
            idx = perm[i:i + args.batch]
            opt.zero_grad()
            loss = loss_fn(net(xt[idx]).squeeze(1), yt[idx])
            loss.backward()
            opt.step()
        net.eval()
        with torch.no_grad():
            val = loss_fn(net(xv).squeeze(1), yv).item()
        if val < best[0]:
            best = (val, {k: v.clone() for k, v in
                          net.state_dict().items()})
    net.load_state_dict(best[1])
    return best[0]


def predict(net, x):
    with torch.no_grad():
        return torch.sigmoid(net(torch.from_numpy(x)).squeeze(1)).numpy()


def export(path, net, mean, std, dofs, contacts, activation):
    """Writes the text format of synthanim::ValueNet; floats round-trip."""
    linears = [m for m in net if isinstance(m, torch.nn.Linear)]
    with open(path, "w", newline="\n") as f:
        f.write("%s %d\n" % (FORMAT, FORMAT_VERSION))
        f.write("dofs %d contacts %d inputs %d\n"
                % (dofs, contacts, len(mean)))
        f.write("mean %s\n" % " ".join(repr(float(v)) for v in mean))
        f.write("std %s\n" % " ".join(repr(float(v)) for v in std))
        f.write("layers %d\n" % len(linears))
        for i, layer in enumerate(linears):
            w = layer.weight.detach().numpy()
            b = layer.bias.detach().numpy()
            act = "sigmoid" if i == len(linears) - 1 else activation
            f.write("%d %d %s\n" % (w.shape[1], w.shape[0], act))
            for r in w:
                f.write(" ".join("%.9g" % v for v in r) + "\n")
            f.write(" ".join("%.9g" % v for v in b) + "\n")


def read_net(path):
    """Parses an exported file into numpy float64, as ValueNet does."""
    tokens = open(path).read().split()
    pos = 0

    def take(n=1):
        nonlocal pos
        pos += n
        return tokens[pos - n:pos]

    assert take(2) == [FORMAT, str(FORMAT_VERSION)]
    _, dofs, _, contacts, _, inputs = take(6)
    dofs, contacts, inputs = int(dofs), int(contacts), int(inputs)
    take()
    mean = np.array(take(inputs), dtype=np.float64)
    take()
    std = np.array(take(inputs), dtype=np.float64)
    take()
    layers = []
    for _ in range(int(take()[0])):
        n_in, n_out, act = take(3)
        n_in, n_out = int(n_in), int(n_out)
        w = np.array(take(n_in * n_out), dtype=np.float64)
        b = np.array(take(n_out), dtype=np.float64)
        layers.append((w.reshape(n_out, n_in), b, act))
    return dofs, contacts, mean, std, layers


def forward64(net64, features):
    _, _, mean, std, layers = net64
    x = (features.astype(np.float64) - mean) / std
    for w, b, act in layers:
        x = x @ w.T + b
        if act == "tanh":
            x = np.tanh(x)
        elif act == "relu":
            x = np.maximum(x, 0.0)
        elif act == "sigmoid":
            x = 1.0 / (1.0 + np.exp(-x))
    return x[:, 0]


def write_parity(path, net_path, episodes, count, seed):
    """N raw rows with their effort and the float64 output of the
    exported file, for the C++ parity test."""
    net64 = read_net(net_path)
    dofs, contacts = net64[0], net64[1]
    rng = np.random.default_rng(seed)
    picks = []
    for _ in range(count):
        rows, effort = episodes[rng.integers(len(episodes))][:2]
        picks.append((rows[rng.integers(len(rows))], effort))
    raw = np.stack([r for r, _ in picks])
    feats = np.concatenate([value_features(r[None], dofs, contacts, e)
                            for r, e in picks])
    expected = forward64(net64, feats)
    with open(path, "w", newline="\n") as f:
        f.write("%d %d %d\n" % (dofs, contacts, count))
        for (row, effort), value in zip(picks, expected):
            margin = "nan" if not np.isfinite(row[-1]) else \
                "%.9g" % row[-1]
            f.write("%.9g %s %s %.17g\n" % (
                effort, " ".join("%.9g" % v for v in row[:-1]), margin,
                value))
    return raw, feats, expected


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("root", help="dataset directory (batch.py --out)")
    parser.add_argument("--out", required=True, help="weights file")
    parser.add_argument("--parity", help="write a C++ parity fixture")
    parser.add_argument("--parity-count", type=int, default=64)
    parser.add_argument("--stride", type=int, default=1,
                        help="keep every K-th 10 ms state row")
    parser.add_argument("--val", type=float, default=0.25,
                        help="fraction of episodes for epoch selection")
    parser.add_argument("--test", type=float, default=0.15,
                        help="fraction of episodes for the final metrics")
    parser.add_argument("--hidden", default="64,64")
    parser.add_argument("--activation", choices=("tanh", "relu"),
                        default="tanh")
    parser.add_argument("--epochs", type=int, default=200)
    parser.add_argument("--batch", type=int, default=256)
    parser.add_argument("--lr", type=float, default=1e-3)
    parser.add_argument("--weight-decay", type=float, default=1e-4)
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()

    random.seed(args.seed)
    np.random.seed(args.seed)
    torch.manual_seed(args.seed)
    (dofs, contacts), episodes = load(args.root, args.stride)
    order = list(range(len(episodes)))
    random.Random(args.seed).shuffle(order)
    ntest = max(1, int(round(args.test * len(episodes))))
    nval = max(1, int(round(args.val * len(episodes))))
    if ntest + nval >= len(episodes):
        parser.error("%d episodes leave none for training"
                     % len(episodes))
    tst = [episodes[i] for i in order[:ntest]]
    val = [episodes[i] for i in order[ntest:ntest + nval]]
    trn = [episodes[i] for i in order[ntest + nval:]]
    xt, yt, _ = stack(trn)
    xv, yv, _ = stack(val)
    xs, ys, since = stack(tst)
    print("episodes train %d val %d test %d (not recovered %d / %d / %d); "
          "rows train %d val %d test %d; features %d"
          % (len(trn), len(val), len(tst), int(sum(e[3] for e in trn)),
             int(sum(e[3] for e in val)), int(sum(e[3] for e in tst)),
             len(xt), len(xv), len(xs), xt.shape[1]))

    mean = xt.astype(np.float64).mean(axis=0)
    std = xt.astype(np.float64).std(axis=0)
    std[std < 1e-6] = 1.0
    norm = (lambda x: torch.from_numpy(
        ((x - mean) / std).astype(np.float32)))
    tt, tv = torch.from_numpy(yt), torch.from_numpy(yv)

    hidden = [int(h) for h in args.hidden.split(",") if h]
    net = make_net(xt.shape[1], hidden, args.activation)
    train(net, norm(xt), tt, norm(xv), tv, args)

    margin_cols = [xt.shape[1] - 3, xt.shape[1] - 2]
    base = make_net(2, [], args.activation)
    train(base, norm(xt)[:, margin_cols], tt, norm(xv)[:, margin_cols], tv,
          args)

    print("validation (rows, used for epoch selection):")
    report("mlp", predict(net, norm(xv).numpy()), yv)
    report("margin", predict(base, norm(xv).numpy()[:, margin_cols]), yv)
    pn = predict(net, norm(xs).numpy())
    pb = predict(base, norm(xs).numpy()[:, margin_cols])
    print("test (rows):")
    report("mlp", pn, ys)
    report("margin", pb, ys)
    early = since <= 0.5
    print("test (rows up to 0.5 s after the onset):")
    report("mlp", pn[early], ys[early])
    report("margin", pb[early], ys[early])
    print("mlp")
    calibration(pn, ys)
    print("margin")
    calibration(pb, ys)

    export(args.out, net, mean, std, dofs, contacts, args.activation)
    print("wrote %s" % args.out)
    net64 = read_net(args.out)
    diff = np.abs(forward64(net64, xs) - pn).max()
    print("export check: max |float64 file - torch| %.2e" % diff)
    if args.parity:
        write_parity(args.parity, args.out, val, args.parity_count,
                     args.seed)
        print("wrote %s" % args.parity)


if __name__ == "__main__":
    main()
