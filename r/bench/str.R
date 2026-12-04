s <- ""
for (i in 1:4000) {
  s <- paste0(s, "ab")
}
print(nchar(s))
