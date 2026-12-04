public class Loop {
  public static void main(String[] args) {
    int n = 2000000;
    long best = 0, s = 0;
    for (int rep = 0; rep < 5; rep++) {
      long t0 = System.nanoTime();
      s = 0;
      for (long i = 0; i < n; i++) s = (s * 31 + i) % 1000003;
      long d = System.nanoTime() - t0;
      if (rep == 0 || d < best) best = d;
    }
    System.out.println("result " + s);
    System.out.println("us " + (best / 1000));
  }
}
