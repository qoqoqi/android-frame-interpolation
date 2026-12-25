package local.fg.control;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The execution plan for a screen of any size, made on the device. The same as ../../motion/mplan.py builds with its
 * defaults, or with LIGHT or SAVE, or its fine(); the build compares the two byte by byte (../test/PlanTest.java).
 */
final class Plan {
    private static final String[] KERNELS = {"luma", "half", "search", "search4", "search5", "search6", "search8", "median", "occl", "synth", "keep", "pack", "search4p", "cut", "hud_stroke", "hud_reduce", "hud_grow", "hud_synth", "hud_text", "look", "pack3", "pick1", "pick", "fixed", "mix", "mid"};
    private static final int LUMA = 0, HALF = 1, MEDIAN = 7, SYNTH = 9, KEEP = 10, PACK = 11, SEARCH = 12, CUT = 13, STROKE = 14, REDUCE = 15, GROW = 16, HUD_SYNTH = 17, TEXT = 18;
    private static final int SEARCH4 = 3, LOOK = 19, PACK3 = 20, PICK1 = 21, PICK = 22, FIXED = 23, MIX = 24, MID = 25;
    private static final int RGBA8 = 0, R16F = 1, RGBA16F = 2, LEVELS = 4, OP = 44;
    private static final int[] S = {8, 4, 4, 4};  // block size on each level, finest first

    private final List<int[]> images = new ArrayList<>(), ops = new ArrayList<>();

    static byte[] build(int w, int h, boolean light) {
        return build(w, h, light, false, false);
    }

    static byte[] build(int w, int h, boolean light, boolean hud, boolean save) {
        // the motion is searched at 640x360 for 1080p; larger screens get about the same, not more
        final int n = w * h > 3000000 ? 4 : 3;
        return new Plan().encode(w, h, light ? 2. / (3 * n) : 1. / n, light, hud && !light, save && !light);
    }

    /** The finer plan: fine() of mplan.py. */
    static byte[] fine(int w, int h) {
        return new Plan().encodeFine(w, h, w * h > 3000000 ? 4 : 3);
    }

    /** The size to work at instead of a screen of w x h: the display hardware draws the result larger. About 1080p for a tablet, 3/4 of a smaller screen. */
    static int[] smaller(int w, int h) {
        final double by = w * h > 3000000 ? 2 / 3. : 3 / 4.;
        return new int[]{2 * (int) Math.rint(w * by / 2), 2 * (int) Math.rint(h * by / 2)};
    }

    private int image(int format, int w, int h) {
        images.add(new int[]{format, w, h});
        return images.size() - 1;
    }

    private void run(int kernel, int w, int h, int[] tex, int out, boolean barrier, int[] i, double... f) {
        final int[] r = new int[OP];
        r[1] = kernel;
        r[2] = (w + 7) / 8;
        r[3] = (h + 7) / 8;
        System.arraycopy(tex, 0, r, 4, tex.length);
        r[8] = out;
        r[9] = barrier ? 1 : 0;
        r[10] = tex.length;
        System.arraycopy(i, 0, r, 12, i.length);
        for (int k = 0; k < f.length; ++k) r[28 + k] = Float.floatToRawIntBits((float) f[k]);
        ops.add(r);
    }

    private void mark(String name) {
        final int[] r = new int[OP];
        r[0] = 1;
        ByteBuffer.wrap(name(name)).order(ByteOrder.LITTLE_ENDIAN).asIntBuffer().get(r, 12, 8);
        ops.add(r);
    }

    private static byte[] name(String s) {
        return java.util.Arrays.copyOf(s.getBytes(StandardCharsets.US_ASCII), 32);
    }

    private static int blocks(int size, int level) {
        return (size + S[level] - 1) / S[level];
    }

