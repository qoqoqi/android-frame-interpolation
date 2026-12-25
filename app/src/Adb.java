package local.fg.control;

import android.Manifest;
import android.content.Context;
import android.net.ssl.SSLSockets;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.security.keystore.KeyProtection;
import android.util.Base64;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.Closeable;
import java.io.DataInputStream;
import java.io.File;
import java.io.IOException;
import java.io.OutputStream;
import java.math.BigInteger;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyFactory;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.Principal;
import java.security.PrivateKey;
import java.security.PublicKey;
import java.security.SecureRandom;
import java.security.Signature;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.security.interfaces.RSAPrivateCrtKey;
import java.security.interfaces.RSAPublicKey;
import java.security.spec.PKCS8EncodedKeySpec;
import java.security.spec.RSAPublicKeySpec;
import java.util.concurrent.atomic.AtomicInteger;

import javax.crypto.Cipher;
import javax.net.ssl.KeyManager;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509ExtendedKeyManager;
import javax.net.ssl.X509TrustManager;

/**
 * Just enough of an adb client to run one shell command on this very device.
 * The key is made once inside the Android keystore, which signs with it but never hands it out. The user approves it in the system's own dialog ("allow USB
 * debugging"); wireless debugging accepts approved keys too, over TLS, without asking again.
 */
final class Adb implements Closeable {
    private static final int CNXN = 0x4e584e43, AUTH = 0x48545541, STLS = 0x534c5453, OPEN = 0x4e45504f, OKAY = 0x59414b4f, WRTE = 0x45545257, CLSE = 0x45534c43;
    private static final int VERSION = 0x01000001, TLS_VERSION = 0x01000000, MAX = 256 * 1024;

    private static final String KEY = "adb";
    // TLS pads by itself and has the keystore do the bare RSA step, hence DECRYPT and the missing padding
    private static final int USE = KeyProperties.PURPOSE_SIGN | KeyProperties.PURPOSE_DECRYPT;

    static final class Refused extends IOException {
        Refused(String s) {
            super(s);
        }
    }

    private Socket s;
    private DataInputStream in;
    private OutputStream out;
    private int cmd, arg0, arg1;
    private byte[] data;

    /** `ask`: the registration, where the key may bring up the system dialog. Otherwise only TLS will do. We never sign a token: the listener may only claim to be adb. */
    Adb(Context c, int port, boolean ask) throws Exception {
        final KeyStore.PrivateKeyEntry key = key(c);
        s = new Socket();
        try {
            s.connect(new InetSocketAddress("127.0.0.1", port), 3000);
            s.setSoTimeout(10000);
            streams();
            send(CNXN, VERSION, MAX, "host::\0".getBytes(StandardCharsets.UTF_8));
            boolean tls = false;
            final boolean registration = ask;  // ask itself is cleared once the key has been offered
            for (; ; ) {
                try {
                    read();
                } catch (java.io.EOFException | javax.net.ssl.SSLException e) {
                    // With TLS 1.3 our side of the handshake is done before the daemon has looked at our key: that it
                    // does not know the key shows here, as an alert or a closed connection.
                    if (!tls) throw e;
                    final Refused r = new Refused("the device does not know this app's key");
                    r.initCause(e);
                    throw r;
                }
                // Only the registration (USB, plain) may connect without TLS. The automatic path must not hand shell
                // commands to whatever local process happens to sit on the port we just checked.
                if (cmd == CNXN) {
                    if (!registration && !tls) throw new Refused("the listener did not ask for TLS");
                    return;
                }
                if (cmd == STLS) {
                    send(STLS, TLS_VERSION, 0, new byte[0]);
                    tls(key.getPrivateKey(), (X509Certificate) key.getCertificate());
                    tls = true;
                } else if (cmd == AUTH && arg0 == 1 && ask) {
                    send(AUTH, 3, 0, (publicKey(key) + "\0").getBytes(StandardCharsets.UTF_8));
                    s.setSoTimeout(120000);
                    ask = false;
                } else {
                    throw new Refused("the device does not know this app's key");
                }
            }
        } catch (Exception e) {
            close();
            throw e;
        }
    }

