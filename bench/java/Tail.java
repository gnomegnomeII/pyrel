import java.util.Arrays;

public class Tail {
  static long work(int n) {
    int[] xs = new int[n];
    for (int i = 0; i < n; i++) xs[i] = (i * 7) % 101;
    Arrays.sort(xs);
    long s = 0;
    for (int i = 0; i < n; i++) s += xs[i];
    return s;
  }

  public static void main(String[] args) {
    int ops = 20000, width = 200;
    long[] d = new long[ops];
    for (int i = 0; i < ops; i++) {
      long t0 = System.nanoTime();
      work(width);
      d[i] = System.nanoTime() - t0;
    }
    int skip = ops / 10;
    long[] s = Arrays.copyOfRange(d, skip, ops);
    int n = s.length;
    long total = 0;
    for (long v : s) total += v;
    Arrays.sort(s);
    System.out.println("mean_us " + (total / n) / 1000.0);
    System.out.println("p50_us " + s[n / 2] / 1000.0);
    System.out.println("p99_us " + s[(n * 99) / 100] / 1000.0);
    System.out.println("p999_us " + s[(n * 999) / 1000] / 1000.0);
    System.out.println("max_us " + s[n - 1] / 1000.0);
  }
}
