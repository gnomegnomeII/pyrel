from build import page, write

PAGES = {}


def fn(name, sig, desc, ex=None):
    args = ""
    if "(" in sig:
        head, tail = sig.split("(", 1)
        args = '<span class="args">(%s</span>' % tail
        sig_html = head + args
    else:
        sig_html = sig
    body = '<div class="fn" data-fn="%s"><div class="sig">%s</div><p>%s</p>' % (name, sig_html, desc)
    if ex:
        body += '<div class="ex">%s</div>' % ex
    body += "</div>"
    return body


def group(anchor, title, note, entries):
    out = ['<h2 id="%s">%s</h2>' % (anchor, title)]
    if note:
        out.append("<p>%s</p>" % note)
    out.append('<div data-group="%s">' % anchor)
    out.extend(entries)
    out.append("</div>")
    return "\n".join(out)


core = [
    fn("puts", "puts(value, ...)",
       "Ruby-shaped alias for <code>print</code>. Same output, same newline behaviour.",
       'puts("hello", 1)\n<span class="out">hello 1</span>'),
    fn("bool", "bool(value)",
       "Returns the truth value of any Pyrel value. Empty strings, lists, dicts, zero and "
       "<code>None</code> are false.",
       'print(bool(0), bool([1]))\n<span class="out">False True</span>'),
    fn("select", "select(condition, when_true, when_false)",
       "Used by the <code>a if c else b</code> rewrite. Both value arguments are evaluated "
       "before the condition is chosen.",
       'print(select(True, 1, 2))\n<span class="out">1</span>'),
    fn("super", "super(instance, name)",
       "Returns a bound method from the instance's base class. Call the result with parentheses. "
       "A missing attribute is a named error.",
       'super(this, "speak")()'),
    fn("isinstance", "isinstance(value, class)",
       "Walks the instance's class chain and returns whether the value is an instance of the "
       "given class or one of its bases.",
       'print(isinstance(d, Animal))\n<span class="out">True</span>'),
    fn("print", "print(value, ...)",
       "Writes the arguments to standard output separated by single spaces, then a newline. "
       "Returns <code>None</code>. This is the only output builtin — there is no <code>println</code>.",
       "print(&quot;a&quot;, 1, True)\n<span class=\"out\">a 1 True</span>"),
    fn("input", "input(prompt?)",
       "Prints the prompt without a newline, flushes, and reads one line from standard input with the "
       "trailing newline removed. End of input returns the empty string, not an error.",
       'name = input("who? ")\nprint("hi " + name)'),
    fn("len", "len(value)",
       "Length of a string, list, dictionary, buffer or range. Fails with "
       "<code>object has no len()</code> for numbers, booleans, functions and instances.",
       "print(len([1, 2, 3]), len(&quot;abc&quot;), len(range(0, 10, 2)))"),
    fn("str", "str(value)",
       "Converts any value to its printed form. Lists and dictionaries render recursively; "
       "strings come back unchanged, not quoted.",
       'print(str(1.5) + &quot;!&quot;)'),
    fn("int", "int(value)",
       "Truncates a float toward zero, converts a numeric string, and passes an integer through. "
       "A string that does not parse is fatal: <code>pyrel: invalid integer literal</code>.",
       'print(int("42") + int(-2.9))\n<span class="out">40</span>'),
    fn("float", "float(value)",
       "Converts an integer or numeric string to a float.",
       "print(float(3) / 2)"),
    fn("type", "type(value)",
       "Returns the type name as a string: <code>int</code>, <code>bool</code>, <code>NoneType</code>, "
       "<code>float</code>, <code>str</code>, <code>list</code>, <code>dict</code>, "
       "<code>range</code>, <code>buffer</code>, <code>function</code>, <code>builtin</code>, "
       "<code>class</code>, <code>instance</code> or <code>module</code>.",
       "print(type([]), type(1), type(1.0))\n<span class=\"out\">list int float</span>"),
    fn("assert", "assert(condition, message?)",
       "If the condition is falsy, prints the message (or the expression text) and exits non-zero. "
       "This is the whole testing story: <code>pyrel test</code> runs the file and judges the exit code.",
       "assert(1 + 1 == 2)"),
    fn("range", "range(stop) / range(start, stop) / range(start, stop, step)",
       "Builds a range object, not a list, so <code>range(10000000)</code> allocates a header and "
       "nothing else. It is iterable and supports <code>len</code>, but it is not subscriptable. A "
       "step of zero is a fatal error.",
       "for i in range(2):\n    print(i)\nprint(len(range(10)))"),
    fn("enumerate", "enumerate(list)",
       "Returns <code>[index, value]</code> pairs as a list, so a <code>for</code> header can "
       "destructure it directly.",
       'for i, v in enumerate([&quot;a&quot;, &quot;b&quot;]):\n    print(i, v)'),
    fn("zip", "zip(a, b)",
       "Pairs two lists element by element, stopping at the shorter one. Returns a list of "
       "<code>[left, right]</code> pairs.",
       "print(zip([1, 2], [10, 20]))"),
    fn("reversed", "reversed(list)",
       "New list in reverse order. The original is untouched.",
       "print(reversed([1, 2, 3]))"),
    fn("sorted", "sorted(list)",
       "New list in ascending order. A fast radix path handles all-integer lists; everything else "
       "goes through a merge sort with a total order over the type lattice. The input is not modified "
       "and no key function is accepted — sort after mapping if you need one.",
       "print(sorted([3, 1, 2]))\n<span class=\"out\">[1, 2, 3]</span>"),
    fn("map", "map(fn, list)",
       "New list of <code>fn(x)</code>. The free function form of the <code>select</code> method.",
       "print(map(lambda v: v * 2, [1, 2]))"),
    fn("filter", "filter(fn, list)",
       "New list of the elements where <code>fn(x)</code> is truthy. The free function form of "
       "<code>where</code>.",
       "print(filter(lambda v: v &gt; 1, [1, 2, 3]))"),
    fn("reduce", "reduce(fn, list, initial)",
       "Left fold: <code>fn(accumulator, element)</code> for every element, starting from "
       "<code>initial</code>. Returns the accumulator.",
       "print(reduce(lambda a, b: a + b, [1, 2, 3], 0))"),
    fn("sum", "sum(list)",
       "Adds every element. Integers stay integers; the first float switches the accumulator to float. "
       "An empty list sums to <code>0</code>.",
       "print(sum([1, 2, 3]))"),
    fn("abs", "abs(number)",
       "Absolute value, preserving int or float.",
       "print(abs(-7))"),
    fn("min", "min(a, b) / min(list)",
       "Two arguments compare directly; one list argument scans it. Mixed int and float compare "
       "numerically. An empty list is a fatal error.",
       "print(min(3, 5), min([4, 2, 9]))"),
    fn("max", "max(a, b) / max(list)",
       "The mirror of <code>min</code>.",
       "print(max(3, 5), max([4, 2, 9]))"),
    fn("sqrt", "sqrt(number)",
       "Square root as a float. A negative argument is a fatal error rather than NaN.",
       "print(sqrt(16.0))"),
    fn("exp", "exp(number)", "e raised to the argument.", "print(exp(0.0))"),
    fn("log", "log(number)", "Natural logarithm. Zero or negative is a fatal error.",
       "print(log(1.0))"),
    fn("rand", "rand()",
       "Pseudo-random float in <code>[0, 1)</code>. It takes no arguments and ignores any you "
       "pass. Seeded from the clock on first use; <code>seed()</code> makes a run repeatable.",
       "seed(7)\nprint(rand())"),
    fn("seed", "seed(n)", "Reseeds the generator with an integer. Returns <code>None</code>.", None),
    fn("keys", "keys(dict)", "List of keys in insertion order.", 'print(keys({&quot;a&quot;: 1}))'),
    fn("values", "values(dict)", "List of values in insertion order.", 'print(values({&quot;a&quot;: 1}))'),
    fn("get", "get(dict, key, default)",
       "Value for the key, or the default when the key is absent. This is the escape hatch from the "
       "fatal missing-key error.",
       'print(get({&quot;a&quot;: 1}, &quot;b&quot;, 0))'),
    fn("delete", "delete(dict, key)",
       "Removes the key. Removing a key that is not there is silent — <code>delete</code> is the "
       "one dictionary operation that does not report a miss.",
       None),
    fn("join", "join(separator, list)",
       "Concatenates the string forms of the elements with the separator between them.",
       'print(join([&quot;a&quot;, &quot;b&quot;], &quot;-&quot;))'),
    fn("split", "split(text, separator?)",
       "Splits on the separator, a single space by default. Consecutive separators produce empty "
       "fields, and a trailing separator produces a final empty field.",
       'print(split("a,b,c", ","))\n<span class="out">[\'a\', \'b\', \'c\']</span>'),
    fn("format", "format(template, value, ...)",
       "Replaces <code>{0}</code>, <code>{1}</code> and so on with the corresponding argument. "
       "An index past the last argument is left in the output verbatim, not an error.",
       'print(format(&quot;{0}-{1}&quot;, 7, 9))'),
]

