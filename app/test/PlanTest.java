package local.fg.control;

/** Prints the plans of every size given as <w>x<h>, the ordinary one and "dense", for ../build.py to compare with ../../motion/mplan.py. */
public class PlanTest {
    public static void main(String[] a) {
        for (String s : a) {
            final int x = s.indexOf('x'), w = Integer.parseInt(s.substring(0, x)), h = Integer.parseInt(s.substring(x + 1));
            for (boolean dense : new boolean[]{false, true}) System.out.println(java.util.Base64.getEncoder().encodeToString(Plan.fine(w, h, dense)));
        }
    }
}
