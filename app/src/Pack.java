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
import java.util.Arrays;
import java.util.Map;
import java.util.TreeMap;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * An engine that takes the place of the one in the app: everything the interpolation runs on (native library, shaders, Live, the plans and the rules of the options) in one
 * file, without a new app. docs/ENGINE_PACK.md has the format and the contract.
 *
 * It runs with the rights of the adb shell, so nothing of it is used before the signature fits: that of the key that signed this
 * app, or, where the user allows it, of somebody who built an engine of their own (any(), docs/CUSTOM_ENGINE.md).
 * No Android here, so PackTest checks it on a PC.
 */
final class Pack {
    /** What the broker and the engine agree on. Raise it when either side could not work with an older other one. */
    static final int API = 2;
    static final int MAX = 16 * 1024 * 1024;
    static final byte[] MAGIC = "FGE1".getBytes(StandardCharsets.US_ASCII);
    static final byte[] TAIL = "FGED".getBytes(StandardCharsets.US_ASCII);
    /** Signed in front of the content, so that nothing else ever signed with the key passes for an engine. */
    static final byte[] PURPOSE = "frame interpolation engine 1\n".getBytes(StandardCharsets.US_ASCII);

    final byte[] file;  // the signed engine, as the helper gets it
    byte[] dll;  // the whole file it came in
    final String id;    // of the content: tells one from another
    final String name;
    final int number;   // of the engine: an app has one of its own and takes no older one
    final String korean, english;  // what it is for
    final Choices choices;  // what it can be told
    /** Of an engine that is not signed with the key of this app: the fingerprint of the key it is signed with; else "". */
    final String maker;
    /** That key itself, or null. */
    final byte[] key;
    /** The files by name; ENGINE holds the classes and can be a CLASSPATH as it is. */
    final Map<String, byte[]> files = new TreeMap<>();
    static final String ENGINE = "engine.zip";
    /** The public key it was signed with, in base64. Only asked for when it is not the key of this app. */
    static final String MAKER = "maker.txt";

    private Pack(byte[] file, byte[] zip, byte[] digest, String maker, byte[] own) throws IOException {
        this.file = file;
        this.maker = maker;
        this.key = own;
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
        files.remove(MAKER);
        final byte[] about = files.remove("engine.txt");
        if (about == null || files.remove("classes.dex") == null || !files.containsKey("liblive.so")) throw bad("parts");
        files.put(ENGINE, zip);
        final Map<String, String> m = new TreeMap<>();
        final String said = new String(about, StandardCharsets.UTF_8);
        try {
            choices = Choices.parse(said);
        } catch (IllegalArgumentException e) {
            throw bad(e.getMessage());
        }
        for (String l : said.split("\n")) {
            final int s = l.indexOf(' ');
            if (s < 0) continue;
            final String k = l.substring(0, s), v = l.substring(s + 1).trim();
            if (k.matches("api|for|number|name|ko|en")) m.put(k, v);
        }
        name = m.getOrDefault("name", "");
        korean = m.getOrDefault("ko", "");
        english = m.getOrDefault("en", korean);
        if (!name.matches("[0-9A-Za-z._-]{1,40}")) throw bad("name");
        final int api;
        try {
            api = Integer.parseInt(m.getOrDefault("api", ""));
            number = Integer.parseInt(m.getOrDefault("number", ""));
        } catch (NumberFormatException e) {
            throw bad("api");
        }
        if (!m.getOrDefault("for", "").equals(Which.EDITION)) throw new IOException(t("다른 판의 엔진이라 쓸 수 없습니다.", "This engine is for another edition of the app."));
        if (api > API) throw new IOException(t("이 엔진은 더 새로운 앱이 필요합니다. 앱을 먼저 업데이트하세요.", "This engine needs a newer app. Update the app first."));
        if (api < API) throw new IOException(t("예전 앱에 맞춘 엔진이라 쓸 수 없습니다.", "This engine was made for an older app and cannot be used."));
    }

    private static IOException bad(String what) {
        return new IOException(t("엔진 파일의 내용이 잘못되었습니다", "The engine file is damaged") + " (" + what + ")");
    }