    /**
     * Wireless debugging's "pair with pairing code": tells the daemon on `port` to trust this app's key, proving it with
     * the code the user read off the system's own dialog and typed into this app. Nothing is run here; afterwards the
     * key opens a TLS connection like after the PC tool's registration. Returns the daemon's name for itself.
     */
    static String pair(Context c, int port, String code) throws Exception {
        final KeyStore.PrivateKeyEntry key = key(c);
        try (Adb a = new Adb()) {
            a.s.connect(new InetSocketAddress("127.0.0.1", port), 3000);
            a.s.setSoTimeout(20000);
            a.tls(key.getPrivateKey(), (X509Certificate) key.getCertificate());
            if (!SSLSockets.isSupportedSocket((SSLSocket) a.s)) throw new IOException("this TLS cannot export keying material");
            final byte[] exported = SSLSockets.exportKeyingMaterial((SSLSocket) a.s, Pairing.LABEL, null, Pairing.EXPORTED);
            return Pairing.run(a.in, a.out, Pairing.password(code, exported), publicKey(key));
        }
    }

    /** Whether wireless debugging listens there: it answers a greeting by asking for TLS. */
    static boolean listens(int port) {
        try (Adb a = new Adb()) {
            a.s.connect(new InetSocketAddress("127.0.0.1", port), 300);
            a.s.setSoTimeout(1000);
            a.streams();
            a.send(CNXN, VERSION, MAX, "host::\0".getBytes(StandardCharsets.UTF_8));
            a.read();
            return a.cmd == STLS;
        } catch (IOException e) {
            return false;
        }
    }

    /**
     * Looks through the ports the system hands out, for devices that do not announce wireless debugging or do not let us hear it.
     * Nearly all of them refuse at once. 0 if it is not there.
     */
    static int scan() throws InterruptedException {
        final AtomicInteger next = new AtomicInteger(32768), hit = new AtomicInteger();
        // A local process that accepts and then stays silent costs a second per port; without a deadline the whole
        // range could take minutes, with wireless debugging left on meanwhile.
        final long deadline = System.nanoTime() + 5_000_000_000L;
        final Thread[] all = new Thread[4];
        for (int i = 0; i < all.length; ++i) {
            all[i] = new Thread(() -> {
                for (int p; hit.get() == 0 && System.nanoTime() < deadline && (p = next.getAndIncrement()) < 61000; ) if (listens(p)) hit.set(p);
            });
            all[i].setDaemon(true);  // a stuck probe must not keep the process (or this call) waiting
            all[i].start();
        }
        for (Thread t : all) t.join(Math.max(1, (deadline - System.nanoTime()) / 1_000_000));
        return hit.get();
    }

    /** Does with the key what TLS will do, to tell a key store that cannot from other failures. */
    static String tryKey(Context c) {
        try {
            final Cipher r = Cipher.getInstance("RSA/ECB/NoPadding");
            r.init(Cipher.ENCRYPT_MODE, key(c).getPrivateKey());
            final byte[] x = new byte[256];
            x[255] = 2;
            return r.doFinal(x).length == 256 ? "정상" : "길이가 다름";
        } catch (Exception e) {
            return Starter.chain(e);
        }
    }

    private Adb() {
        s = new Socket();
    }

    private int stream;

    /**
     * Every shell command this app ever sends. The connection only takes these, so no other part of the app can hand
     * the daemon a string of its own making: the key is used for starting the broker and nothing else. What is not
     * fixed text is the app's own path, which comes from the system and is quoted.
     */
    enum Cmd {
        /** For switching wireless debugging on after a reboot (Starter). */
        GRANT_SETTINGS,
        START_BROKER,
        /** The end of the broker's log, for the diagnostics. */
        BROKER_LOG,
        /** For the PC tool, which waits for one of these during its registration. */
        MARK_ENROLLED,
        MARK_REFUSED
    }

    static String command(Context c, Cmd k) {
        switch (k) {
            case GRANT_SETTINGS:
                return "pm grant " + Broker.PKG + " " + Manifest.permission.WRITE_SECURE_SETTINGS + " 2>&1";
            case START_BROKER:
                final String apk = Starter.quoted(c.getApplicationInfo().sourceDir);
                return "CLASSPATH=" + apk + " setsid app_process / --nice-name=" + Which.BROKER + " " + Which.CODE + ".Broker " + apk + " </dev/null >" + Broker.DIR + ".log 2>&1 & sleep 1";
            case BROKER_LOG:
                return "tail -n 8 " + Broker.DIR + ".log 2>&1; echo \"[프로세스 $(pidof " + Which.BROKER + ")]\"";
            case MARK_ENROLLED:
                return "touch " + Which.MARK + "enrolled";
            case MARK_REFUSED:
                return "touch " + Which.MARK + "refused";
        }
        throw new IllegalArgumentException();
    }

