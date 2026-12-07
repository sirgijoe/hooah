import math

def main():
    total = 0
    for i in range(500000):
        x = (i * 1103515 + 12345) % 1000000007
        total = (total + (x // 7)) % 1000000007
    acc = 0.0
    for j in range(200000):
        acc += float(j % 97) / 13.0
    print(f"{total} {math.floor(acc)}")

if __name__ == "__main__":
    main()
