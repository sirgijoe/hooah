def main():
    char_sum = 0
    hits = 0
    for i in range(25000):
        tag = str(i).rjust(5, "0")
        raw = f"  svc-{i % 7}|LEVEL-{i % 4}|ms={i % 500}|tag=item_{tag}  "
        cleaned = raw.strip().lower().replace("item_", "k_")
        parts = cleaned.split("|")
        joined = ",".join(parts)
        char_sum += len(joined)
        if "level-2" in joined:
            hits += 1
    print(f"{char_sum} {hits}")

if __name__ == "__main__":
    main()
