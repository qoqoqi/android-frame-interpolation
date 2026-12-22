package local.fg.control;

/** Prints the plan of every size given as <w>x<h>, normal and light, with and without HUD protection and the GPU saver, then the finer one, for ../build.py to compare with ../../motion/mplan.py. */
public class PlanTest {
    public static void main(String[] a) {
        for (String s : a) {
            final int x = s.indexOf('x'), w = Integer.parseInt(s.substring(0, x)), h = Integer.parseInt(s.substring(x + 1));
            for (boolean save : new boolean[]{false, true})
                for (boolean hud : new boolean[]{false, true})
                    for (boolean light : new boolean[]{false, true}) System.out.println(java.util.Base64.getEncoder().encodeToString(Plan.build(w, h, light, hud, save)));
            System.out.println(java.util.Base64.getEncoder().encodeToString(Plan.fine(w, h)));
        }
    }
}
