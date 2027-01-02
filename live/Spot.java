import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Where the system shows the picture of a game on the main screen, read from its own lists. For the compositor tap (../root). */
final class Spot {
    float x, y, across = 1, down = 1;  // place on the screen, and pixels of the screen to one of the picture
    long buffer;  // the id of the buffer it showed, or 0: `layer` says which it is
    int layer;    // as the tap numbers layers where Android tells it nothing better (root/compose/tap.cpp): by their size

    /** The app has no window (any more). */
    static final class Gone extends IllegalStateException {
        Gone(String pkg) {
            super("no window of " + pkg);
        }
    }

    boolean samePlace(Spot o) {
        return x == o.x && y == o.y && across == o.across && down == o.down;
    }

    /** False with a secure window of the app. Throws if a window's flags cannot be verified.
     * A missing app is distinct from an unreadable or partial answer. */
    static boolean noSecureWindow(String windows, String pkg) {
        boolean window = false, mine = false, flags = false, own = false, incomplete = false, other = false;
        for (String l : windows.split("\n")) {
            if (l.startsWith("  Window #")) {
                incomplete |= mine && !flags;
                window = true;
                mine = l.contains(" " + pkg + "/") || l.contains(" " + pkg + "}");
                own |= mine;
                flags = false;
            } else if (window && l.trim().startsWith("fl=")) {
                final String value = l.trim().substring(3).trim();
                if (value.isEmpty()) continue;
                flags = true;
                if (mine && (" " + value + " ").contains(" SECURE ")) return false;
                if (!mine) other = true;
            }
        }
        if (own) {
            if (incomplete || (mine && !flags)) throw new IllegalStateException("cannot read window flags of " + pkg);
            return true;
        }
        // AOSP's named-window dump prints this when none match (or the command is not supported).
        // The watcher confirms it against an unfiltered list before letting an exit skip the retry budget.
        if (other || windows.trim().equals("Bad window command, or no windows match: " + pkg + "\nUse -h for help."))
            throw new Gone(pkg);
        throw new IllegalStateException("cannot read windows of " + pkg);
    }

    /** Only a possible departure is worth another dump. Failed confirmation counts against the retry budget. */
    static boolean confirmedGone(Exception cause, String pkg, java.util.concurrent.Callable<String> all) {
        if (!(cause instanceof Gone)) return false;
        final String windows;
        try {
            windows = all.call();
        } catch (Exception e) {
            return false;
        }
        return confirmedGone(windows, pkg);
    }

    /** Only an actual, unfiltered window list can confirm that a game's window has gone. */
    static boolean confirmedGone(String windows, String pkg) {
        // This field comes after the window list. A timeout may print a partial list even with exit code 0.
        if (!windows.contains("WINDOW MANAGER WINDOWS (dumpsys window windows)") || windows.contains("DUMP TIMEOUT")) return false;
        boolean complete = false;
        for (String l : windows.split("\n")) if (l.trim().startsWith("mTopFocusedDisplayId=")) complete = true;
        if (!complete) return false;
        try {
            noSecureWindow(windows, pkg);
        } catch (Gone e) {
            return true;
        } catch (IllegalStateException e) {
            return false;
        }
        return false;
    }

    /** `list`: dumpsys SurfaceFlinger. Only a shift and a scale are understood. */
    static Spot find(String list, String pkg) {
        final String[] l = list.split("\n");
        final boolean list15 = list.contains("\nComposition list");
        Spot s = list15 ? newer(l, "SurfaceView[" + pkg + "/") : older(l, pkg);
        // A NativeActivity has no SurfaceView: the game draws into the window itself. Any other window is the app's own menus.
        if (s == null && list15) s = newer(l, " " + pkg + "/android.app.NativeActivity#");
        if (s == null) throw new IllegalStateException("no picture of " + pkg + " on the main screen");
        if (!(s.across > 0 && s.down > 0)) throw new IllegalStateException("picture mirrored");
        return s;
    }

    /** The same, also when we cover the game, which Android 13 then leaves out of what it shows: where the layer is, it still
     * says. Not for the first look: an app in the background has such a layer too. */
    static Spot under(String list, String pkg) {
        final String own = "(SurfaceView[" + pkg + "/";
        if (list.contains("\nComposition list") || Pattern.compile("(?m)^  - Output Layer .*" + Pattern.quote(own)).matcher(list).find()) return find(list, pkg);
        final String[] l = list.split("\n");
        final Pattern row = Pattern.compile("^ *(-?[0-9.]+) +(-?[0-9.]+) +(-?[0-9.]+) *$");
        Spot s = null;
        for (int i = 0; i + 2 < l.length; ++i) {
            if (!l[i].startsWith("* Layer ") || !l[i].contains(own) || l[i].contains("(Mirror)")) continue;
            if (!l[i + 1].contains("geomLayerTransform (ROT_0)")) throw new IllegalStateException("picture turned: " + l[i + 1].trim());
            s = new Spot();
            final Matcher a = row.matcher(l[i + 2]), b = i + 3 < l.length ? row.matcher(l[i + 3]) : null;
            if (b == null || !a.find() || !b.find()) continue;  // (IDENTITY): no rows
            s.across = Float.parseFloat(a.group(1));
            s.x = Float.parseFloat(a.group(3));
            s.down = Float.parseFloat(b.group(2));
            s.y = Float.parseFloat(b.group(3));
        }
        if (s == null) throw new IllegalStateException("no layer of " + pkg);
        if (!(s.across > 0 && s.down > 0)) throw new IllegalStateException("picture mirrored");
        return s;
    }