    /** Runs one of the commands above and returns what it printed. */
    String run(Context c, Cmd k) throws IOException {
        return shell(command(c, k));
    }

    private String shell(String command) throws IOException {
        s.setSoTimeout(20000);
        final int id = ++stream;  // the end of the command before may still arrive
        send(OPEN, id, 0, ("shell:" + command + "\0").getBytes(StandardCharsets.UTF_8));
        ByteArrayOutputStream all = new ByteArrayOutputStream();
        final long deadline = System.nanoTime() + 60_000_000_000L;  // the read timeout alone lets a slow sender drip forever
        for (; ; ) {
            if (System.nanoTime() > deadline) throw new IOException("shell command took too long");
            read();
            if (arg1 != id) continue;
            if (cmd == WRTE) {
                if (all.size() < 1_000_000) all.write(data, 0, Math.min(data.length, 1_000_000 - all.size()));  // keep draining, keep only the head
                send(OKAY, id, arg0, new byte[0]);
            } else if (cmd == CLSE) {
                if (arg0 != 0) send(CLSE, id, arg0, new byte[0]);
                return all.toString("UTF-8");
            }
        }
    }

    @Override
    public void close() {
        try {
            s.close();
        } catch (IOException ignored) {
        }
    }

    private void streams() throws IOException {
        in = new DataInputStream(s.getInputStream());
        out = s.getOutputStream();
    }

    private void send(int c, int a, int b, byte[] d) throws IOException {
        int sum = 0;
        for (byte x : d) sum += x & 255;
        out.write(ByteBuffer.allocate(24 + d.length).order(ByteOrder.LITTLE_ENDIAN).putInt(c).putInt(a).putInt(b).putInt(d.length).putInt(sum).putInt(~c).put(d).array());
        out.flush();
    }