strings = [
    fn("upper", "text.upper()", "Uppercase copy. ASCII only; bytes above 127 pass through.",
       'print(&quot;hi&quot;.upper())'),
    fn("lower", "text.lower()", "Lowercase copy, same ASCII-only rule.",
       'print(&quot;HO&quot;.lower())'),
    fn("strip", "text.strip()", "Removes leading and trailing whitespace.",
       'print(&quot;[&quot; + &quot;  x  &quot;.strip() + &quot;]&quot;)'),
    fn("join", "text.join(list)", "Method form: uses <code>text</code> as the separator.",
       'print(&quot;-&quot;.join([&quot;a&quot;, &quot;b&quot;]))'),
    fn("split", "text.split(separator?)", "Method form of <code>split</code>.",
       'print(&quot;a,b&quot;.split(&quot;,&quot;))'),
]

lists = [
    fn("append", "list.append(value)", "Adds one element at the end, in place. Returns <code>None</code>.",
       "xs = [1]\nxs.append(2)\nprint(xs)"),
    fn("pop", "list.pop()", "Removes and returns the last element. An empty list is a fatal error.",
       "xs = [1, 2]\nprint(xs.pop())"),
    fn("clear", "list.clear()", "Drops every element, keeping the list object itself.", None),
    fn("reverse", "list.reverse()", "Reverses in place. Returns <code>None</code>, not the list.",
       "xs = [1, 2, 3]\nxs.reverse()\nprint(xs)"),
    fn("where", "list.where(fn)", "New list of the elements where <code>fn(x)</code> is truthy.",
       "print([1, 2, 3, 4].where(lambda v: v % 2 == 0))"),
    fn("select", "list.select(fn)", "New list of <code>fn(x)</code>.",
       "print([1, 2, 3].select(lambda v: v * v))"),
    fn("orderby", "list.orderby()", "Sorted copy of the list. The method takes no key function; it is "
       "<code>sorted</code> with the receiver as the argument.",
       "print([3, 1, 2].orderby())"),
    fn("first", "list.first()", "First element, or <code>None</code> when the list is empty.",
       "print([1, 2].first())"),
    fn("last", "list.last()", "Last element, or <code>None</code> when the list is empty.",
       "print([1, 2].last())"),
    fn("count", "list.count()", "Number of elements. Same as <code>len</code>.",
       "print([1, 2, 3].count())"),
    fn("any", "list.any(fn?)", "True when the predicate holds for at least one element. Without a "
       "predicate it tests the elements themselves for truthiness.",
       "print([0, 1].any(), [0, 0].any())"),
    fn("all", "list.all(fn?)", "True when the predicate holds for every element. An empty list "
       "returns <code>True</code>, matching the usual vacuous-truth convention.",
       "print([1, 2].all(), [1, 0].all())"),
]