    private byte[] encode(int W, int H, double scale, boolean light, boolean hud, boolean save) {
        final int a = image(RGBA8, W, H), b = image(RGBA8, W, H), out = image(RGBA8, W, H);
        final int[] w = new int[LEVELS], h = new int[LEVELS];
        w[0] = (int) Math.rint(W * scale);
        h[0] = (int) Math.rint(H * scale);
        for (int l = 1; l < LEVELS; ++l) {
            w[l] = Math.max(8, w[l - 1] / 2);
            h[l] = Math.max(8, h[l - 1] / 2);
        }
        final int[][] luma = new int[2][LEVELS];
        for (int k = 0; k < 2; ++k) for (int l = 0; l < LEVELS; ++l) luma[k][l] = image(R16F, w[l], h[l]);
        for (int k = 0; k < 2; ++k) run(LUMA, w[0], h[0], new int[]{k == 0 ? a : b}, luma[k][0], k == 1, new int[]{w[0], h[0], W, H, save && W * H <= 3000000 ? 1 : 0});
        for (int l = 1; l < LEVELS; ++l) for (int k = 0; k < 2; ++k) run(HALF, w[l], h[l], new int[]{luma[k][l - 1]}, luma[k][l], k == 1, new int[]{w[l], h[l]});
        final int[][] packed = new int[2][LEVELS];
        for (int k = 0; k < 2; ++k) for (int l = 0; l < LEVELS; ++l) packed[k][l] = image(RGBA8, w[l], h[l]);
        for (int l = 0; l < LEVELS; ++l) for (int k = 0; k < 2; ++k) run(PACK, w[l], h[l], new int[]{luma[k][l]}, packed[k][l], k == 1 && l == LEVELS - 1, new int[]{w[l], h[l]});
        mark("pyramid");

        final int fw = blocks(w[0], 0), fh = blocks(h[0], 0), history = image(RGBA16F, fw, fh);
        int v = -1;
        for (int l = LEVELS - 1; l >= 0; --l) {
            final int gw = blocks(w[l], l), gh = blocks(h[l], l);
            for (int phase = l == LEVELS - 1 ? -1 : 0; phase < (l == 0 ? 3 : 2); ++phase) {  // search (the coarsest level: near, far), median, refine
                if (phase == 1 && save && l > 0) continue;
                final int o = image(RGBA16F, gw, gh);
                if (phase == 1) {
                    run(MEDIAN, gw, gh, new int[]{v}, o, true, new int[]{gw, gh});
                } else {
                    final boolean fine = phase == 2, has = v >= 0, far = l == LEVELS - 1 && phase == 0, own = fine || far || !has;  // own: starts from a field of this level
                    final double ratio = fine || far ? 1 : .5, up = 1 << l;
                    run(SEARCH, gw, gh, new int[]{packed[0][l], packed[1][l], has ? v : packed[0][l], fine || far ? packed[0][l] : history}, o, true,
                            new int[]{gw, gh, w[l], h[l], own ? gw : blocks(w[l + 1], l + 1), own ? gh : blocks(h[l + 1], l + 1), has ? 1 : 0, fine ? 0 : 1, 4, own ? 0 : 4, !fine && save && l == 0 ? 0 : far ? 3 : 2, fine || far ? 0 : 1},
                            S[l], ratio * S[l] / (own ? S[l] : S[l + 1]), 1 / ratio, 4, -1, 1, fine ? 0 : .004, fine ? 0 : .006, fine ? .5 : far ? 4 : 1, 1 / up, up / (S[0] * fw), up / (S[0] * fh), 2, .01, fine ? 0 : 15, fine ? 0 : .25);
                }
                v = o;
            }
        }
        mark("motion");
        final int cut = image(RGBA16F, fw, fh);
        // One 8x8 workgroup per row of the motion grid.
        run(CUT, 8, 8 * fh, new int[]{v, luma[0][0], luma[1][0]}, cut, true, new int[]{20, 12, fw, fh, S[0]}, save ? .045 : .05, .2);
        mark("occlusion");
        int mask = cut;
        double maskX = 1, maskY = 1;
        if (hud) {
            final int dw = (w[0] + 3) / 4, dh = (h[0] + 3) / 4;
            final int stroke = image(RGBA8, w[0], h[0]), reduced = image(RGBA8, dw, dh);
            mask = image(RGBA16F, dw, dh);
            final int text = image(RGBA16F, fw, fh);
            run(STROKE, w[0], h[0], new int[]{luma[0][0], luma[1][0], cut, v}, stroke, true, new int[]{w[0], h[0]}, w[0] / (double) (S[0] * fw), h[0] / (double) (S[0] * fh));
            run(REDUCE, dw, dh, new int[]{stroke}, reduced, true, new int[]{dw, dh});
            run(TEXT, fw, fh, new int[]{reduced, v}, text, true, new int[]{fw, fh}, S[0] / (4. * dw), S[0] / (4. * dh));
            run(GROW, dw, dh, new int[]{reduced, cut, text}, mask, true, new int[]{dw, dh},
                    4. * dw / (S[0] * fw), 4. * dh / (S[0] * fh));
            maskX = w[0] / (4. * dw);
            maskY = h[0] / (4. * dh);
        }
        run(hud ? HUD_SYNTH : SYNTH, W, H, new int[]{a, b, v, mask}, out, true, new int[]{W, H, 0, 1, 1, light ? 1 : 0},
                w[0] / (double) (S[0] * fw), h[0] / (double) (S[0] * fh), 1. / w[0], 1. / h[0], maskX, maskY, .06, .45, .4, 1e-3, 0, .1, 0, 2, .75, 1);
        mark("synthesis");
        run(KEEP, fw, fh, new int[]{v}, history, true, new int[]{fw, fh}, 0, 0, S[0]);
        mark("history");
        return bytes(W, H);
    }