    /**
     * The engine in the one file for app and emulators. That is a library in form: the emulators read the shaders in it and never
     * look behind its last section, where the engine follows, then its length (four bytes) and the TAIL. An engine is given
     * out in no other form. Nothing here is trusted: open() checks the signature of what comes out.
     */
    static byte[] inside(byte[] file) throws IOException {
        if (file.length < 2 || file[0] != 'M' || file[1] != 'Z') throw new IOException(t("DLL 파일이 아닙니다. frame-interpolation.dll을 고르세요.", "This is not a DLL. Choose a frame-interpolation.dll."));
        final int end = file.length - 8;
        if (end < 2 || !Arrays.equals(Arrays.copyOfRange(file, end + 4, end + 8), TAIL))
            throw new IOException(t("이 DLL에는 앱에서 쓰는 엔진이 없습니다.", "This DLL has no engine for the app in it."));
        final int n = java.nio.ByteBuffer.wrap(file, end, 4).getInt();
        if (n <= 0 || n > end - 2) throw bad("length");
        return Arrays.copyOfRange(file, end - n, end);
    }

    /** Reads an engine signed with this key: the magic, the length of the signature (two bytes), the signature and a zip. */
    static Pack open(byte[] file, PublicKey key) throws IOException {
        return open(file, key, "", null);
    }

    /** As open(), but takes one of another maker, too, and says whose it is. Whether to use it is for the caller to ask. */
    static Pack any(byte[] file, PublicKey key) throws IOException {
        try {
            return open(file, key);
        } catch (Stranger e) {
            final byte[] c = maker(file);
            if (c == null) throw e;
            final PublicKey other = key(c);
            final StringBuilder h = new StringBuilder();
            try {
                for (byte b : MessageDigest.getInstance("SHA-256").digest(other.getEncoded())) h.append(String.format("%02x", b));
            } catch (GeneralSecurityException x) {
                throw e;
            }
            return open(file, other, h.toString(), c);
        }
    }

    /** The signature is of somebody else, or of nobody. */
    static final class Stranger extends IOException {
        private Stranger() {
            super(t("이 앱을 만든 사람의 서명이 아니라서 쓰지 않았습니다.", "Not used: it is not signed by the maker of this app."));
        }
    }

    /** Whose key it says it is signed with. Read before anything is checked, so it is only good for checking the signature. */
    private static byte[] maker(byte[] file) throws IOException {
        final int from = 6 + ((file[4] & 255) << 8 | file[5] & 255);
        try (ZipInputStream z = new ZipInputStream(new ByteArrayInputStream(file, from, file.length - from))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; )
                if (e.getName().equals(MAKER)) return java.util.Base64.getDecoder().decode(new String(read(z, 16384), StandardCharsets.US_ASCII).trim());
        } catch (IllegalArgumentException e) {  // no base64, or a name that is no text
            throw bad("maker");
        }
        return null;
    }

    private static Pack open(byte[] file, PublicKey key, String maker, byte[] own) throws IOException {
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
            throw new Stranger();
        }
        return new Pack(file, zip, digest, maker, own);
    }

    /** The key of this app, from the certificate the build put into it. */
    static PublicKey key(InputStream certificate) throws IOException {
        try {
            return CertificateFactory.getInstance("X.509").generateCertificate(certificate).getPublicKey();
        } catch (GeneralSecurityException e) {
            throw new IOException("certificate: " + e.getMessage());
        }
    }

    /** The key of another maker. */
    static PublicKey key(byte[] encoded) throws IOException {
        try {
            return java.security.KeyFactory.getInstance("RSA").generatePublic(new java.security.spec.X509EncodedKeySpec(encoded));
        } catch (GeneralSecurityException e) {
            throw bad("maker");
        }
    }

    static byte[] read(InputStream in, int max) throws IOException {
        final ByteArrayOutputStream b = new ByteArrayOutputStream();
        final byte[] part = new byte[65536];
        for (int n; (n = in.read(part)) > 0; b.write(part, 0, n)) if (b.size() + n > max) throw new IOException(t("파일이 너무 큽니다", "the file is too large"));
        return b.toByteArray();
    }
}