mathmod = [
    fn("math.pi", "math.pi", "3.141592653589793 as a float constant."),
    fn("math.e", "math.e", "2.718281828459045 as a float constant."),
    fn("math.sqrt", "math.sqrt(x)", "Same implementation as the global <code>sqrt</code>."),
    fn("math.pow", "math.pow(x, y)", "Float power. <code>x ** y</code> in source resolves to the "
       "same routine when either operand is a float."),
    fn("math.floor", "math.floor(x)", "Largest integer not greater than <code>x</code>."),
    fn("math.ceil", "math.ceil(x)", "Smallest integer not less than <code>x</code>."),
    fn("math.round", "math.round(x)", "Nearest integer, halves away from zero."),
]

mathx = [
    fn("gcd", "gcd(a, b)", "Greatest common divisor of two integers, always non-negative.",
       "print(gcd(84, 36))"),
    fn("lcm", "lcm(a, b)", "Least common multiple. <code>lcm(0, 0)</code> is <code>0</code>.",
       "print(lcm(4, 6))"),
    fn("clamp", "clamp(value, low, high)", "The value forced into the inclusive interval, preserving "
       "int or float.",
       "print(clamp(12, 0, 10))"),
    fn("lerp", "lerp(a, b, t)", "Linear interpolation <code>a + (b - a) * t</code>. <code>t</code> "
       "is not clamped.",
       "print(lerp(0.0, 10.0, 0.25))"),
    fn("degrees", "degrees(radians)", "Radians to degrees.", "print(degrees(3.141592653589793))"),
    fn("radians", "radians(degrees)", "Degrees to radians.", "print(radians(180.0))"),
    fn("hypot", "hypot(a, b)", "Length of the hypotenuse without intermediate overflow.",
       "print(hypot(3.0, 4.0))"),
    fn("sign", "sign(x)", "<code>-1</code>, <code>0</code> or <code>1</code> as an integer.",
       "print(sign(-3.5))"),
]

files = [
    fn("read_file", "read_file(path)",
       "Whole file as a string. A missing or unreadable file is a fatal error.",
       'write_file(&quot;note.txt&quot;, &quot;hi&quot;)\nprint(read_file(&quot;note.txt&quot;))'),
    fn("write_file", "write_file(path, contents)",
       "Overwrites the file, creating it if needed. Returns <code>None</code>. The runtime has no "
       "directory-creation call: the parent must exist.",
       None),
    fn("append_file", "append_file(path, contents)", "Appends, creating the file when absent.", None),
    fn("file_exists", "file_exists(path)", "True when the path opens for reading. Directories "
       "report false; use <code>path_isdir</code> for those.",
       'print(file_exists(&quot;note.txt&quot;))'),
    fn("os_getenv", "os_getenv(name)", "Environment variable value, or the empty string when unset.",
       'print(os_getenv(&quot;PATH&quot;) != &quot;&quot;)'),
    fn("os_cwd", "os_cwd()", "Current working directory as an absolute path.", None),
    fn("os_chdir", "os_chdir(path)", "Changes the working directory. Failure is fatal.", None),
    fn("os_list_dir", "os_list_dir(path?)",
       "Names in a directory, without <code>.</code> and <code>..</code>. A path that does not open "
       "yields an empty list rather than an error, so test with <code>path_isdir</code> first.",
       'print(os_list_dir(&quot;.&quot;)[0:3])'),
    fn("os_remove", "os_remove(path)", "Deletes a file. Failure is fatal.", None),
    fn("os_sleep", "os_sleep(milliseconds)", "Suspends the calling thread.", None),
    fn("os_system", "os_system(command)", "Runs a shell command and returns its exit status.",
       None),
    fn("path_join", "path_join(part, ...)",
       "Joins path components with the platform separator and collapses duplicate separators. "
       "Arguments are joined left to right; an absolute later part does not reset the result.",
       'print(path_join(&quot;a&quot;, &quot;b&quot;, &quot;c.txt&quot;))'),
    fn("path_isdir", "path_isdir(path)", "True when the path exists and is a directory.", None),
    fn("path_dirname", "path_dirname(path)", "Everything before the last separator.", None),
    fn("path_basename", "path_basename(path)", "Everything after the last separator.", None),
    fn("path_extname", "path_extname(path)", "The extension including the dot, or the empty "
       "string when there is none.", None),
    fn("path_absolute", "path_absolute(path)", "Resolves a relative path against the working "
       "directory. Symlinks and <code>..</code> are not normalised.", None),
]