    private byte[] encodeFine(int W, int H, int n) {
        final int a = image(RGBA8, W, H), b = image(RGBA8, W, H), out = image(RGBA8, W, H);
        final int[] w = new int[LEVELS], h = new int[LEVELS], gw = new int[LEVELS], gh = new int[LEVELS];
        w[0] = (int) Math.rint(W * (1. / (2 * n)));
        h[0] = (int) Math.rint(H * (1. / (2 * n)));
        for (int l = 0; l < LEVELS; ++l) {
            if (l > 0) {
                w[l] = Math.max(8, w[l - 1] / 2);
                h[l] = Math.max(8, h[l - 1] / 2);
            }
            gw[l] = (w[l] + 3) / 4;
            gh[l] = (h[l] + 3) / 4;
        }
        final int aw = (int) Math.rint(W / (double) n), ah = (int) Math.rint(H / (double) n);
        final int[][] luma = new int[2][LEVELS], packed = new int[2][LEVELS];
        for (int k = 0; k < 2; ++k) for (int l = 0; l < LEVELS; ++l) luma[k][l] = image(R16F, w[l], h[l]);
        final int history = image(RGBA16F, gw[0], gh[0]), field = images.size();  // the coarse search: a field per level, median, refinement
        for (int l = LEVELS - 1; l >= -1; --l) image(RGBA16F, gw[Math.min(l + 1, LEVELS - 1)], gh[Math.min(l + 1, LEVELS - 1)]);
        for (int k = 0; k < 2; ++k) image(RGBA16F, gw[0], gh[0]);
        final int cut = image(RGBA16F, gw[0], gh[0]);
        final int[] look = {image(RGBA8, aw, ah), image(RGBA8, aw, ah)};
        for (int k = 0; k < 2; ++k) run(LOOK, aw, ah, new int[]{k == 0 ? a : b}, look[k], k == 1, new int[]{aw, ah, W, H}, .8 * n / 3, 2. * n);
        for (int l = 0; l < LEVELS; ++l) for (int k = 0; k < 2; ++k) run(HALF, w[l], h[l], new int[]{l == 0 ? look[k] : luma[k][l - 1]}, luma[k][l], k == 1, new int[]{w[l], h[l]});
        mark("pyramid");
        for (int l = LEVELS - 2; l >= 0; --l) for (int k = 0; k < 2; ++k) {
            packed[k][l] = image(RGBA8, w[l], h[l]);
            run(PACK3, w[l], h[l], new int[]{luma[k][l]}, packed[k][l], k == 1 && l == 0, new int[]{w[l], h[l]});
        }
        packed[0][LEVELS - 1] = luma[0][LEVELS - 1];  // the coarsest level is a few cells only
        packed[1][LEVELS - 1] = luma[1][LEVELS - 1];
        int v = field;
        for (int l = LEVELS - 1; l >= 0; --l) for (int phase = l == LEVELS - 1 ? -1 : 0; phase < (l == 0 ? 3 : 1); ++phase) {  // search (the coarsest level: near, far), median, refine
            if (phase == 1) {
                run(MEDIAN, gw[0], gh[0], new int[]{v}, v + 1, true, new int[]{gw[0], gh[0]});
                ++v;
                continue;
            }
            final boolean fine = phase == 2, coarsest = l == LEVELS - 1, far = coarsest && phase == 0, has = !coarsest || far, own = fine || coarsest;
            final double ratio = fine || far ? 1 : .5, up = 1 << l;
            final int o = has ? v + 1 : v;
            run(coarsest ? SEARCH4 : SEARCH, gw[l], gh[l], new int[]{packed[0][l], packed[1][l], has ? v : packed[0][l], fine || far ? packed[0][l] : history}, o, true,
                    new int[]{gw[l], gh[l], w[l], h[l], own ? gw[l] : gw[l + 1], own ? gh[l] : gh[l + 1], has ? 1 : 0, fine ? 0 : 1, 4, own ? 0 : 4, far ? 3 : 2, fine || far ? 0 : 1},
                    4, ratio, 1 / ratio, l < 2 ? 3 : 4, -1, 1, fine ? 0 : .002, fine ? 0 : far ? .012 : .006, fine ? .5 : far ? 4 : 1, 1 / up, up / (4 * gw[0]), up / (4 * gh[0]), 2, .005, fine ? 0 : 15, fine ? 0 : .25);
            v = o;
        }
        mark("motion");
        run(CUT, 8, 8 * gh[0], new int[]{v, look[0], look[1]}, cut, true, new int[]{20, 12, gw[0], gh[0], 8}, .005, .3);  // see mplan.py fine()
        mark("occlusion");
        final int cw = (aw + 3) / 4, ch = (ah + 3) / 4;
        final int[] cells = new int[5], jump = {8, 4, 2, 1};
        for (int k = 0; k < cells.length; ++k) cells[k] = image(RGBA16F, cw, ch);
        final int calm = image(RGBA16F, cw, ch), still = image(RGBA16F, cw, ch), how = image(RGBA8, cw, ch), last = cells[4];  // last: still that of the pair before when PICK1 reads it
        run(PICK1, cw, ch, new int[]{look[0], look[1], v, last}, cells[0], true, new int[]{cw, ch, aw, ah, gw[0], gh[0]}, 4, 8, 2, .001);
        for (int k = 0; k < jump.length; ++k) {
            if (jump[k] == 1) run(MEDIAN, cw, ch, new int[]{cells[k]}, calm, true, new int[]{cw, ch});
            run(PICK, cw, ch, new int[]{look[0], look[1], jump[k] == 1 ? calm : cells[k]}, cells[k + 1], true, new int[]{cw, ch, aw, ah, cw, ch, jump[k]}, 4, 4, 1, .002, .03);
        }
        run(FIXED, cw, ch, new int[]{look[0], look[1], last}, still, true, new int[]{cw, ch, aw, ah, 2}, 4, .03, .25, .45, .4, 1, 2.5, .3);
        run(MIX, cw, ch, new int[]{last, still, cut}, how, true, new int[]{cw, ch}, 4, .4, .4, 1e-3);
        run(MID, W, H, new int[]{a, b, last, how}, out, true, new int[]{W, H}, aw / (4. * cw), ah / (4. * ch), 1. / aw, 1. / ah, .5);
        mark("synthesis");
        run(KEEP, gw[0], gh[0], new int[]{v}, history, true, new int[]{gw[0], gh[0]}, 0, 0, 4);
        mark("history");
        return bytes(W, H);
    }

    private byte[] bytes(int W, int H) {
        final ByteBuffer f = ByteBuffer.allocate(28 + 32 * KERNELS.length + 12 * images.size() + 4 * OP * ops.size()).order(ByteOrder.LITTLE_ENDIAN);
        f.put("FGI1".getBytes(StandardCharsets.US_ASCII));
        for (int x : new int[]{1, W, H, KERNELS.length, images.size(), ops.size()}) f.putInt(x);
        for (String k : KERNELS) f.put(name(k));
        for (int[] i : images) for (int x : i) f.putInt(x);
        for (int[] r : ops) for (int x : r) f.putInt(x);
        return f.array();
    }

    private Plan() {
    }
}
