#!/usr/bin/env python3
"""Builds the word list and bigram model of the decoder (format: src/stt_lm.h).

    build_lm.py sentences.tsv.bz2 stories.txt,... blocked.txt,... exclude.txt out.bin

blocked: words that must not be preferred. exclude: sentences to leave out, because they are
used to test the decoder. tools/build_lm.sh fetches the sources and runs this.
"""
import argparse, bz2, collections, math, re, struct, sys

p = argparse.ArgumentParser()
for a in ("sentences", "stories", "blocked", "exclude", "out"):
    p.add_argument(a)
p.add_argument("--weight", type=int, default=2, help="of the stories")
p.add_argument("--words", type=int, default=10000)
p.add_argument("--bigrams", type=int, default=50000)
args = p.parse_args()

WORD = re.compile(r"[a-z]+(?:'[a-z]+)*'?$")
# The corpus uses these two names in a quarter of its sentences
NAMES = {"tom", "mary", "tom's", "mary's"}


def words(line, lower=True):
    line = (line.lower() if lower else line).replace("\u2019", "'").replace("-", " ")
    return [w for w in (t.strip(".,!?;:\"()'") for t in line.split()) if w]


blocked = {l.strip().lower() for path in args.blocked.split(",") for l in open(path)}
blocked |= {b + "s" for b in blocked}
exclude = {" ".join(words(l)) for l in open(args.exclude)}

sentences = []
capital = collections.Counter()  # inside a sentence
inside = collections.Counter()
seen = set()

def corpus():
    with bz2.open(args.sentences, "rt", encoding="utf-8") as f:
        for line in f:
            yield line.rstrip("\n").split("\t")[2], 1
    for path in args.stories.split(","):
        # Cut into sentences, and spoken parts out of the sentences around them
        for line in open(path, encoding="utf-8"):
            for part in re.split(r'[.!?]+["\u201d]?\s|["\u201c\u201d]', line.replace("<|endoftext|>", "")):
                yield part, args.weight


for line, weight in corpus():
    cased = words(line, False)
    w = [t.lower() for t in cased]
    text = " ".join(w)
    if not w or len(w) > 20 or text in seen or text in exclude:
        continue
    seen.add(text)
    for t in cased[1:]:
        inside[t.lower()] += 1
        capital[t.lower()] += t[0].isupper()
    sentences.append((weight, [sys.intern(t) if WORD.match(t) and t not in NAMES else None for t in w]))
del seen

count = collections.Counter()
for weight, s in sentences:
    for t in s:
        if t:
            count[t] += weight
for name in NAMES:
    count.pop(name, None)
# The corpus has many names of people and places. Prefer ordinary words: a name needs ten
# times the count. "i" and words such as "christmas" are frequent enough anyway.
for w in count:
    if capital[w] > 0.8 * inside[w] and not w.startswith("i'"):
        count[w] /= 10
vocab = [w for w, c in count.most_common() if w not in blocked and len(w) <= 24][: args.words]
vocab = sorted(set(vocab) | NAMES)
known = set(vocab)

# Character trie in breadth-first order. Siblings are sorted by code, so ' comes last.
root = {}
for w in vocab:
    node = root
    for c in w:
        node = node.setdefault(c, {})
    node["$"] = True
nodes, ids, queue = [], {}, collections.deque([("", root)])
order = []
while queue:
    prefix, node = queue.popleft()
    children = sorted((c for c in node if c != "$"), key=lambda c: (c == "'", c))
    order.append((prefix, node, children))
    for c in children:
        queue.append((prefix + c, node[c]))
first = 1  # node 0 is the root
packed = bytearray()
ranks = []
node_prefix = [o[0] for o in order]
is_last = [True] + [False] * (len(order) - 1)
for prefix, node, children in order:
    if children:
        is_last[first + len(children) - 1] = True
    nodes.append(first if children else 0)
    first += len(children)
for i, (prefix, node, children) in enumerate(order):
    if i % 16 == 0:
        ranks.append(len(ids))
    code = 0 if not prefix else 27 if prefix[-1] == "'" else ord(prefix[-1]) - 96
    word = "$" in node
    if word:
        ids[prefix] = len(ids)
    v = code | is_last[i] << 5 | word << 6 | nodes[i] << 7
    assert nodes[i] < 1 << 17
    packed += struct.pack("<I", v)[:3]

# Interpolated Kneser-Ney bigrams. "<s>" as history and "</s>" as successor share id N.
N = len(ids)
bigram = collections.Counter()
for weight, s in sentences:
    h = N
    for t in s + [""]:
        w = N if t == "" else ids.get(t, -1) if t else -1
        if h >= 0 and w >= 0:
            bigram[h, w] += weight
        h = w
total_h, types_h, types_w = collections.Counter(), collections.Counter(), collections.Counter()
for (h, w), c in bigram.items():
    total_h[h] += c
    types_h[h] += 1
    types_w[w] += 1
D = 0.75
all_types = sum(types_w.values())
uni = [(types_w[w] + 0.5) / (all_types + 0.5 * (N + 1)) for w in range(N + 1)]
backoff = [D * types_h[h] / total_h[h] if total_h[h] else 1.0 for h in range(N + 1)]


def prob(h, w):
    return max(bigram[h, w] - D, 0) / total_h[h] + backoff[h] * uni[w]


# Keep the bigrams whose loss would change the model most
gain = {b: c * math.log(prob(*b) / (backoff[b[0]] * uni[b[1]])) for b, c in bigram.items() if c > 1}
keep = sorted(sorted(gain, key=gain.get, reverse=True)[: args.bigrams])
kept = collections.defaultdict(list)
for h, w in keep:
    kept[h].append(w)
q = lambda x: min(255, max(0, round(-math.log(x) * 16)))
starts, targets, probs = [0], bytearray(), bytearray()
bow = []
for h in range(N + 1):
    seen_p = sum(prob(h, w) for w in kept[h])
    seen_u = sum(uni[w] for w in kept[h])
    bow.append(q(min(1.0, (1 - seen_p) / (1 - seen_u))) if total_h[h] else 0)
    for w in kept[h]:
        targets += struct.pack("<H", w)
        probs.append(q(prob(h, w)))
    starts.append(starts[-1] + len(kept[h]))
assert starts[-1] < 65536 and N < 65535

best = [255] * len(order)
word_at = {pfx: i for i, pfx in enumerate(node_prefix)}
for w, i in ids.items():
    for k in range(len(w) + 1):
        j = word_at[w[:k]]
        best[j] = min(best[j], q(uni[i]))

blob = bytearray(48)
offsets = []
def add(data):
    while len(blob) % 4:
        blob.append(0)
    offsets.append(len(blob))
    blob.extend(data)
add(packed)
add(struct.pack(f"<{len(ranks)}H", *ranks))
add(bytes(best))
add(bytes(q(u) for u in uni))
add(bytes(bow))
add(struct.pack(f"<{len(starts)}H", *starts))
add(targets)
add(probs)
struct.pack_into("<4sIII8I", blob, 0, b"SLM1", len(order), N, starts[-1], *offsets)
open(args.out, "wb").write(blob)
print(f"{len(sentences)} sentences, {N} words, {len(order)} trie nodes, {starts[-1]} bigrams, {len(blob)} bytes")