data = [
    fn("json_parse", "json_parse(text)",
       "Parses JSON into Pyrel values: objects become dictionaries, arrays become lists, "
       "<code>null</code> becomes <code>None</code>, numbers become int or float depending on the "
       "literal. Malformed input is a fatal error with the byte offset.",
       'v = json_parse(&quot;{\\&quot;a\\&quot;: [1, 2]}&quot;)\nprint(v[&quot;a&quot;][1])'),
    fn("json_stringify", "json_stringify(value)",
       "The inverse. Dictionaries serialise in insertion order, so the output is stable for a stable "
       "program. Only the types JSON has can be serialised; a function or class in the tree is fatal.",
       'print(json_stringify({&quot;a&quot;: 1}))'),
    fn("csv_parse", "csv_parse(text)",
       "Rows as a list of lists of strings. Handles quoted fields with embedded commas and doubled "
       "quotes. The trailing newline does not produce a final empty row.",
       'print(csv_parse(&quot;a,b\\n1,2&quot;)[1][0])'),
    fn("csv_stringify", "csv_stringify(rows)",
       "Quotes fields only when they contain a comma, quote or newline.",
       'print(csv_stringify([[&quot;a&quot;, &quot;b&quot;], [1, 2]]))'),
    fn("regex_match", "regex_match(pattern, text)",
       "True when the pattern matches anywhere in the text. Anchor with <code>^</code> and "
       "<code>$</code> for a whole-string test.",
       'print(regex_match(&quot;^ab+c$&quot;, &quot;abbbc&quot;))'),
    fn("regex_find", "regex_find(pattern, text)",
       "Returns a two-element <code>[start, end]</code> index pair for the first match, or "
       "<code>None</code> when nothing matches. It does not return the matched text, so slice the "
       "string with the pair. Groups and alternation are not supported; character classes, anchors "
       "and quantifiers are.",
       'span = regex_find("[0-9]+", "x42y7")\nprint(span)\n<span class="out">[1, 3]</span>'),
    fn("hash", "hash(value)", "64-bit string hash as an integer. Stable across runs, unlike "
       "<code>rand</code>.", 'print(hash(&quot;abc&quot;) == hash(&quot;abc&quot;))'),
    fn("crc32", "crc32(value)", "CRC-32 of the value's printed bytes.", 'print(crc32(&quot;abc&quot;))'),
    fn("hex", "hex(integer)", "Lowercase hexadecimal with a <code>0x</code> prefix. The value is "
       "formatted as unsigned 64-bit, so a negative integer prints as its two's-complement bit "
       "pattern: <code>hex(-1)</code> is <code>0xffffffffffffffff</code>.",
       'print(hex(255), hex(-1))\n<span class="out">0xff 0xffffffffffffffff</span>'),
    fn("buffer", "buffer(size)", "A zeroed byte buffer. Indexing reads and writes one byte at a "
       "time; writes mask to the low eight bits.",
       "b = buffer(3)\nb[1] = 65\nprint(bytes(b))"),
    fn("bytes", "bytes(buffer)", "The buffer contents as a list of integers.", None),
    fn("frombytes", "frombytes(list)",
       "A buffer whose bytes come from a list. Elements that are not integers become zero.",
       "print(bytes(frombytes([72, 105])))"),
    fn("urlencode", "urlencode(text)",
       "Percent-encodes everything outside the unreserved set, spaces become <code>%20</code> "
       "(not <code>+</code>).",
       'print(urlencode(&quot;a b&quot;))'),
]

http = [
    fn("http_get", "http_get(url)",
       "Fetches the body of an <code>http://</code> URL and returns it as a string. No timeout is "
       "applied beyond the operating system's, so a hung server hangs the call.",
       None),
    fn("http_post", "http_post(url, body, headers?)",
       "Posts <code>body</code> and returns the response body. The optional third argument is a "
       "dictionary of extra request headers.",
       None),
    fn("http_request", "http_request(method, url, body?, headers?)",
       "The general form behind the other two. Returns the body only — the status line is not "
       "exposed, so a 404 arrives looking like a successful page.",
       None),
    fn("http_server", "http_server(port, handler)",
       "Binds a TCP port and serves until the process exits. The handler receives one dictionary "
       "with <code>method</code>, <code>path</code>, <code>body</code> and <code>query</code>, and "
       "returns the response body. One request at a time, on the calling thread.",
       None),
]

parallel_mod = [
    fn("parallel.map", "parallel.map(fn, list)", "Applies <code>fn</code> across the pool and "
       "returns the results in input order."),
    fn("parallel.filter", "parallel.filter(fn, list)", "Keeps the elements where the predicate is "
       "truthy, in input order."),
    fn("parallel.for_each", "parallel.for_each(fn, list)", "Runs for the side effects and returns "
       "<code>None</code>."),
    fn("parallel.reduce", "parallel.reduce(fn, list, initial)",
       "Folds partial results per worker, then combines them on the calling thread. The function "
       "must be associative for the answer to be deterministic."),
    fn("parallel.workers", "parallel.workers()", "Workers in the pool, including the calling thread."),
    fn("parallel.set_workers", "parallel.set_workers(n)", "Sizes the pool. Must run before the "
       "first job, because the pool is created once and never resized."),
]

sysmod = [
    fn("sys.version", "sys.version", "The string <code>pyrel 1.0</code>."),
    fn("sys.platform", "sys.platform", "The build target: <code>windows</code>, <code>linux</code> "
       "or <code>macos</code>."),
    fn("sys.argv", "sys.argv", "Command-line arguments as a list. The first element is the program "
       "name, matching C."),
    fn("sys.exit", "sys.exit(code?)", "Terminates the process. Defaults to zero. This is the only "
       "way out that runs the worker-pool teardown."),
    fn("time.now", "time.now()", "Seconds since the Unix epoch as a float.", None),
    fn("time.ticks", "time.ticks()", "Milliseconds on the monotonic clock. Use it for durations; "
       "<code>now</code> can jump backwards when the system clock is adjusted.", None),
    fn("time.nanos", "time.nanos()", "Nanoseconds on the monotonic clock.", None),
]

