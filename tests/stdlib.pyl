import strings
import lists
import stats

assert(strings.upper("hello") == "HELLO")
assert(strings.lower("WORLD") == "world")
assert(strings.pad("hi", 5) == "hi   ")
assert(strings.glue(["a", "b"], "-") == "a-b")
assert(strings.starts("hello", "he"))
assert(lists.flatten([[1, 2], [3, [4]]]) == [1, 2, 3, 4])
assert(lists.unique([1, 2, 1, 3, 2]) == [1, 2, 3])
assert(lists.chunk([1, 2, 3, 4, 5], 2) == [[1, 2], [3, 4], [5]])
assert(lists.last([9, 8]) == 8)
assert(stats.mean([1, 2, 3, 4]) == 2.5)
assert(stats.median([3, 1, 2]) == 2)
print("stdlib ok")
