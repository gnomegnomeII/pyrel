import java.util.Arrays;

public class Latency {
  public static void main(String[] args) {
    int n = 200000;
    long s = 0;
    long[] d = new long[n];
    int k = 0;
    long prev = System.nanoTime();
    for (int i = 0; i < n; i++) {
      s += i;
      long now = System.nanoTime();
      if (i > 1000) d[k++] = now - prev;
      prev = now;
    }
    long[] slice = Arrays.copyOf(d, k);
    Arrays.sort(slice);
    System.out.println("sum " + s);
    System.out.println("samples " + k);
    System.out.println("p50 ns " + slice[k / 2]);
    System.out.println("p99 ns " + slice[(k * 99) / 100]);
    System.out.println("max ns " + slice[k - 1]);
  }
}
