# frame stats per gesture from tl: p / s / v / u lines (real iOS userland: no tl: g)
import sys, collections
P, S, V, U, A = [], [], [], [], []
for raw in open(sys.argv[1], 'rb'):
    t = raw.decode('utf-8', 'replace'); i = t.find('tl: ')
    if i < 0: continue
    w = t[i:].split()
    try:
        if w[1] == 'p' and len(w) >= 8: P.append((int(w[7]), int(w[2])))
        elif w[1] == 's' and len(w) >= 5: S.append(int(w[4]))
        elif w[1] == 'v' and len(w) >= 9: V.append((int(w[2]), int(w[4]), int(w[6]), int(w[8])))
        elif w[1] == 'u': U.append((int(w[3]), [int(x.split(':')[1]) for x in w[4:]]))
        elif w[1] == 'a' and len(w) >= 5: A.append((int(w[2]), int(w[3]), int(w[4])))
    except Exception: pass
P.sort(); S = sorted(set(S)); V = sorted(set(V), key=lambda v: v[3]); U.sort()
# gestures: from a DOWN (1) to the UP (3) + 300 ms
G = []; start = None
for t, ty in P:
    if ty == 1 and start is None: start = t
    if ty == 3 and start is not None: G.append((start, t + 300000)); start = None
print(f'{len(P)} samples, {len(S)} swaps, {len(V)} frames on panel, {len(G)} gestures, {len(A)} commits')
intervals = {}
for g0, g1 in G:
    panel = [v for v in V if g0 <= v[3] <= g1]
    # Gesture tails can overlap. Each frame has a unique predecessor in sorted V.
    current = {b: b[3] - a[3] for a, b in zip(panel, panel[1:])}
    intervals.update(current)
    iv = current.values()
    cp = [v[3] - v[2] for v in panel]
    ld = [l for t, l in U if g0 <= t <= g1 + 500000]
    avg = [sum(c) // len(c) for c in zip(*ld)] if ld else []
    dur = (g1 - g0) / 1e6
    fps = len(panel) / dur if dur else 0
    over = sum(1 for x in iv if x > 18000)
    print(f'{g0/1e6:9.3f}s {dur:5.2f}s frames {len(panel):3d} ({fps:4.1f}/s) over16.7 {over:3d}/{len(iv)} '
          f'max {max(iv)/1000 if iv else 0:6.1f}ms copy avg {sum(cp)/len(cp)/1000 if cp else 0:4.1f}ms  cpu {avg}')
if intervals:
    allint = sorted(intervals.values()); n = len(allint)
    print(f'all gestures: {n} intervals, median {allint[n//2]/1000:.1f} ms, p90 {allint[n*9//10]/1000:.1f} ms, '
          f'over18ms {sum(1 for x in allint if x > 18000)*100//n}%, over34ms {sum(1 for x in allint if x > 34500)*100//n}%')
# commit lines: main woke -> commit began -> end
if A:
    d1 = sorted(b - a for a, b, c in A); d2 = sorted(c - b for a, b, c in A)
    print(f'tl: a  woke->commit median {d1[len(d1)//2]/1000:.1f} ms p90 {d1[len(d1)*9//10]/1000:.1f}; commit median {d2[len(d2)//2]/1000:.1f} p90 {d2[len(d2)*9//10]/1000:.1f} ms')
