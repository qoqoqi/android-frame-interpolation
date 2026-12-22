package local.fg.control;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.math.BigInteger;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Spake2 and Pairing without a device. The fixed vectors come from one run of tools/pair_interop/run.sh: the app's
 * client against BoringSSL's own SPAKE2 (the mock adbd there also paired with the real `adb pair`).
 */
public class PairingTest {
    // client's private scalar, password (code "482913" + exported keying material), both messages, BoringSSL's key
    static final String SECRET = "af08d3dda363f5e95a2ee877b613aa9f3bbc61cf1bcb2751120c59d98051ed3";
    static final String PASSWORD = "3438323931339af7614bab034e85a7639277b61e42f56f9637db617c82dc4c6745d9ba9a8a28c93222b6f0669ca6e54610a10e79a2a2f3c2c700f61a0239d392862a28b8cf55";
    static final String CLIENT_MSG = "b1b051493162901987c56e6bcf354f19c5cf2054f77b06c312ea54fcf61e333d";
    static final String SERVER_MSG = "bd641fdb331ad287a094271f79e2c98bd48577bc835a2adbb2d3606c27671f79";
    static final String KEY = "f3000f4472f2c4dc5cff6fa0a290f222404c92053afc484c6903840260cf7e8a94ed4d20d81b306bc5a7cd842f7ab81c5885aa74f72fdb78a7b824c908cfe7fe";

    private static void is(Object got, Object want) {
        if (got == null ? want != null : !got.equals(want)) throw new AssertionError(got + " instead of " + want);
    }

    private static String hex(byte[] b) {
        final StringBuilder s = new StringBuilder();
        for (byte x : b) s.append(String.format("%02x", x & 255));
        return s.toString();
    }

    public static void main(String[] a) throws Exception {
        points();
        boringssl();
        bothWays();
        hkdf();
        wire();
        System.out.println("pairing ok");
    }

    /** M and N are what BoringSSL's comment says, and its Python recipe still leads to them. */
    static void points() throws Exception {
        is(Spake2.M.affine()[0].toString(), "31406539342727633121250288103050113562375374900226415211311216773867585644232");
        is(Spake2.M.affine()[1].toString(), "21177308356423958466833845032658859666296341766942662650232962324899758529114");
        is(Spake2.N.affine()[0].toString(), "49918732221787544735331783592030787422991506689877079631459872391322455579424");
        is(Spake2.N.affine()[1].toString(), "54629554431565467720832445949441049581317094546788069926228343916274969994000");
        for (String[] c : new String[][]{{"M", hex(Spake2.M.encode())}, {"N", hex(Spake2.N.encode())}}) {
            byte[] v = MessageDigest.getInstance("SHA-256").digest(("edwards25519 point generation seed (" + c[0] + ")").getBytes(StandardCharsets.US_ASCII));
            while (Spake2.Point.decode(v) == null) v = MessageDigest.getInstance("SHA-256").digest(v);
            is(hex(Spake2.Point.decode(v).encode()), c[1]);
        }
        // the base point has order l; M and N are just decoded hashes and need not be in that group, which is why
        // both scalars that touch them are multiples of 8
        is(Spake2.G.times(Spake2.L).same(Spake2.Point.ZERO), true);
        is(Spake2.M.times(Spake2.L.shiftLeft(3)).same(Spake2.Point.ZERO), true);
    }

    static void boringssl() {
        final Spake2 s = new Spake2(true, Pairing.CLIENT, Pairing.SERVER, new BigInteger(SECRET, 16));
        is(hex(s.message(Spake2.hex(PASSWORD))), CLIENT_MSG);
        is(hex(s.key(Spake2.hex(SERVER_MSG))), KEY);
    }

