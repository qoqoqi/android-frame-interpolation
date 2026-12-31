package local.fg.control;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.Signature;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** What Pack takes for an engine, and above all what it does not. */
public class PackTest {
    private static byte[] zip(String about, String... names) throws IOException {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (ZipOutputStream z = new ZipOutputStream(b)) {
            for (String n : names) {
                z.putNextEntry(new ZipEntry(n));
                z.write(n.equals("engine.txt") ? about.getBytes("UTF-8") : n.getBytes("UTF-8"));
                z.closeEntry();
            }
        }
        return b.toByteArray();
    }

    private static byte[] sign(byte[] zip, KeyPair k, byte[] purpose) throws Exception {
        final Signature s = Signature.getInstance("SHA256withRSA");
        s.initSign(k.getPrivate());
        s.update(purpose);
        s.update(zip);
        final byte[] g = s.sign();
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        b.write(Pack.MAGIC);
        b.write(g.length >> 8);
        b.write(g.length);
        b.write(g);
        b.write(zip);
        return b.toByteArray();
    }

    /** As pack.py does: whose it is goes in with the rest. */
    private static byte[] own(byte[] zip, KeyPair k, KeyPair signer) throws Exception {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        try (java.util.zip.ZipInputStream in = new java.util.zip.ZipInputStream(new java.io.ByteArrayInputStream(zip)); ZipOutputStream z = new ZipOutputStream(b)) {
            for (ZipEntry e; (e = in.getNextEntry()) != null; ) {
                z.putNextEntry(new ZipEntry(e.getName()));
                z.write(in.readAllBytes());
                z.closeEntry();
            }
            z.putNextEntry(new ZipEntry(Pack.MAKER));
            z.write(k == null ? "?".getBytes() : java.util.Base64.getEncoder().encode(k.getPublic().getEncoded()));
            z.closeEntry();
        }
        return sign(b.toByteArray(), signer, Pack.PURPOSE);
    }

    private static void noAny(byte[] file, KeyPair ours, String what) {
        try {
            Pack.any(file, ours.getPublic());
        } catch (IOException e) {
            ++refused;
            return;
        }
        throw new AssertionError("taken: " + what);
    }

    private static int refused;

    private static void no(byte[] file, KeyPair k, String what) {
        try {
            Pack.open(file, k.getPublic());
        } catch (IOException e) {
            ++refused;
            return;
        }
        throw new AssertionError("taken: " + what);
    }

    private static void noInside(byte[] dll, KeyPair k, String what) {
        final byte[] got;
        try {
            got = Pack.inside(dll);
        } catch (IOException e) {
            ++refused;
            return;
        }
        no(got, k, what);
    }

