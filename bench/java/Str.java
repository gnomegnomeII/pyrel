public class Str {
  public static void main(String[] args) {
    int n = 10000;
    long best = 0;
    int last = 0;
    for (int rep = 0; rep < 5; rep++) {
      long t0 = System.nanoTime();
      String s = "";
      for (int i = 0; i < n; i++) s = s + "ab";
      long d = System.nanoTime() - t0;
      last = s.length();
      if (rep == 0 || d < best) best = d;
    }
    System.out.println("result " + last);
    System.out.println("us " + (best / 1000));
  }
}
