import sys

assert(type(sys.argv) == "list")
assert(len(sys.argv) >= 1)

path = "k_io_test.txt"
write_file(path, "hello k")
assert(read_file(path) == "hello k")
append_file(path, "!")
assert(read_file(path) == "hello k!")
assert(file_exists(path))
print("io ok")
