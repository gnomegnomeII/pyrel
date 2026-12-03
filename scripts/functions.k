def fact(n):
    if n <= 1:
        return 1
    return n * fact(n - 1)

assert(fact(5) == 120)

f = lambda x: x * 2
assert(f(7) == 14)

xs = [1, 2, 3]
assert(map(lambda x: x + 1, xs) == [2, 3, 4])
assert(filter(lambda x: x > 1, xs) == [2, 3])
assert(reduce(lambda a, b: a + b, xs, 0) == 6)

i = 0
s = 0
while i < 5:
    s = s + i
    i = i + 1
assert(s == 10)

for x in range(4):
    s = s + x
assert(s == 16)

def classify(n):
    if n < 0:
        return -1
    elif n == 0:
        return 0
    else:
        return 1

assert(classify(-3) == -1)
assert(classify(0) == 0)
assert(classify(4) == 1)
print("functions ok")