    public static void main(String[] a) throws Exception {
        final KeyPairGenerator g = KeyPairGenerator.getInstance("RSA");
        g.initialize(3072);
        final KeyPair k = g.generateKeyPair(), other = g.generateKeyPair();
        final String ok = "api " + Pack.API + "\nname 0.24-e1\nko 어두운 화면\nen dark screen\n" + new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[0])), "UTF-8") + "switch FG_NOTURN|lab|0|미리 돌리지 않기|Do not turn||\nswitch FG_LINEAR|lab|0|압축 끄기|No compression||\nlater something this app does not know\n";
        final int number = Integer.parseInt(ok.replaceAll("(?s).*\nnumber (\\d+)\r?\n.*", "$1"));
        final String[] parts = {"classes.dex", "engine.txt", "liblive.so", "cut.spv"};
        final byte[] zip = zip(ok, parts), file = sign(zip, k, Pack.PURPOSE);
        final Pack p = Pack.open(file, k.getPublic());
        if (!p.name.equals("0.24-e1") || p.number != number || !p.korean.equals("어두운 화면") || !p.english.equals("dark screen") || !p.choices.keys().containsAll(java.util.Set.of("small", "lead", "FG_NOTURN", "FG_LINEAR")) || p.id.length() != 16
                || !p.files.keySet().toString().equals("[cut.spv, engine.zip, liblive.so]") || p.files.get(Pack.ENGINE).length != zip.length) throw new AssertionError("read wrong: " + p.files.keySet());
        no(file, other, "somebody else's signature");
        no(sign(zip, k, new byte[0]), k, "signed with the key, but not as an engine");
        for (int at : new int[]{0, 5, 100, file.length / 2, file.length - 1}) {
            final byte[] x = file.clone();
            x[at] ^= 1;
            no(x, k, "changed at " + at);
        }
        no(java.util.Arrays.copyOf(file, file.length - 1), k, "cut short");
        no(new byte[0], k, "nothing");
        no(java.util.Arrays.copyOf(file, 6), k, "only a head");
        for (String bad : new String[]{"../cut.spv", "a/cut.spv", "cut.sh", "Cut.spv", "engine.zip"}) no(sign(zip(ok, "classes.dex", "engine.txt", "liblive.so", bad), k, Pack.PURPOSE), k, bad);
        for (int miss = 0; miss < 3; ++miss) {
            final java.util.List<String> some = new java.util.ArrayList<>(java.util.Arrays.asList(parts));
            some.remove(miss);
            no(sign(zip(ok, some.toArray(new String[0])), k, Pack.PURPOSE), k, "without " + parts[miss]);
        }
        for (String[] r : new String[][]{{"api " + Pack.API, "api " + (Pack.API + 1)}, {"api " + Pack.API, "api " + (Pack.API - 1)}, {"api " + Pack.API, "api x"}, {"number " + number + "\n", ""}, {"for " + Which.EDITION, "for somebody"}, {"for " + Which.EDITION, ""}, {"name 0.24-e1", "name a b"}, {"switch FG_NOTURN|", "switch FG-NOTURN|"}, {"|Do not turn", ""}, {"mutes lead=low more", "mutes lead=low nothing"}, {"|lab|0|미리", "|lab|2|미리"}, {"switch FG_LINEAR", "switch small"}})
            no(sign(zip(ok.replace(r[0], r[1]), parts), k, Pack.PURPOSE), k, r[1]);
        // an engine of somebody else: only through any(), with whose it is, and only if that is the key it is signed with
        final byte[] theirs = own(zip, other, other), changed = theirs.clone();
        no(theirs, k, "somebody else's engine");
        final Pack t = Pack.any(theirs, k.getPublic()), ours = Pack.any(own(zip, k, k), k.getPublic());
        if (t.maker.length() != 64 || !t.files.keySet().equals(p.files.keySet()) || !ours.maker.isEmpty() || ours.key != null || !Pack.any(file, k.getPublic()).maker.isEmpty()
                || !Pack.open(theirs, Pack.key(t.key)).id.equals(t.id)) throw new AssertionError("whose it is");
        changed[theirs.length / 2] ^= 1;
        noAny(changed, k, "somebody else's engine, changed");
        noAny(own(zip, k, other), k, "said to be ours");
        noAny(own(zip, null, other), k, "nobody's");
        noAny(sign(zip, other, Pack.PURPOSE), k, "does not say whose");
        final byte[] shell = new byte[1024];
        shell[0] = 'M';
        shell[1] = 'Z';
        final byte[] dll = java.nio.ByteBuffer.allocate(shell.length + file.length + 8).put(shell).put(file).putInt(file.length).put(Pack.TAIL).array();
        if (!java.util.Arrays.equals(Pack.inside(dll), file)) throw new AssertionError("the engine in the library");
        for (int n : new int[]{0, -1, Integer.MIN_VALUE, Integer.MAX_VALUE, dll.length - 9, file.length + 1, file.length - 1}) {
            final byte[] x = dll.clone();
            java.nio.ByteBuffer.wrap(x).putInt(x.length - 8, n);
            noInside(x, k, "length " + n);
        }
        noInside(shell, k, "a library without an engine");
        noInside(file, k, "an engine without its library");
        noInside(new byte[]{'M', 'Z'}, k, "two bytes");
        noInside(java.util.Arrays.copyOf(dll, dll.length - 1), k, "a library cut short");
        final byte[] forged = dll.clone();
        forged[shell.length + file.length / 2] ^= 1;
        noInside(forged, k, "a changed engine in a library");
        System.out.println("engine file: read, and " + refused + " bad ones refused ok");
    }
}