    /** Whether the app draws into another layer than ours. We cover the game, and Android 13 then leaves it out of what it
     * shows, without even a size if it was covered from the start. The list of all layers still has the size of its buffer,
     * and that is how layers are told apart there. Throws if the app has none. */
    static boolean moved(String list, String pkg, java.util.function.BiPredicate<Long, Integer> ours) {
        if (list.contains("\nComposition list")) {
            final Spot s = find(list, pkg);
            return !ours.test(s.buffer, s.layer);
        }
        final Pattern buffer = Pattern.compile("activeBuffer=\\[ *([0-9]+)x *([0-9]+):");
        boolean mine = false, any = false;
        for (String l : list.split("\n")) {
            if (l.startsWith("+ ")) mine = l.contains("Layer (SurfaceView[" + pkg + "/");
            final Matcher m = mine ? buffer.matcher(l) : null;
            if (m == null || !m.find() || m.group(1).equals("0")) continue;
            any = true;
            if (ours.test(0L, Integer.parseInt(m.group(1)) << 16 | Integer.parseInt(m.group(2)))) return false;
        }
        if (!any) throw new IllegalStateException("no layer of " + pkg);
        return true;
    }

    // Android 15 and later. The first layer named so that has a buffer.
    private static Spot newer(String[] l, String name) {
        boolean list = false, main = false;
        for (int i = 0; i + 2 < l.length; ++i) {
            if (l[i].startsWith("Composition list")) list = true;
            else if (list && l[i].startsWith("LayerStack=")) main = l[i].trim().equals("LayerStack=0");
            else if (list && !l[i].isEmpty() && !l[i].startsWith(" ")) list = false;
            else if (list && main && l[i].startsWith("  Layer [") && l[i].contains(name)) {
                final Matcher id = Pattern.compile("buffer=([0-9]+)").matcher(l[i + 1]);
                if (!id.find() || id.group(1).equals("0")) continue;
                final Spot s = new Spot();
                s.buffer = Long.parseUnsignedLong(id.group(1));
                final int at = l[i + 2].indexOf("toDisplayTransform={");
                String t = at < 0 ? "" : l[i + 2].substring(at + 20, l[i + 2].indexOf('}', at));
                final String[] keys = {"tx=(-?[0-9.]+)", "ty=(-?[0-9.]+)", "scale x=(-?[0-9.]+) y=(-?[0-9.]+)"};
                for (int k = 0; k < 3; ++k) {
                    final Matcher m = Pattern.compile(keys[k]).matcher(t);
                    if (!m.find()) continue;
                    final float v = Float.parseFloat(m.group(1));
                    if (k == 0) s.x = v;
                    else if (k == 1) s.y = v;
                    else {
                        s.across = v;
                        s.down = Float.parseFloat(m.group(2));
                    }
                    t = t.substring(0, m.start()) + t.substring(m.end());
                }
                if (!t.trim().isEmpty()) throw new IllegalStateException("picture turned or skewed: " + l[i + 2].trim());
                return s;
            }
        }
        return null;
    }

    // Before: no ids, but the size of the buffer, and which part of it goes where. The largest one of the app.
    private static Spot older(String[] l, String pkg) {
        final Pattern place = Pattern.compile("displayFrame=\\[(-?[0-9]+) (-?[0-9]+) (-?[0-9]+) (-?[0-9]+)\\] sourceCrop=\\[([0-9.]+) ([0-9.]+) ([0-9.]+) ([0-9.]+)\\] bufferTransform=([0-9]+)");
        Spot best = null;
        long most = 0;
        for (int i = 0; i < l.length; ++i) {
            final String own = "(SurfaceView[" + pkg + "/";
            if (!l[i].startsWith("  - Output Layer ") || !l[i].contains(own)) continue;
            final String name = l[i].substring(l[i].indexOf(own)).trim();
            Matcher m = null;
            for (int k = i + 1; k < l.length && m == null && !l[k].startsWith("  - Output Layer "); ++k) {
                final Matcher t = place.matcher(l[k]);
                if (t.find()) m = t;
            }
            final int[] size = size(l, name);
            if (m == null || size == null || size[0] * (long) size[1] <= most) continue;
            final float[] v = new float[8];
            for (int k = 0; k < 8; ++k) v[k] = Float.parseFloat(m.group(k + 1));
            if (!m.group(9).equals("0")) throw new IllegalStateException("picture turned: " + m.group(9));
            final Spot s = new Spot();
            s.across = (v[2] - v[0]) / (v[6] - v[4]);
            s.down = (v[3] - v[1]) / (v[7] - v[5]);
            s.x = v[0] - v[4] * s.across;
            s.y = v[1] - v[5] * s.down;
            s.layer = size[0] << 16 | size[1];
            most = size[0] * (long) size[1];
            best = s;
        }
        return best;
    }

    private static int[] size(String[] l, String name) {
        final Pattern p = Pattern.compile("geomBufferSize=\\[0 0 ([0-9]+) ([0-9]+)\\]");
        for (int i = 0; i < l.length; ++i) {
            if (!l[i].startsWith("* Layer ") || !l[i].trim().endsWith(name)) continue;
            for (int k = i + 1; k < l.length && !l[k].startsWith("* Layer "); ++k) {
                final Matcher m = p.matcher(l[k]);
                if (m.find()) return new int[]{Integer.parseInt(m.group(1)), Integer.parseInt(m.group(2))};
            }
        }
        return null;
    }
}
