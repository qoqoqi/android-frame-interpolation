package local.fg.control;

import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** One stretch of interpolation, from the start of the process to its end, for the diagnostics. Whoever copies those has left the game
 *  for the app, and with the game the interpolation is gone too: so what was seen is kept here, in words, until the next one. */
final class Session {
    /** Seconds after the start at which the layers are looked at, once: the answer costs SurfaceFlinger about 10 ms (Duo) to 30 ms (Nova). */
    static final int LOOK = 20;

    final long start;
    long end;
    String screen = "", window = "", layers = "", counts = "", why = "", working = "", black = "";
    int seconds, rested, low = Integer.MAX_VALUE;
    long in, out;

    Session(long now) {
        start = now;
    }

    /** "FPS <in> <out>", once a second; with " rest" at its end while the picture goes through as it is, which says nothing about the speed. */
    void rate(String line) {
        final String[] f = line.split(" ");
        try {
            final int i = Integer.parseInt(f[1]), o = Integer.parseInt(f[2]);
            if (f.length > 3) {
                ++rested;
                return;
            }
            if (i < 15) return;  // a menu or a still picture says nothing about the speed either
            ++seconds;
            in += i;
            out += o;
            low = Math.min(low, o);
        } catch (RuntimeException ignored) {  // not a line of ours
        }
    }

    /** "window: <w>x<h>, turned <degrees> of <what the system wants>", from the engine whenever it opens its window. */
    void window(String line) {
        final Matcher m = Pattern.compile("window: (\\d+x\\d+), turned (\\d+) of (\\d+)").matcher(line);
        if (!m.matches()) return;
        window = "보간 그림: " + m.group(1) + (m.group(2).equals("0") ? m.group(3).equals("1") ? ", 돌릴 필요 없음" : ", 돌리지 않음(" + m.group(3) + ")" : ", 미리 " + m.group(2) + "° 돌림");
    }

    /** The five-second statistics; only those of real work are worth keeping. */
    void stat(String line) {
        if (line.contains(" rest=0 ")) working = line;
    }

    /** "BLACK <times so far>": the copy of the screen turned all black, which a fade in the game does as well. */
    void black(String line) {
        black = "검은 복사본: " + line.substring(6) + "번";
    }

    /** How the picture lies on the panel. `turn` and `mounted` count quarter turns. */
    static String screen(int w, int h, int panelW, int panelH, int turn, int mounted, float hz) {
        return w + "x" + h + ", 패널 " + panelW + "x" + panelH + (w * (long) panelH == h * (long) panelW ? " (그대로)" : " (눕혀 씀)")
                + ", 회전 " + turn * 90 + "°" + (mounted > 0 ? " 장착 " + mounted * 90 + "°" : "") + ", " + Math.round(hz) + "Hz";
    }

    /** From `dumpsys SurfaceFlinger --hwclayers`, or the full one, which older systems give instead: who puts the layers of the lit built-in screens together. */
    static String layers(String dump) {
        int device = 0, client = 0;
        boolean in = false;
        for (String l : dump.split("\n")) {
            if (l.matches("Display \\d+ .*HWC layers:.*")) in = !l.contains("(inactive)");
            else if (l.trim().isEmpty()) in = false;
            else if (in && l.matches(".*\\|\\s*(DEVICE|CURSOR|SOLID_COLOR)\\s*\\|.*")) ++device;
            else if (in && l.matches(".*\\|\\s*CLIENT\\s*\\|.*")) ++client;
        }
        return device + client == 0 ? "" : "층 " + (device + client) + "개 중 GPU 합성 " + client + "개";
    }

    /** From `dumpsys SurfaceFlinger --timestats -dump`, less what it had counted `before` for somebody else ("" if nobody asked). The share of GPU composition is left out: our own mirror always counts as that. */
    static String counts(String dump, String before) {
        final String total = since(dump, before, "totalFrames"), missed = since(dump, before, "missedFrames"), rates = since(dump, before, "refreshRateSwitches"), ways = since(dump, before, "compositionStrategyChanges");
        if (total.isEmpty() || total.equals("0")) return "";  // nobody counted
        return "화면 " + total + "장, 놓침 " + missed + ", 주사율 바뀜 " + rates + "번" + (ways.isEmpty() ? "" : ", 합성 방식 바뀜 " + ways + "번");
    }

    private static String since(String dump, String before, String name) {
        final String now = number(dump, name), was = number(before, name);
        if (now.isEmpty() || was.isEmpty()) return now;
        final long d = Long.parseLong(now) - Long.parseLong(was);
        return d < 0 ? now : "" + d;  // cleared by somebody in between
    }

    private static String number(String text, String name) {
        final Matcher m = Pattern.compile("^" + name + " = (\\d+)", Pattern.MULTILINE).matcher(text);
        return m.find() ? m.group(1) : "";
    }

    String text(long now) {
        final long s = ((end == 0 ? now : end) - start) / 1000;
        final StringBuilder b = new StringBuilder(end == 0 ? "지금 보간: " : "지난 보간: ").append(s / 60).append("분 ").append(s % 60).append("초");
        if (end != 0) b.append(", ").append((now - end) / 60000).append("분 전에 끝남");
        if (seconds > 0) b.append(String.format(Locale.ROOT, ", 평균 %d → %dfps (가장 낮을 때 %d)", Math.round((double) in / seconds), Math.round((double) out / seconds), low));
        if (rested > 0) b.append(", 쉰 시간 ").append(rested).append("초");
        if (!why.isEmpty()) b.append("\n멈춘 까닭: ").append(why);
        for (String l : new String[]{screen.isEmpty() ? "" : "보간 화면: " + screen, window, layers, counts, black, working}) if (!l.isEmpty()) b.append('\n').append(l);
        return b.toString();
    }
}
