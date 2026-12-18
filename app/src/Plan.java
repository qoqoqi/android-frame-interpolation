package local.fg.control;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The execution plan for a screen of any size, made on the device. The same as ../../motion/mplan.py builds with its
 * defaults, or with LIGHT; the build compares the two byte by byte (../test/PlanTest.java).
 */
final class Plan {
    private static final String[] KERNELS = {"luma", "half", "search", "search4", "search5", "search6", "search8", "median", "occl", "synth", "keep", "pack", "search4p", "cut"};
    private static final int LUMA = 0, HALF = 1, MEDIAN = 7, OCCL = 8, SYNTH = 9, KEEP = 10, PACK = 11, SEARCH = 12, CUT = 13;
    private static final int RGBA8 = 0, R16F = 1, RGBA16F = 2, LEVELS = 4, OP = 44;
    private static final int[] S = {8, 4, 4, 4};  // block size on each level, finest first

    private final List<int[]> images = new ArrayList<>(), ops = new ArrayList<>();

    static byte[] build(int w, int h, boolean light) {
        return build(w, h, light, false);
    }

    static byte[] build(int w, int h, boolean light, boolean occlusion) {
        // the motion is searched at 640x360 for 1080p; larger screens get about the same, not more
        final int n = w * h > 3000000 ? 4 : 3;
        return new Plan().encode(w, h, light ? 2. / (3 * n) : 1. / n, occlusion && !light);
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

    private byte[] encode(int W, int H, double scale, boolean occlusion) {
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
        for (int k = 0; k < 2; ++k) run(LUMA, w[0], h[0], new int[]{k == 0 ? a : b}, luma[k][0], k == 1, new int[]{w[0], h[0], W, H});
        for (int l = 1; l < LEVELS; ++l) for (int k = 0; k < 2; ++k) run(HALF, w[l], h[l], new int[]{luma[k][l - 1]}, luma[k][l], k == 1, new int[]{w[l], h[l]});
        final int[][] packed = new int[2][LEVELS];
        for (int k = 0; k < 2; ++k) for (int l = 0; l < LEVELS; ++l) packed[k][l] = image(RGBA8, w[l], h[l]);
        for (int l = 0; l < LEVELS; ++l) for (int k = 0; k < 2; ++k) run(PACK, w[l], h[l], new int[]{luma[k][l]}, packed[k][l], k == 1 && l == LEVELS - 1, new int[]{w[l], h[l]});
        mark("pyramid");

        final int fw = blocks(w[0], 0), fh = blocks(h[0], 0), history = image(RGBA16F, fw, fh);
        int v = -1;
        for (int l = LEVELS - 1; l >= 0; --l) {
            final int gw = blocks(w[l], l), gh = blocks(h[l], l);
            for (int phase = 0; phase < (l == 0 ? 3 : 2); ++phase) {  // search, median, refine
                final int o = image(RGBA16F, gw, gh);
                if (phase == 1) {
                    run(MEDIAN, gw, gh, new int[]{v}, o, true, new int[]{gw, gh});
                } else {
                    final boolean fine = phase == 2, has = v >= 0, own = fine || !has;  // own: starts from a field of this level
                    final double ratio = fine ? 1 : .5, up = 1 << l;
                    run(SEARCH, gw, gh, new int[]{packed[0][l], packed[1][l], has ? v : packed[0][l], fine ? packed[0][l] : history}, o, true,
                            new int[]{gw, gh, w[l], h[l], own ? gw : blocks(w[l + 1], l + 1), own ? gh : blocks(h[l + 1], l + 1), has ? 1 : 0, fine ? 0 : 1, 4, own ? 0 : 4, 2, fine ? 0 : 1},
                            S[l], ratio * S[l] / (own ? S[l] : S[l + 1]), 1 / ratio, 4, -1, 1, fine ? 0 : .004, fine ? 0 : .006, fine ? .5 : 1, 1 / up, up / (S[0] * fw), up / (S[0] * fh), 2, .01, fine ? 0 : 15, fine ? 0 : .25);
                }
                v = o;
            }
        }
        mark("motion");
        final int cut = image(RGBA16F, 1, 1);
        run(CUT, 1, 1, new int[]{v}, cut, true, new int[]{20, 12}, .1, .5);
        int mask = cut;
        double ux = 1, uy = 1;
        if (occlusion) {
            // Separate A->B and B->A fields at half analysis resolution, sharing the packed pyramid.
            final int[] flow = {-1, -1};
            for (int l = LEVELS - 1; l >= 1; --l) {
                final int gw = (w[l] + 7) / 8, gh = (h[l] + 7) / 8;
                final boolean parent = l < LEVELS - 1;
                final int pw = parent ? (w[l + 1] + 7) / 8 : gw, ph = parent ? (h[l + 1] + 7) / 8 : gh;
                final double up = 1 << l;
                for (int k = 0; k < 2; ++k) {
                    final int src = packed[k][l], dst = image(RGBA16F, gw, gh);
                    run(SEARCH, gw, gh, new int[]{src, packed[1 - k][l], parent ? flow[k] : src, src}, dst, k == 1,
                            new int[]{gw, gh, w[l], h[l], pw, ph, parent ? 1 : 0, 1, 4, parent ? 4 : 0, 2, 0},
                            8, .5, 2, 4, 0, 1, .004, .006, 1, 1 / up, up / (8 * fw), up / (8 * fh), 2, .01, 15, .25);
                    flow[k] = dst;
                }
                for (int k = 0; k < 2; ++k) {
                    final int dst = image(RGBA16F, gw, gh);
                    run(MEDIAN, gw, gh, new int[]{flow[k]}, dst, k == 1, new int[]{gw, gh});
                    flow[k] = dst;
                }
            }
            final int gw = (w[1] + 7) / 8, gh = (h[1] + 7) / 8;
            mask = image(RGBA16F, gw, gh);
            run(OCCL, gw, gh, new int[]{flow[0], flow[1], cut}, mask, true, new int[]{gw, gh, 1}, 8, 1, 1);
            ux = w[1] / (8. * gw);
            uy = h[1] / (8. * gh);
        }
        mark("occlusion");
        run(SYNTH, W, H, new int[]{a, b, v, mask}, out, true, new int[]{W, H, occlusion ? 1 : 0, 1, 1},
                w[0] / (double) (S[0] * fw), h[0] / (double) (S[0] * fh), 1. / w[0], 1. / h[0], ux, uy, .06, .6, .4, 1e-3, 0, .1, 0, 2, .75);
        mark("synthesis");
        run(KEEP, fw, fh, new int[]{v}, history, true, new int[]{fw, fh}, 0, 0, S[0]);
        mark("history");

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