utf8 = [
    fn("utf8_valid", "utf8_valid(text)",
       "Returns whether <code>text</code> is well-formed UTF-8. Overlong encodings, surrogates and "
       "values above U+10FFFF are rejected without raising.",
       'print(utf8_valid("héllo"))\n<span class="out">True</span>'),
    fn("utf8_len", "utf8_len(text)",
       "Counts Unicode code points rather than bytes. A malformed sequence is a fatal runtime error "
       "with a named cause.",
       'print(utf8_len("héllo🧡"))\n<span class="out">6</span>'),
    fn("utf8_byte_len", "utf8_byte_len(text)",
       "Returns the byte length. This is what the ordinary <code>len</code> builtin already reports "
       "for strings.",
       'print(utf8_byte_len("héllo"))\n<span class="out">6</span>'),
    fn("utf8_at", "utf8_at(text, index)",
       "Returns the code point at a zero-based code-point index. Negative or out-of-range indexes "
       "are fatal errors.",
       'print(utf8_at("héllo", 1))\n<span class="out">233</span>'),
    fn("utf8_slice", "utf8_slice(text, start, end)",
       "Slices by code-point positions. The bounds are checked before any data is read.",
       'print(utf8_slice("héllo", 1, 3))\n<span class="out">él</span>'),
    fn("utf8_from_bytes", "utf8_from_bytes(values)",
       "Builds a string directly from a list of byte values. No validation is performed, which makes "
       "it the way to construct malformed text for <code>utf8_valid</code>.",
       'print(utf8_valid(utf8_from_bytes([255, 65])))\n<span class="out">False</span>'),
    fn("ord", "ord(text)",
       "Returns the first code point of <code>text</code>. The string must not be empty.",
       'print(ord("A"))\n<span class="out">65</span>'),
    fn("chr", "chr(codepoint)",
       "Returns a one-code-point UTF-8 string. Surrogates and values outside U+0000 to U+10FFFF are "
       "rejected.",
       'print(utf8_len(chr(128512)))\n<span class="out">1</span>'),
]


ffi = [
    fn("ffi_open", "ffi_open(path)",
       "Loads a shared library by platform path. A missing library is a named runtime error, never "
       "a silent <code>None</code>. The handle stays open for the life of the process.",
       'lib = ffi_open("msvcrt.dll")'),
    fn("ffi_libc", "ffi_libc()",
       "Opens the platform C runtime without hard-coding its filename: <code>msvcrt.dll</code> on "
       "Windows, <code>libSystem</code> on macOS and <code>libc.so.6</code> on Linux.",
       'lib = ffi_libc()'),
    fn("ffi_sym", "ffi_sym(library, name)",
       "Resolves a symbol by name. A missing symbol reports its name and the platform error.",
       'f = ffi_sym(lib, "abs")'),
    fn("ffi_call", "ffi_call(function, arguments)",
       "Calls a C function with up to six arguments. Integers, booleans and strings are accepted; "
       "strings are passed as pointers to their UTF-8 bytes. The 32-bit integer result is "
       "sign-extended.",
       'print(ffi_call(f, [-42]))\n<span class="out">42</span>'),
    fn("ffi_call64", "ffi_call64(function, arguments)",
       "Same call path as <code>ffi_call</code>, but returns the raw 64-bit register value. Use it "
       "for pointer and <code>size_t</code> results.",
       'print(ffi_call64(f, ["hello"]))\n<span class="out">5</span>'),
]


results = [
    fn("ok", "ok(value?)",
       "Builds a successful Result. Omitting the value stores <code>None</code>.",
       'r = ok(42)\nprint(is_ok(r))\n<span class="out">True</span>'),
    fn("err", "err(value?)",
       "Builds a failed Result. The value is usually a string message.",
       'r = err("boom")\nprint(is_err(r))\n<span class="out">True</span>'),
    fn("is_ok", "is_ok(result)",
       "Returns whether the Result is successful.", None),
    fn("is_err", "is_err(result)",
       "Returns whether the Result is a failure.", None),
    fn("unwrap", "unwrap(result)",
       "Returns the successful value. On a failure it reports the stored message with a "
       "stack trace instead of continuing.", None),
    fn("unwrap_err", "unwrap_err(result)",
       "Returns the failure value. On a successful Result it reports a named error.", None),
]


PAGES["builtins.html"] = page(
    "Builtin functions",
    """
<p>Everything on this page is registered before the first line of your program runs. There are no
imports to write and no namespaces to open, apart from the four modules at the bottom of the page.
Press <kbd>/</kbd> to jump to the search box.</p>

<div class="note"><strong>Reading the signatures.</strong> A slash separates accepted arities.
A question mark marks an optional argument. Every one of these functions checks its argument count
and types and reports a mismatch by name — <code>len() takes exactly one argument</code> — rather
than returning a sentinel.</div>

<input id="fn-search" class="search" type="search" placeholder="Search 100+ functions by name or behaviour" aria-label="Search functions">
<p id="fn-empty" style="display:none">No function matches that.</p>
"""
    + group("core", "Core", "Output, conversion, iteration and the list-level helpers.", core)
    + group("strings", "String methods", "Attached to string values. The free-function forms live in "
            "Core and do the same work with the receiver in a different position.", strings)
    + group("utf8", "UTF-8 strings", "Code-point-aware text. Ordinary string indexing and "
            "<code>len</code> count bytes; these names count characters and decode explicitly.", utf8)
    + group("lists", "List methods", "Mutating methods return <code>None</code>; transforming methods "
            "return a new list. That split is consistent, so a chain only works where a new list "
            "comes out the other side.", lists)
    + group("math", "math module", "Float maths. Import it: <code>import math</code>.", mathmod)
    + group("mathx", "Maths without a module", "Integer and angle helpers that are global builtins "
            "rather than members of <code>math</code>.", mathx)
    + group("files", "Files, paths and the system", "Blocking, unguarded, and deliberately thin. "
            "Every failure that the operating system reports becomes a fatal error except where "
            "noted.", files)
    + group("data", "JSON, CSV, regex, hashing and bytes", "Parsers and encoders implemented in the "
            "runtime, with no dependency on an external library.", data)
    + group("http", "HTTP", "A blocking client and a single-threaded server, both enough for tools "
            "and not enough for a service.", http)
    + group("results", "Results", "Failures as ordinary values. No exceptions and no unwinding.", results)
    + group("ffi", "C foreign function interface", "A narrow escape hatch to shared libraries. "
            "Argument counts and Pyrel-side types are checked before the call; a C prototype that "
            "does not match the arguments you pass is still a C prototype problem.", ffi)
    + group("parallel", "parallel module", "The worker pool. Full chapter: "
            "<a href=\"concurrency.html\">Concurrency</a>.", parallel_mod)
    + group("sys", "sys and time modules", "Process facts and clocks.", sysmod),
    lede="Every function the runtime installs before your first line runs, with the checks each one performs.",
    desc="Complete Pyrel builtin reference: core, strings, lists, maths, files, JSON, CSV, regex, HTTP and the parallel and time modules.",
)


