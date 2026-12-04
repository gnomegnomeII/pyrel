import java.util.Arrays;

public class Sort {
  public static void main(String[] args) {
    int n = 200000;
    int[] xs = new int[n];
    for (int i = 0; i < n; i++) xs[i] = (int) (((long) i * 2654435761L) % 1000003L);
    long best = 0;
    int lo = 0, hi = 0;
    for (int rep = 0; rep < 5; rep++) {
      int[] work = xs.clone();
      long t0 = System.nanoTime();
      Arrays.sort(work);
      long d = System.nanoTime() - t0;
      lo = work[0];
      hi = work[n - 1];
      if (rep == 0 || d < best) best = d;
    }
    System.out.println("result " + lo + " " + hi);
    System.out.println("us " + (best / 1000));
  }
}
