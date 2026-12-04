n <- 3
a <- matrix(1:(n * n), n, n)
b <- matrix((1:(n * n)) %% 7, n, n)
c <- matrix(0, n, n)
for (i in 1:n) {
  for (j in 1:n) {
    s <- 0
    for (k in 1:n) {
      s <- s + a[i, k] * b[k, j]
    }
    c[i, j] <- s
  }
}
print(c)
print(sum(c))