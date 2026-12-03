assert(6 & 3 == 2)
assert(6 | 3 == 7)
assert(6 ^ 3 == 5)
assert(1 << 8 == 256)
assert(256 >> 4 == 16)
assert(~0 == -1)
assert((1 << 4) | 3 == 19)

b = buffer(4)
assert(type(b) == "buffer")
assert(len(b) == 4)
b[0] = 65
b[1] = 66
assert(b[0] == 65)
assert(b[1] == 66)
assert(bytes(b) == [65, 66, 0, 0])
assert(len(frombytes([1, 2, 3])) == 3)
print("lowlevel ok")
