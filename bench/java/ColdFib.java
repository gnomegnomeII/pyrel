public class ColdFib {
  static long fib(long n) { return n < 2 ? n : fib(n-1) + fib(n-2); }
  public static void main(String[] a) {
    long t0 = System.nanoTime();
    long r = fib(32);
    long d = System.nanoTime() - t0;
    System.out.println("result " + r);
    System.out.printf("us %.2f%n", d / 1000.0);
  }
}
