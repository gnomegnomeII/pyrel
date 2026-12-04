x <- c(1, 2, 3, 4, 5)
print(mean(x))
print(sd(x))
print(var(x))

m <- matrix(1:6, nrow = 2)
print(m)
print(t(m) %*% m)

s <- 0
for (i in 1:100) {
  s <- s + i
}
print(s)

f <- function(n) {
  if (n <= 1) return(1)
  n * f(n - 1)
}
print(f(6))

words <- c("alpha", "beta", "gamma")
print(toupper(words))
print(nchar(words))
print(paste(words, "x", sep = "-"))

v <- x[x > 2]
print(v)
print(sum(v))
print(length(v))

L <- list(a = 1, b = "two", c = c(3, 4))
print(L$a)
print(L[["b"]])
print(length(L))
