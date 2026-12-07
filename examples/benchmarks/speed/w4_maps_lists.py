def main():
    counts = {}
    vals = []
    for i in range(30000):
        k = f"k_{i % 250}"
        counts[k] = counts.get(k, 0) + (i % 7) + 1
        vals.append((i * 37) % 997)
    svals = sorted(vals)
    mkeys = sorted(counts.keys())
    top_sum = sum(svals[-1 - j] for j in range(10))
    print(f"{len(counts)} {len(vals)} {top_sum} {counts[mkeys[0]]}")

if __name__ == "__main__":
    main()