PAGES["cli.html"] = page(
    "Command line",
    """
<p>The compiler is one executable with nine verbs. Every verb takes a file first and flags after,
and <code>--help</code> prints the same list this page documents.</p>

<pre><code>pyrel run &lt;file.pyl&gt; [--backend=interp|vm|native]
pyrel build &lt;file.pyl&gt; [-o &lt;output&gt;]
pyrel emit &lt;file.pyl&gt; [-o &lt;output.s&gt;]
pyrel asm &lt;file.s&gt; [-o &lt;output.obj|output.exe&gt;]
pyrel test &lt;file.pyl&gt; [more.pyl ...]
pyrel repl
pyrel check &lt;file.pyl&gt;
pyrel ir &lt;file.pyl&gt;
pyrel fmt &lt;file.pyl&gt; [-o &lt;output&gt;]</code></pre>

<h2>pyrelm</h2>

<p>Package manager for PyPI distributions. It downloads an artifact, unpacks it into a project
directory and records it in a manifest. PyPI packages are Python source, so this is a migration
tool: it fetches code for porting, it does not make Pyrel execute Python wheels.</p>

<pre><code>pyrelm install &lt;name[==version]&gt; [--target dir] [--no-deps] [--source]
pyrelm download &lt;name[==version]&gt; [-d dir] [--source]
pyrelm list [--target dir]
pyrelm path &lt;name&gt; [--target dir]
pyrelm uninstall &lt;name&gt; [--target dir]</code></pre>

<p>The default target is <code>./pyrel_packages</code> and the cache is under
<code>~/.cache/pyrelm</code>. Both are overridable with <code>PYRELM_TARGET</code> and
<code>PYRELM_CACHE</code>. Archives are path-checked on extraction and capped at 64 MiB.</p>

<h2>pyrel-gpu</h2>

<p>Emits GPU kernels as generated C: CUDA C++ for NVIDIA and Metal Shading Language for Apple
GPUs. A kernel declares buffers and a size, then uses <code>thread_id()</code> for the per-thread
index. Host compilation is left to <code>nvcc</code> or Xcode.</p>

<pre><code>pyrel-gpu kernels &lt;file.pyl&gt;
pyrel-gpu emit &lt;file.pyl&gt; --target cuda -o &lt;file.cu&gt;
pyrel-gpu emit &lt;file.pyl&gt; --target metal -o &lt;file.metal&gt;</code></pre>

<p>The CUDA output includes an <code>extern "C"</code> launcher. The Metal output is a shader
with a thread-position argument. Full notes: <code>docs/gpu.md</code>.</p>

<h2>run</h2>
<p>Compiles and executes. The default backend is native: the compiler writes
<code>pyrel_run_&lt;pid&gt;.exe</code> beside the source, runs it, and deletes it, so the exit status you
see is the program's own. <code>--backend=vm</code> and <code>--backend=interp</code> skip the
executable entirely and run in-process.</p>

<pre><code>pyrel run hello.pyl
pyrel run hello.pyl --backend=interp</code></pre>

<p>Use the interpreter when you are debugging the compiler, the VM when you want no codegen and no
child process, and native for everything else.</p>

<h2>build</h2>
<p>Writes a standalone executable and leaves it there. The output name defaults to the input file
with its extension replaced — <code>hello.pyl</code> becomes <code>hello.exe</code> on Windows and
<code>hello.out</code> on macOS and Linux.</p>

<pre><code>pyrel build hello.pyl
pyrel build hello.pyl -o bin/hello</code></pre>

<h2>emit</h2>
<p>Writes the Intel-syntax assembly the native backend produced, without assembling it. This is the
file <code>pyrel asm</code> accepts, and reading it is the fastest way to see what a function lowered
to.</p>

<pre><code>pyrel emit fib.pyl -o fib.s</code></pre>

<h2>asm</h2>
<p>Assembles a <code>.s</code> file on its own — no compiler, no gcc. With <code>-o out.obj</code>
you get a COFF object; with <code>-o out.exe</code> the assembler links it against
<code>libpyrelcore.a</code> and writes a runnable PE32+. A single <code>-</code> as the input reads
assembly from standard input.</p>

<pre><code>pyrel asm fib.s -o fib.obj
pyrel asm fib.s -o fib.exe</code></pre>

<h2>test</h2>
<p>Runs each file and reports pass or fail. A file passes when it exits zero; the usual body is a
run of <code>assert</code> calls. More than one path may be given, and a shell glob works.</p>

<pre><code>pyrel test tests/arity.pyl tests/closures.pyl</code></pre>

<h2>repl</h2>
<p>A line-at-a-time session on the interpreter. State persists between lines. A line that ends
inside an open block continues on the next line; an empty line closes the block and runs it.</p>

<pre><code>$ pyrel repl
&gt;&gt; 1 + 1
2
&gt;&gt; def sq(x):
..     return x * x
..
&gt;&gt; sq(7)
49</code></pre>

<h2>check</h2>
<p>Lexes, parses and resolves without executing, then adds the softer warnings: unreachable
statements, self-assignment, constant conditions, division by a literal zero. Exit status is
non-zero when anything was reported.</p>

<pre><code>pyrel check suspicious.pyl</code></pre>

<h2>ir</h2>
<p>Prints the SSA representation for every function that qualified for the fast path, then a list of
the functions that did not. If a function is missing from that dump, it is on the generic boxed
path — see <a href="ir.html">The IR</a> for the eligibility rules.</p>

<pre><code>pyrel ir fib.pyl</code></pre>

<h2>fmt</h2>
<p>Rewrites a file in the canonical style: four-space indentation, single spaces around operators,
no trailing whitespace, one blank line between top-level definitions. Without <code>-o</code> it
replaces the input in place.</p>

<pre><code>pyrel fmt messy.pyl
pyrel fmt messy.pyl -o clean.pyl</code></pre>

<h2>Environment</h2>
<table>
<thead><tr><th>variable</th><th>effect</th></tr></thead>
<tbody>
<tr><td><code>PYREL_HOME</code></td><td>Installation root; <code>stdlib/</code> is read from here.</td></tr>
<tr><td><code>PYREL_PATH</code></td><td>Extra module directories. Separated by <code>;</code> on Windows and <code>:</code> elsewhere.</td></tr>
<tr><td><code>PYREL_OPS</code></td><td>Set to any non-empty value to print interpreter opcode counts at exit.</td></tr>
</tbody>
</table>
""",
    lede="Nine verbs, four environment variables, and what each one actually does.",
    desc="The Pyrel command line: run, build, emit, asm, test, repl, check, ir and fmt, with their flags and defaults.",
)


