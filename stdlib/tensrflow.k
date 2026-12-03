def zeros(rows, cols):
    out = []
    for i in range(rows):
        row = []
        for j in range(cols):
            row.append(0.0)
        out.append(row)
    return out

def shape(t):
    return [len(t), len(t[0])]

def rand_matrix(rows, cols):
    out = zeros(rows, cols)
    for i in range(rows):
        for j in range(cols):
            out[i][j] = rand()
    return out

def add(a, b):
    r = len(a)
    c = len(a[0])
    out = zeros(r, c)
    for i in range(r):
        for j in range(c):
            out[i][j] = a[i][j] + b[i][j]
    return out

def sub(a, b):
    r = len(a)
    c = len(a[0])
    out = zeros(r, c)
    for i in range(r):
        for j in range(c):
            out[i][j] = a[i][j] - b[i][j]
    return out

def scale(a, k):
    r = len(a)
    c = len(a[0])
    out = zeros(r, c)
    for i in range(r):
        for j in range(c):
            out[i][j] = a[i][j] * k
    return out

def matmul(a, b):
    r = len(a)
    c = len(b[0])
    inner = len(b)
    out = zeros(r, c)
    for i in range(r):
        for j in range(c):
            total = 0.0
            for k in range(inner):
                total = total + a[i][k] * b[k][j]
            out[i][j] = total
    return out

def transpose(a):
    r = len(a)
    c = len(a[0])
    out = zeros(c, r)
    for i in range(r):
        for j in range(c):
            out[j][i] = a[i][j]
    return out

def dot(a, b):
    total = 0.0
    for i in range(len(a)):
        total = total + a[i] * b[i]
    return total

def flatten(a):
    out = []
    for row in a:
        for value in row:
            out.append(value)
    return out

def sigmoid(x):
    return 1.0 / (1.0 + exp(-x))

def relu(x):
    if x > 0:
        return x
    return 0.0

def mse(y, predictions):
    total = 0.0
    for i in range(len(y)):
        d = y[i] - predictions[i]
        total = total + d * d
    return total / len(y)

def predict(X, w, b):
    out = []
    for i in range(len(X)):
        out.append(dot(X[i], w) + b)
    return out

def train(X, y, epochs, lr):
    n = len(X)
    w = []
    for j in range(len(X[0])):
        w.append(rand())
    b = 0.0
    for e in range(epochs):
        grad_w = []
        for j in range(len(w)):
            grad_w.append(0.0)
        grad_b = 0.0
        for i in range(n):
            error = dot(X[i], w) + b - y[i]
            for j in range(len(w)):
                grad_w[j] = grad_w[j] + (2.0 / n) * error * X[i][j]
            grad_b = grad_b + (2.0 / n) * error
        for j in range(len(w)):
            w[j] = w[j] - lr * grad_w[j]
        b = b - lr * grad_b
    return [w, b]
