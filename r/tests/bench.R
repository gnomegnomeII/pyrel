s <- 0
for (i in 1:200000) {
  s <- s + i
}
print(s)

x <- 1:200000
print(sum(x * x))

m <- matrix(1:(120 * 120) %% 7, 120, 120)
print(sum(m %*% m))

fib <- function(n) {
  if (n < 2) return(n)
  fib(n - 1) + fib(n - 2)
}
print(fib(20))

s2 <- paste(rep("ab", 5000), collapse = "")
print(nchar(s2))

set.seed(42)
print(round(mean(runif(100000)), 4))
