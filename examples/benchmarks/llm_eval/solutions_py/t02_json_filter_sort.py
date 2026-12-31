import json, sys

users = json.load(sys.stdin)
kept = [u for u in users if u["active"] and u["score"] >= 50]
kept.sort(key=lambda u: (-u["score"], u["name"]))
print(", ".join(u["name"] for u in kept))