    /** Alice and bob agree with the right password and not with a wrong one, also for odd password hashes. */
    static void bothWays() {
        final SecureRandom r = new SecureRandom();
        for (int i = 0; i < 8; ++i) {
            final byte[] pw = ("12345" + i).getBytes(StandardCharsets.US_ASCII);
            final Spake2 alice = new Spake2(true, Pairing.CLIENT, Pairing.SERVER, r), bob = new Spake2(false, Pairing.SERVER, Pairing.CLIENT, r);
            final byte[] ma = alice.message(pw), mb = bob.message(pw);
            is(Arrays.equals(alice.key(mb), bob.key(ma)), true);
            final Spake2 eve = new Spake2(false, Pairing.SERVER, Pairing.CLIENT, r);
            final byte[] me = eve.message("654321".getBytes(StandardCharsets.US_ASCII));
            final Spake2 alice2 = new Spake2(true, Pairing.CLIENT, Pairing.SERVER, r);
            final byte[] ma2 = alice2.message(pw);
            is(Arrays.equals(alice2.key(me), eve.key(ma2)), false);
        }
        boolean refused = false;
        try {
            final Spake2 s = new Spake2(true, Pairing.CLIENT, Pairing.SERVER, r);
            s.message(new byte[1]);
            final byte[] notAPoint = new byte[32];
            notAPoint[0] = 2;  // y = 2 has no x
            s.key(notAPoint);
        } catch (IllegalArgumentException e) {
            refused = true;
        }
        is(refused, true);
    }

    /** RFC 5869 test case 3 (no salt, no info). */
    static void hkdf() {
        final byte[] ikm = new byte[22];
        Arrays.fill(ikm, (byte) 0x0b);
        is(hex(Pairing.hkdf(ikm, new byte[0], 42)), "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8");
    }

    /** The bytes on the wire: the daemon's side is played from the fixed vectors. */
    static void wire() throws Exception {
        final byte[] aes = Pairing.hkdf(Spake2.hex(KEY), "adb pairing_auth aes-128-gcm key".getBytes(StandardCharsets.US_ASCII), 16);
        final byte[] guid = new byte[Pairing.PEER_INFO];
        guid[0] = 1;
        System.arraycopy("adb-xyz".getBytes(StandardCharsets.US_ASCII), 0, guid, 1, 7);
        final ByteArrayOutputStream daemon = new ByteArrayOutputStream();
        frame(daemon, 0, Spake2.hex(SERVER_MSG));
        frame(daemon, 1, gcm(Cipher.ENCRYPT_MODE, aes, guid));
        final ByteArrayOutputStream sent = new ByteArrayOutputStream();
        final String said = Pairing.run(new ByteArrayInputStream(daemon.toByteArray()), sent, Spake2.hex(PASSWORD), "QUFBQQ== fg-control",
                new Spake2(true, Pairing.CLIENT, Pairing.SERVER, new BigInteger(SECRET, 16)));
        is(said, "adb-xyz");
        final DataInputStream in = new DataInputStream(new ByteArrayInputStream(sent.toByteArray()));
        is(hex(read(in, 0)), CLIENT_MSG);
        final byte[] info = gcm(Cipher.DECRYPT_MODE, aes, read(in, 1));
        is(info.length, Pairing.PEER_INFO);
        is(info[0], (byte) 0);
        is(new String(info, 1, "QUFBQQ== fg-control".length(), StandardCharsets.US_ASCII), "QUFBQQ== fg-control");
        is(info[1 + "QUFBQQ== fg-control".length()], (byte) 0);

        // a daemon that cannot open our PeerInfo hangs up: that is a wrong code
        final ByteArrayOutputStream hangsUp = new ByteArrayOutputStream();
        frame(hangsUp, 0, Spake2.hex(SERVER_MSG));
        boolean wrong = false;
        try {
            Pairing.run(new ByteArrayInputStream(hangsUp.toByteArray()), new ByteArrayOutputStream(), Spake2.hex(PASSWORD), "k",
                    new Spake2(true, Pairing.CLIENT, Pairing.SERVER, new BigInteger(SECRET, 16)));
        } catch (Pairing.WrongCode e) {
            wrong = true;
        }
        is(wrong, true);
    }

    private static void frame(ByteArrayOutputStream o, int type, byte[] p) {
        o.write(1);
        o.write(type);
        o.write(ByteBuffer.allocate(4).order(ByteOrder.BIG_ENDIAN).putInt(p.length).array(), 0, 4);
        o.write(p, 0, p.length);
    }

    private static byte[] read(DataInputStream in, int type) throws Exception {
        is(in.read(), 1);
        is(in.read(), type);
        final byte[] p = new byte[in.readInt()];
        in.readFully(p);
        return p;
    }

    private static byte[] gcm(int mode, byte[] key, byte[] data) throws Exception {
        final Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
        c.init(mode, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, new byte[12]));
        return c.doFinal(data);
    }
}