PAGES["performance.html"] = page(
    "Performance",
    """
<p>Numbers on this page come from <code>bench/run.ps1</code> on one machine: an x86-64 Windows box
with a recent eight-core CPU, a warm file cache, and no other load. They are indicative, not a
specification. Every workload is self-timing, every measurement is the best of several runs, and the
source for all of them is in <code>bench/</code>.</p>

<h2>Compile speed</h2>

<p>The compiler is a single process doing a few milliseconds of work. There is no subprocess, no
temporary object file on disk, and no system linker.</p>

<table>
<thead><tr><th>step</th><th>time</th></tr></thead>
<tbody>
<tr><td><code>pyrel emit fib.pyl</code> (parse → SSA → assembly text)</td><td>about 3 ms</td></tr>
<tr><td><code>pyrel asm</code> (assemble + link + write PE)</td><td>about 8 ms</td></tr>
<tr><td><code>pyrel build fib.pyl</code> end to end</td><td><strong>20.9 ms</strong></td></tr>
<tr><td><code>gcc -O2 fib.c -o fib.exe</code> end to end</td><td>402.5 ms</td></tr>
<tr><td><code>gcc -O2 -c fib.c</code> (compiler only, no link)</td><td>220.2 ms</td></tr>
</tbody>
</table>

<p>Pyrel wins here for a boring reason: gcc runs a full optimising pipeline over a translation unit.
Pyrel parses once, lowers only the functions that qualify, and encodes straight to bytes. The
comparison flatters Pyrel and it is worth saying so — a large program with thousands of functions
would narrow the gap, because parsing and resolution dominate and those are linear in both
compilers.</p>

<h2>Runtime</h2>

<p>Same program, three backends and two reference implementations. Each entry is the best of three
runs of the best of five internal repetitions, in microseconds for the payload only.</p>

<table>
<thead><tr><th>workload</th><th>interp</th><th>VM</th><th>native</th><th>Java 21</th></tr></thead>
<tbody>
<tr><td><code>fib(32)</code></td><td>128,406</td><td>117,205</td><td><strong>&lt;0.01</strong></td><td>2,976.0</td></tr>
<tr><td><code>loop</code></td><td>93,053</td><td>75,650</td><td>36,071</td><td><strong>7,521.0</strong></td></tr>
<tr><td><code>str</code></td><td>42,822</td><td>42,950</td><td>42,795</td><td><strong>9,430.0</strong></td></tr>
<tr><td><code>sort</code></td><td>5,605.1</td><td>5,292.1</td><td><strong>6,084.0</strong></td><td>11,124</td></tr>
<tr><td>tail mean</td><td>—</td><td>32.78</td><td>23.52</td><td><strong>4.43</strong></td></tr>
<tr><td>tail p50</td><td>—</td><td>29.30</td><td>20.50</td><td><strong>2.40</strong></td></tr>
<tr><td>tail p99</td><td>—</td><td>122.3</td><td>107.0</td><td><strong>26.40</strong></td></tr>
<tr><td>tail p999</td><td>—</td><td>258.7</td><td>264.0</td><td><strong>167.9</strong></td></tr>
<tr><td>tail max</td><td>—</td><td>967.3</td><td>781.6</td><td>742.0</td></tr>
<tr><td>startup (ms wall)</td><td>—</td><td>—</td><td><strong>12.7</strong></td><td>110.5</td></tr>
</tbody>
</table>

<p>Everything except <code>fib</code> is microseconds for the payload. <code>fib</code> reads
<code>&lt;0.01</code> because the function is memoised: after the first call the work is a single
probe, which lands below the clock's resolution.</p>

<p>Java wins the loop, the string builder and every tail percentile. That is not a surprise and it
would be dishonest to dress it up. It has a JIT that profiles the running program, inlines through
the boxed calls, and eliminates the checks Pyrel still performs on every operation. The
<code>loop</code> row is pure interpretation overhead: 36 ms against 7.5 ms is the cost of a
five-times-slower dispatch path on a tight integer loop.</p>

<p>Pyrel wins the sort — an all-integer list takes a radix path written for exactly that case — and
it wins startup by an order of magnitude, because there is nothing to load and nothing to warm up.
On <code>fib</code> the memoisation makes the comparison meaningless in Pyrel's favour, which is why
the caveat below exists.</p>

<h2>Startup and tail latency</h2>

<p>Startup is wall clock around the whole process, best of seven. The Java figure includes JVM
start-up, class loading and JIT warm-up for a program that prints one line — that is the real cost of
running a Java program, not a benchmark artefact. Twelve milliseconds against a hundred and ten is
the difference between a script you can call from a Makefile and a script you wait for.</p>

<p>Tail latency is where the numbers go the other way, and the shape of them is the interesting
part. Java's p50 is eight times better; its p999 is better too. But both systems have a maximum
around the same value — 781 µs against 742 µs — which says the outliers are not collector pauses.
They are the operating system descheduling the process, and no allocator design changes that.</p>

<h2>Latency, not throughput</h2>

<p>The claim worth making is not "faster than Java at everything". It is that Pyrel's cost per
operation is fixed and visible. There is no collector, so nothing pauses for a sweep. Allocation is a
pointer bump inside a per-thread window, so the cost of allocating is a few instructions, not a lock
and not a scan.</p>

<pre><code>thread asks for n bytes
  window has room      -&gt; return cur, cur += n
  window exhausted     -&gt; take 16 KiB globally
  region needs pages   -&gt; commit 64 KiB under a lock</code></pre>

<p>The lock is taken once per 16 KiB of allocation per thread, and the commit happens once per
64 KiB of region growth. Neither appears on the per-object path. That is the entire memory story and
it is why the tail percentiles stay flat as the heap grows — there is no heap to grow.</p>

<h2>Cold fib, and the memoisation caveat</h2>

<p>The popular comparison is <code>fib(32)</code>. Pyrel memoises pure self-recursive functions
automatically, which turns an exponential tree into a linear walk. Against a plain recursive C
implementation that is not a fair fight, and the table below says which is which:</p>

<table>
<thead><tr><th>implementation</th><th>fib(32)</th><th>notes</th></tr></thead>
<tbody>
<tr><td>Pyrel native, first call</td><td>14.1 µs</td><td>memo table cold, includes the full computation</td></tr>
<tr><td>Pyrel native, second call</td><td>0.5 µs</td><td>one probe at function entry</td></tr>
<tr><td>Pyrel native, process total</td><td>8.8–9.2 µs</td><td>whole process, cached run</td></tr>
<tr><td><code>gcc -O2</code>, recursive</td><td>3964.3 µs</td><td>no memoisation, 2.1 million calls</td></tr>
<tr><td>Java 21, recursive</td><td>9241.3 µs</td><td>no memoisation, after JIT warm-up</td></tr>
</tbody>
</table>

<p>The interesting number is the second call, not the first. A memoised function is a cache lookup,
and the compiler installs the cache without being asked. When you want to compare raw code
generation, use a workload the compiler cannot memoise — the <code>loop</code> row is one — or look
at <code>pyrel ir</code> to confirm which functions took the fast path.</p>

<h2>What costs what</h2>

<table>
<thead><tr><th>operation</th><th>cost</th><th>why</th></tr></thead>
<tbody>
<tr><td>integer add on the fast path</td><td>a few instructions</td><td>tagged add, no allocation, no branch on the common case</td></tr>
<tr><td>integer add on the boxed path</td><td>one runtime call</td><td>operand type checks, promotion on overflow</td></tr>
<tr><td>list append amortised</td><td>a store and a length bump</td><td>capacity doubles; the old buffer is abandoned, never freed</td></tr>
<tr><td>string concatenation in a loop</td><td>quadratic</td><td>strings are immutable and nothing is freed, so each result is a fresh copy</td></tr>
<tr><td>dictionary insert</td><td>amortised constant</td><td>open addressing, string or int keys</td></tr>
<tr><td>function call, memoised</td><td>one probe plus a compare</td><td>thread-local open-addressed table, 8 probes deep</td></tr>
<tr><td>worker dispatch</td><td>tens of microseconds</td><td>condition-variable wake, equal index ranges</td></tr>
</tbody>
</table>

<p>String building in a loop is the one shape to avoid. Because nothing is reclaimed, a thousand
concatenations leave a thousand intermediates behind and copy the whole prefix each time. Collect
the pieces in a list and call <code>join</code> once; that is linear and leaves one string.</p>

<h2>Reproducing it</h2>

<pre><code>powershell -ExecutionPolicy Bypass -File bench/run.ps1 -Reps 3</code></pre>

<p>The script builds every benchmark, runs the Java sources through <code>javac</code>, and prints
one table. It needs a JDK 21 on <code>JAVA_HOME</code> or in the usual install locations; without one
it stops before measuring anything rather than printing half a table.</p>
""",
    lede="Compile time, runtime, startup and tail latency — including the rows where Java wins.",
    desc="Measured Pyrel performance against gcc -O2 and Java 21: compile time, benchmark table, startup, tail latency and the cost of each operation.",
)


def emit():
    for name, html in PAGES.items():
        write(name, html)
