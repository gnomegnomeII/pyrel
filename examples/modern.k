xs = [1, 2, 3, 4, 5]
print("slice", xs[1:4])
print("power", 2 ** 10)
print("floor", 7 // 2)
print("member", 3 in xs)

total = 0
for x in xs:
    total += x
print("total", total)

print("sorted", sorted([5, 2, 9, 1]))
print("zipped", zip(["a", "b"], [1, 2]))
print("joined", ", ".join(["one", "two", "three"]))
print("split", split("a:b:c", ":"))

for pair in enumerate(["x", "y"]):
    print(pair[0], pair[1])
