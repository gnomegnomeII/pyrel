public class Fib {
  static long fib(long n) {
    long m = n;
    if (m < 2) return m;
    return fib(m - 1) + fib(m - 2);
  }

  public static void main(String[] args) {
    long best = 0, r = 0;
    for (int rep = 0; rep < 5; rep++) {
      long t0 = System.nanoTime();
      r = fib(30);
      long d = System.nanoTime() - t0;
      if (rep == 0 || d < best) best = d;
    }
    System.out.println("result " + r);
    System.out.println("us " + (best / 1000));
  }
}
