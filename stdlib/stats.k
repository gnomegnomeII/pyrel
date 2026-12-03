def mean(xs):
    return sum(xs) / len(xs)

def median(xs):
    s = sorted(xs)
    n = len(s)
    if n % 2 == 1:
        return s[n // 2]
    return (s[n // 2 - 1] + s[n // 2]) / 2.0

def variance(xs):
    m = mean(xs)
    total = 0.0
    for x in xs:
        total = total + (x - m) * (x - m)
    return total / len(xs)

def minmax(xs):
    return [min(xs), max(xs)]