    private void read() throws IOException {
        byte[] h = new byte[24];
        in.readFully(h);
        ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN);
        cmd = b.getInt();
        arg0 = b.getInt();
        arg1 = b.getInt();
        final int n = b.getInt();
        if (n < 0 || n > MAX) throw new IOException("bad adb message");
        data = new byte[n];
        in.readFully(data);
    }

    // ---- TLS: both ends are this device, and it is the daemon that checks who we are ----

    private void tls(PrivateKey key, X509Certificate cert) throws Exception {
        X509ExtendedKeyManager km = new X509ExtendedKeyManager() {
            @Override public String chooseClientAlias(String[] t, Principal[] i, Socket s) { return "fg"; }
            @Override public String[] getClientAliases(String t, Principal[] i) { return new String[]{"fg"}; }
            @Override public X509Certificate[] getCertificateChain(String a) { return new X509Certificate[]{cert}; }
            @Override public PrivateKey getPrivateKey(String a) { return key; }
            @Override public String chooseServerAlias(String t, Principal[] i, Socket s) { return null; }
            @Override public String[] getServerAliases(String t, Principal[] i) { return null; }
        };
        X509TrustManager any = new X509TrustManager() {
            @Override public void checkClientTrusted(X509Certificate[] c, String t) { }
            @Override public void checkServerTrusted(X509Certificate[] c, String t) { }
            @Override public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
        };
        SSLContext x = SSLContext.getInstance("TLSv1.3");
        x.init(new KeyManager[]{km}, new TrustManager[]{any}, new SecureRandom());
        SSLSocket t = (SSLSocket) x.getSocketFactory().createSocket(s, "127.0.0.1", s.getPort(), true);
        t.startHandshake();
        s = t;
        streams();
    }

    private static X509Certificate certificate(PrivateKey key, PublicKey pub) throws Exception {
        final byte[] alg = der(0x30, hex("06092a864886f70d01010b"), hex("0500"));  // sha256WithRSAEncryption
        final byte[] name = der(0x30, der(0x31, der(0x30, hex("0603550403"), der(0x0c, "fg".getBytes(StandardCharsets.UTF_8)))));
        final byte[] valid = der(0x30, der(0x17, "200101000000Z".getBytes(StandardCharsets.UTF_8)), der(0x18, "20991231235959Z".getBytes(StandardCharsets.UTF_8)));
        final byte[] body = der(0x30, hex("a003020102"), hex("020101"), alg, name, valid, name, pub.getEncoded());
        Signature g = Signature.getInstance("SHA256withRSA");
        g.initSign(key);
        g.update(body);
        final byte[] all = der(0x30, body, alg, der(0x03, new byte[1], g.sign()));
        return (X509Certificate) CertificateFactory.getInstance("X.509").generateCertificate(new ByteArrayInputStream(all));
    }

    private static byte[] der(int tag, byte[]... parts) {
        int n = 0;
        for (byte[] p : parts) n += p.length;
        ByteBuffer b = ByteBuffer.allocate(n + 4);
        b.put((byte) tag);
        if (n < 128) b.put((byte) n);
        else if (n < 256) b.put((byte) 0x81).put((byte) n);
        else b.put((byte) 0x82).putShort((short) n);
        for (byte[] p : parts) b.put(p);
        return java.util.Arrays.copyOf(b.array(), b.position());
    }

    private static byte[] hex(String s) {
        byte[] b = new byte[s.length() / 2];
        for (int i = 0; i < b.length; ++i) b[i] = (byte) Integer.parseInt(s.substring(2 * i, 2 * i + 2), 16);
        return b;
    }

    // ---- the key ----

    private static KeyStore store() throws Exception {
        KeyStore s = KeyStore.getInstance("AndroidKeyStore");
        s.load(null);
        return s;
    }

    /** The key with its certificate. Made when there is none. */
    private static synchronized KeyStore.PrivateKeyEntry key(Context c) throws Exception {
        final KeyStore s = store();
        final File old = new File(c.getFilesDir(), "adbkey");  // up to 0.4 it was a file: move it, so that nobody has to register again
        if (old.exists()) {
            final PrivateKey k = KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(Files.readAllBytes(old.toPath())));
            final RSAPrivateCrtKey r = (RSAPrivateCrtKey) k;
            final PublicKey pub = KeyFactory.getInstance("RSA").generatePublic(new RSAPublicKeySpec(r.getModulus(), r.getPublicExponent()));
            s.setEntry(KEY, new KeyStore.PrivateKeyEntry(k, new X509Certificate[]{certificate(k, pub)}), new KeyProtection.Builder(USE)
                    .setDigests(KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256).setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1, KeyProperties.SIGNATURE_PADDING_RSA_PSS)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).setRandomizedEncryptionRequired(false).build());
            if (!old.delete()) throw new IOException("cannot remove the old key file");
        }
        if (!s.containsAlias(KEY)) {
            KeyPairGenerator g = KeyPairGenerator.getInstance("RSA", "AndroidKeyStore");
            g.initialize(new KeyGenParameterSpec.Builder(KEY, USE).setKeySize(2048)
                    .setDigests(KeyProperties.DIGEST_NONE, KeyProperties.DIGEST_SHA256).setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1, KeyProperties.SIGNATURE_PADDING_RSA_PSS)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).setRandomizedEncryptionRequired(false).build());
            g.generateKeyPair();
        }
        return (KeyStore.PrivateKeyEntry) s.getEntry(KEY, null);
    }

    /** Whether this app still holds its key (kept when a registration is withdrawn, so registering again reuses the device's list entry). */
    static synchronized boolean hasKey() {
        try {
            return store().containsAlias(KEY);
        } catch (Exception e) {
            return false;
        }
    }

    /** What the device still lists as allowed is worth nothing without the key. */
    static synchronized void forget(Context c) throws Exception {
        new File(c.getFilesDir(), "adbkey").delete();
        store().deleteEntry(KEY);
    }

    /** Our key as the daemon lists it: adb's own format, then a name that shows in the system's lists. */
    private static String publicKey(KeyStore.PrivateKeyEntry key) {
        return text((RSAPublicKey) key.getCertificate().getPublicKey()) + " " + Which.KEY;
    }

    // adb's own format of a public key
    private static String text(RSAPublicKey k) {
        final BigInteger n = k.getModulus(), word = BigInteger.ONE.shiftLeft(32);
        ByteBuffer b = ByteBuffer.allocate(4 + 4 + 256 + 256 + 4).order(ByteOrder.LITTLE_ENDIAN);
        b.putInt(64).putInt(word.subtract(n.modInverse(word)).intValue());
        little(b, n);
        little(b, BigInteger.ONE.shiftLeft(4096).mod(n));
        b.putInt(k.getPublicExponent().intValue());
        return Base64.encodeToString(b.array(), Base64.NO_WRAP);
    }

    private static void little(ByteBuffer b, BigInteger v) {
        final byte[] x = v.toByteArray();
        for (int i = 0; i < 256; ++i) b.put(i < x.length ? x[x.length - 1 - i] : 0);
    }
}
