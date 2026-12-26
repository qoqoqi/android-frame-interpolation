package local.fg.control;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.Signature;

/** SignPack <keystore> <password_file> <engine.zip> <out>: used by ../pack.py. Reads the result back the way the app does. Without the last two it prints the public key. */
public class SignPack {
    public static void main(String[] a) throws Exception {
        final char[] word = new String(Files.readAllBytes(Paths.get(a[1])), "UTF-8").trim().toCharArray();
        final KeyStore k = KeyStore.getInstance(new File(a[0]), word);
        if (a.length == 2) {
            System.out.println(java.util.Base64.getEncoder().encodeToString(k.getCertificate("fg").getPublicKey().getEncoded()));
            return;
        }
        final byte[] all = sign(Files.readAllBytes(Paths.get(a[2])), (PrivateKey) k.getKey("fg", word));
        final Pack p = Pack.open(all, Pack.key(new ByteArrayInputStream(k.getCertificate("fg").getEncoded())));
        // it must also say whose it is, for apps with another key
        final java.security.KeyPairGenerator g = java.security.KeyPairGenerator.getInstance("RSA");
        g.initialize(2048);
        final String maker = Pack.any(all, g.generateKeyPair().getPublic()).maker;
        Files.write(Paths.get(a[3]), all);
        System.out.println("engine " + p.name + " (" + p.id + "), api " + Pack.API + ", number " + p.number + ", " + p.choices.keys().size() + " choices, " + all.length / 1024 + " KiB");
        System.out.println("signature " + maker.substring(0, 16).replaceAll("(.{4})(?=.)", "$1 ") + " (what an app with another key shows)");
    }

    static byte[] sign(byte[] zip, PrivateKey key) throws Exception {
        final Signature s = Signature.getInstance("SHA256withRSA");
        s.initSign(key);
        s.update(Pack.PURPOSE);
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
}
