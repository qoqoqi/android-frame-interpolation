package local.fg.control;

import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.SocketException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.SecureRandom;

import javax.crypto.AEADBadTagException;
import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * The client side of wireless debugging's "pair with pairing code", after the TLS handshake (packages/modules/adb
 * pairing_connection and pairing_auth):
 *  1. both send a SPAKE2 message; the password is the code followed by 64 bytes exported from the TLS session,
 *     so a code overheard elsewhere is no use on another connection;
 *  2. an AES-128-GCM key comes from the SPAKE2 key by HKDF-SHA256;
 *  3. both send their PeerInfo sealed with it: ours carries the public key the daemon is to trust from now on.
 * A wrong code shows as a PeerInfo that does not open. Pure Java, so that tools/test.sh can check it without Android.
 */
final class Pairing {
    static final byte[] CLIENT = "adb pair client\0".getBytes(StandardCharsets.US_ASCII), SERVER = "adb pair server\0".getBytes(StandardCharsets.US_ASCII);
    /** The label of the TLS keying material export, with the NUL that adb counts (sizeof of a C string). */
    static final String LABEL = "adb-label\0";
    static final int EXPORTED = 64, PEER_INFO = 8192, MAX_PAYLOAD = 2 * PEER_INFO;
    private static final int VERSION = 1, SPAKE2_MSG = 0, PEER_INFO_MSG = 1, RSA_PUB_KEY = 0;
    private static final byte[] INFO = "adb pairing_auth aes-128-gcm key".getBytes(StandardCharsets.US_ASCII);

    static final class WrongCode extends IOException {
        WrongCode() {
            super("wrong pairing code, or the pairing dialog was closed");
        }
    }

    private Pairing() {
    }

    /** The password: the code as typed, then the exported keying material. */
    static byte[] password(String code, byte[] exported) {
        final byte[] c = code.getBytes(StandardCharsets.UTF_8), all = new byte[c.length + exported.length];
        System.arraycopy(c, 0, all, 0, c.length);
        System.arraycopy(exported, 0, all, c.length, exported.length);
        return all;
    }

    /** `key`: our public key in adb's text form ("<base64> <name>"). Returns what the daemon said about itself (its GUID). */
    static String run(InputStream in, OutputStream out, byte[] password, String key, Spake2 spake) throws IOException {
        final DataInputStream from = new DataInputStream(in);
        send(out, SPAKE2_MSG, spake.message(password));
        final byte[] theirs = receive(from, SPAKE2_MSG);
        final byte[] material;
        try {
            material = spake.key(theirs);
        } catch (IllegalArgumentException e) {
            throw new IOException("bad SPAKE2 message: " + e.getMessage());
        }
        final byte[] aes = hkdf(material, INFO, 16);
        final byte[] mine = new byte[PEER_INFO], text = key.getBytes(StandardCharsets.UTF_8);
        if (text.length > PEER_INFO - 2) throw new IOException("key too long");
        mine[0] = RSA_PUB_KEY;
        System.arraycopy(text, 0, mine, 1, text.length);
        send(out, PEER_INFO_MSG, gcm(Cipher.ENCRYPT_MODE, aes, 0, mine));
        final byte[] sealed;
        try {
            sealed = receive(from, PEER_INFO_MSG);
        } catch (EOFException | SocketException e) {
            // The daemon cannot open our PeerInfo when the codes differ, and then just hangs up.
            throw new WrongCode();
        }
        final byte[] info = gcm(Cipher.DECRYPT_MODE, aes, 0, sealed);
        if (info.length != PEER_INFO) throw new IOException("bad PeerInfo size " + info.length);
        int n = 1;
        while (n < info.length && info[n] != 0) ++n;
        return new String(info, 1, n - 1, StandardCharsets.UTF_8);
    }

    static String run(InputStream in, OutputStream out, byte[] password, String key) throws IOException {
        return run(in, out, password, key, new Spake2(true, CLIENT, SERVER, new SecureRandom()));
    }

    private static void send(OutputStream out, int type, byte[] payload) throws IOException {
        out.write(ByteBuffer.allocate(6 + payload.length).order(ByteOrder.BIG_ENDIAN).put((byte) VERSION).put((byte) type).putInt(payload.length).put(payload).array());
        out.flush();
    }

    private static byte[] receive(DataInputStream in, int type) throws IOException {
        final byte[] h = new byte[6];
        in.readFully(h);
        final ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.BIG_ENDIAN);
        final int version = b.get(), got = b.get(), n = b.getInt();
        if (version != VERSION) throw new IOException("pairing version " + version);
        if (got != type) throw new IOException("expected message " + type + ", got " + got);
        if (n <= 0 || n > MAX_PAYLOAD) throw new IOException("bad pairing payload size " + n);
        final byte[] p = new byte[n];
        in.readFully(p);
        return p;
    }

    /** One message each way, so the sequence number (little-endian at the start of the 12-byte nonce) is 0 for both. */
    private static byte[] gcm(int mode, byte[] key, long sequence, byte[] data) throws IOException {
        final byte[] nonce = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN).putLong(sequence).array();
        try {
            final Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
            c.init(mode, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce));
            return c.doFinal(data);
        } catch (AEADBadTagException e) {
            throw new WrongCode();
        } catch (GeneralSecurityException e) {
            throw new IOException(e);
        }
    }

    /** RFC 5869 with no salt (HashLen zeros). */
    static byte[] hkdf(byte[] ikm, byte[] info, int length) {
        try {
            final Mac m = Mac.getInstance("HmacSHA256");
            m.init(new SecretKeySpec(new byte[32], "HmacSHA256"));
            final byte[] prk = m.doFinal(ikm);
            m.init(new SecretKeySpec(prk, "HmacSHA256"));
            final ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] t = new byte[0];
            for (int i = 1; out.size() < length; ++i) {
                m.update(t);
                m.update(info);
                m.update((byte) i);
                t = m.doFinal();
                out.write(t, 0, t.length);
            }
            final byte[] all = out.toByteArray(), r = new byte[length];
            System.arraycopy(all, 0, r, 0, length);
            return r;
        } catch (GeneralSecurityException e) {
            throw new IllegalStateException(e);
        }
    }
}
