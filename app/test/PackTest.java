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

    public static void main(String[] a) throws Exception {
        final KeyPairGenerator g = KeyPairGenerator.getInstance("RSA");
        g.initialize(3072);
        final KeyPair k = g.generateKeyPair(), other = g.generateKeyPair();
        final String ok = "api " + Pack.API + "\napp 42\nname 0.24-e1\nko 어두운 화면\nen dark screen\n" + new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(a[0])), "UTF-8") + "switch FG_NOTURN|lab|0|미리 돌리지 않기|Do not turn||\nswitch FG_LINEAR|lab|0|압축 끄기|No compression||\nlater something this app does not know\n";
        final String[] parts = {"classes.dex", "engine.txt", "liblive.so", "cut.spv"};
        final byte[] zip = zip(ok, parts), file = sign(zip, k, Pack.PURPOSE);
        final Pack p = Pack.open(file, k.getPublic());
        if (!p.name.equals("0.24-e1") || p.app != 42 || !p.korean.equals("어두운 화면") || !p.english.equals("dark screen") || !p.choices.keys().containsAll(java.util.Set.of("fine", "lead", "FG_NOTURN", "FG_LINEAR")) || p.id.length() != 16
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
        for (String[] r : new String[][]{{"api " + Pack.API, "api " + (Pack.API + 1)}, {"api " + Pack.API, "api " + (Pack.API - 1)}, {"api " + Pack.API, "api x"}, {"app 42\n", ""}, {"name 0.24-e1", "name a b"}, {"switch FG_NOTURN|", "switch FG-NOTURN|"}, {"|Do not turn", ""}, {"needs more fine", "needs more nothing"}, {"|lab|0|미리", "|lab|2|미리"}, {"switch FG_LINEAR", "switch fine"}})
            no(sign(zip(ok.replace(r[0], r[1]), parts), k, Pack.PURPOSE), k, r[1]);
        System.out.println("engine file: read, and " + refused + " bad ones refused ok");
    }
}
