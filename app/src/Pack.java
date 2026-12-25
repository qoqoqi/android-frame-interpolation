package local.fg.control;

import static local.fg.control.Lang.t;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.security.PublicKey;
import java.security.Signature;
import java.security.cert.CertificateFactory;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * A trial engine: everything the interpolation runs on (native library, shaders, Live, the plans and the rules of the options) in one
 * file that takes the place of what is in the app, without a new app. docs/ENGINE_PACK.md has the format and the contract.
 *
 * It runs with the rights of the adb shell, so nothing of it is looked at before the signature fits: only the key that signed
 * this app can make one. No Android here, so PackTest checks it on a PC.
 */
final class Pack {
    /** What the broker and the engine agree on. Raise it when either side could not work with an older other one. */
    static final int API = 1;
    static final int MAX = 16 * 1024 * 1024;
    static final byte[] MAGIC = "FGE1".getBytes(StandardCharsets.US_ASCII);
    /** Signed in front of the content, so that nothing else ever signed with the key passes for an engine. */
    static final byte[] PURPOSE = "frame interpolation engine 1\n".getBytes(StandardCharsets.US_ASCII);

    /** A switch only this engine has: an environment variable that is "1" when on. */
    static final class Try {
        final String key, korean, english;

        Try(String key, String korean, String english) {
            this.key = key;
            this.korean = korean;
            this.english = english;
        }
    }

    final byte[] file;
    final String id;    // of the content: tells one from another
    final String name;
    final int app;      // the version code of the app it was built beside
    final String korean, english;  // what it is for
    final List<Try> tries = new ArrayList<>();
    /** The files by name; ENGINE holds the classes and can be a CLASSPATH as it is. */
    final Map<String, byte[]> files = new TreeMap<>();
    static final String ENGINE = "engine.zip";

    private Pack(byte[] file, byte[] zip, byte[] digest) throws IOException {
        this.file = file;
        final StringBuilder h = new StringBuilder();
        for (int i = 0; i < 8; ++i) h.append(String.format("%02x", digest[i]));
        id = h.toString();
        long total = 0;
        try (ZipInputStream z = new ZipInputStream(new ByteArrayInputStream(zip))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                if (!e.getName().matches("[a-z0-9_]{1,40}\\.(spv|so|dex|txt)") || files.containsKey(e.getName())) throw bad(e.getName());
                final byte[] b = read(z, MAX);
                if ((total += b.length) > 2L * MAX) throw bad("size");
                files.put(e.getName(), b);
            }
        } catch (IllegalArgumentException e) {  // a name that is no text
            throw bad("name");
        }
        final byte[] about = files.remove("engine.txt");
        if (about == null || files.remove("classes.dex") == null || !files.containsKey("liblive.so")) throw bad("parts");
        files.put(ENGINE, zip);
        final Map<String, String> m = new TreeMap<>();
        for (String l : new String(about, StandardCharsets.UTF_8).split("\n")) {
            final int s = l.indexOf(' ');
            if (s < 0) continue;
            final String k = l.substring(0, s), v = l.substring(s + 1).trim();
            if (!k.equals("try")) m.put(k, v);
            else {
                final String[] x = v.split("\\|");
                if (x.length != 3 || !x[0].matches("FG_[A-Z0-9_]{1,40}")) throw bad("try");
                tries.add(new Try(x[0], x[1], x[2]));
            }
        }
        name = m.getOrDefault("name", "");
        korean = m.getOrDefault("ko", "");
        english = m.getOrDefault("en", korean);
        if (!name.matches("[0-9A-Za-z._-]{1,40}")) throw bad("name");
        final int api;
        try {
            api = Integer.parseInt(m.getOrDefault("api", ""));
            app = Integer.parseInt(m.getOrDefault("app", ""));
        } catch (NumberFormatException e) {
            throw bad("api");
        }
        if (api > API) throw new IOException(t("이 엔진은 더 새로운 앱이 필요합니다. 앱을 먼저 업데이트하세요.", "This engine needs a newer app. Update the app first."));
        if (api < API) throw new IOException(t("예전 앱에 맞춘 엔진이라 쓸 수 없습니다.", "This engine was made for an older app and cannot be used."));
    }

    private static IOException bad(String what) {
        return new IOException(t("엔진 파일의 내용이 잘못되었습니다", "The engine file is damaged") + " (" + what + ")");
    }

    /** Reads an engine file: the magic, the length of the signature (two bytes), the signature and a zip. */
    static Pack open(byte[] file, PublicKey key) throws IOException {
        final int n = file.length < 6 ? 0 : (file[4] & 255) << 8 | file[5] & 255;
        if (n == 0 || file.length > MAX || file.length <= 6 + n || !Arrays.equals(Arrays.copyOf(file, 4), MAGIC))
            throw new IOException(t("엔진 파일이 아닙니다.", "This is not an engine file."));
        final byte[] zip = Arrays.copyOfRange(file, 6 + n, file.length);
        final byte[] digest;
        try {
            final Signature s = Signature.getInstance("SHA256withRSA");
            s.initVerify(key);
            s.update(PURPOSE);
            s.update(zip);
            if (!s.verify(file, 6, n)) throw new GeneralSecurityException("signature");
            digest = MessageDigest.getInstance("SHA-256").digest(zip);
        } catch (GeneralSecurityException e) {
            throw new IOException(t("이 앱을 만든 사람의 서명이 아니라서 쓰지 않았습니다.", "Not used: it is not signed by the maker of this app."));
        }
        return new Pack(file, zip, digest);
    }

    /** The key of this app, from the certificate the build put into it. */
    static PublicKey key(InputStream certificate) throws IOException {
        try {
            return CertificateFactory.getInstance("X.509").generateCertificate(certificate).getPublicKey();
        } catch (GeneralSecurityException e) {
            throw new IOException("certificate: " + e.getMessage());
        }
    }

    static byte[] read(InputStream in, int max) throws IOException {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        final byte[] part = new byte[65536];
        for (int n; (n = in.read(part)) > 0; b.write(part, 0, n)) if (b.size() + n > max) throw new IOException(t("파일이 너무 큽니다", "the file is too large"));
        return b.toByteArray();
    }
}
