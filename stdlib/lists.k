def range_list(n):
    out = []
    for i in range(n):
        out.append(i)
    return out

def flatten(xs):
    out = []
    for x in xs:
        if type(x) == "list":
            for y in flatten(x):
                out.append(y)
        else:
            out.append(x)
    return out

def unique(xs):
    out = []
    for x in xs:
        if not x in out:
            out.append(x)
    return out

def chunk(xs, size):
    out = []
    i = 0
    while i < len(xs):
        out.append(xs[i:i + size])
        i = i + size
    return out

def last(xs):
    if len(xs) == 0:
        return None
    return xs[len(xs) - 1]
