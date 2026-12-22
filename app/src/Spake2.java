package local.fg.control;

import java.math.BigInteger;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.security.SecureRandom;
import java.util.Arrays;

/**
 * SPAKE2 over edwards25519, exactly as BoringSSL's spake25519.c does it, because that is what adbd's wireless
 * debugging pairing speaks (packages/modules/adb pairing_auth). Written from that description, not copied:
 * - the private scalar is a random 64 bytes reduced mod l, times 8 (the cofactor);
 * - the password scalar is SHA-512(password) reduced mod l, with multiples of l added until it is a multiple of 8
 *   (BoringSSL's "password scalar hack", which changes nothing in the prime-order group);
 * - alice masks with M and unmasks with N, bob the other way round;
 * - the key is SHA-512 over both names, both messages, the shared point and SHA-512(password), each with an 8-byte
 *   little-endian length in front, alice's things first.
 * Plain BigInteger arithmetic: slow (a few ms) and not constant-time, which is fine for a one-time pairing on this
 * very device. Pure Java so that tools/test.sh can check it without Android.
 */
final class Spake2 {
    static final BigInteger P = BigInteger.ONE.shiftLeft(255).subtract(BigInteger.valueOf(19));
    static final BigInteger L = BigInteger.ONE.shiftLeft(252).add(new BigInteger("27742317777372353535851937790883648493"));
    private static final BigInteger D = BigInteger.valueOf(-121665).mod(P).multiply(BigInteger.valueOf(121666).modInverse(P)).mod(P);
    private static final BigInteger SQRT_M1 = BigInteger.valueOf(2).modPow(P.subtract(BigInteger.ONE).shiftRight(2), P);
    private static final BigInteger EIGHT = BigInteger.valueOf(8);

    static final Point G = Point.decode(hex("5866666666666666666666666666666666666666666666666666666666666666"));
    // From the comment in BoringSSL's spake25519.c: the first points that SHA-256 of "edwards25519 point generation seed (M)"
    // and "(N)", hashed again until one decodes, give. Spake2Test checks that the seeds still lead here.
    static final Point M = Point.decode(hex("5ada7e4bf6ddd9adb6626d32131c6b5c51a1e347a3478f53cfcf441b88eed12e"));
    static final Point N = Point.decode(hex("10e3df0ae37d8e7a99b5fe74b44672103dbddcbd06af680d71329a11693bc778"));

    private final boolean alice;
    private final byte[] me, them;
    private final BigInteger secret;
    private BigInteger password;
    private byte[] passwordHash, sent;

    Spake2(boolean alice, byte[] me, byte[] them, SecureRandom random) {
        this(alice, me, them, randomScalar(random));
    }

    /** `secret` is the private scalar before the cofactor: tests give it, everyone else lets the constructor above draw it. */
    Spake2(boolean alice, byte[] me, byte[] them, BigInteger secret) {
        this.alice = alice;
        this.me = me.clone();
        this.them = them.clone();
        this.secret = secret.mod(L).multiply(EIGHT);
    }

    private static BigInteger randomScalar(SecureRandom random) {
        final byte[] b = new byte[64];
        random.nextBytes(b);
        return little(b).mod(L);
    }

    /** The 32 bytes to send. Once. */
    byte[] message(byte[] pw) {
        if (sent != null) throw new IllegalStateException("message already made");
        passwordHash = sha512(pw);
        BigInteger s = little(passwordHash).mod(L);
        for (int bit = 0; bit < 3; ++bit) if (s.testBit(bit)) s = s.add(L.shiftLeft(bit));
        password = s;
        sent = G.times(secret).plus((alice ? M : N).times(password)).encode();
        return sent.clone();
    }

    /** The 64-byte key from the other side's message. Throws if that is not a point. */
    byte[] key(byte[] theirs) {
        if (sent == null) throw new IllegalStateException("message first");
        if (theirs.length != 32) throw new IllegalArgumentException("a message is 32 bytes");
        final Point q = Point.decode(theirs);
        if (q == null) throw new IllegalArgumentException("not a point");
        final byte[] shared = q.plus((alice ? N : M).times(password).negate()).times(secret).encode();
        final MessageDigest h = digest();
        if (alice) {
            put(h, me);
            put(h, them);
            put(h, sent);
            put(h, theirs);
        } else {
            put(h, them);
            put(h, me);
            put(h, theirs);
            put(h, sent);
        }
        put(h, shared);
        put(h, passwordHash);
        return h.digest();
    }

    private static void put(MessageDigest h, byte[] b) {
        h.update(ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(b.length).array());
        h.update(b);
    }

    private static MessageDigest digest() {
        try {
            return MessageDigest.getInstance("SHA-512");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }

    static byte[] sha512(byte[] b) {
        return digest().digest(b);
    }

    static BigInteger little(byte[] b) {
        final byte[] big = new byte[b.length + 1];
        for (int i = 0; i < b.length; ++i) big[b.length - i] = b[i];
        return new BigInteger(big);
    }

    static byte[] hex(String s) {
        final byte[] b = new byte[s.length() / 2];
        for (int i = 0; i < b.length; ++i) b[i] = (byte) Integer.parseInt(s.substring(2 * i, 2 * i + 2), 16);
        return b;
    }

    /** A point in extended coordinates (X:Y:Z:T), x = X/Z, y = Y/Z, xy = T/Z. */
    static final class Point {
        final BigInteger x, y, z, t;

        Point(BigInteger x, BigInteger y, BigInteger z, BigInteger t) {
            this.x = x;
            this.y = y;
            this.z = z;
            this.t = t;
        }

        static final Point ZERO = new Point(BigInteger.ZERO, BigInteger.ONE, BigInteger.ONE, BigInteger.ZERO);

        /** RFC 8032 5.1.3, but like BoringSSL a y of p or more is taken mod p rather than refused. Null if no x fits. */
        static Point decode(byte[] s) {
            if (s.length != 32) return null;
            final byte[] b = s.clone();
            final boolean sign = (b[31] & 0x80) != 0;
            b[31] &= 0x7f;
            final BigInteger y = little(b).mod(P);
            final BigInteger u = y.multiply(y).subtract(BigInteger.ONE).mod(P), v = D.multiply(y).multiply(y).add(BigInteger.ONE).mod(P);
            // x = u v^3 (u v^7)^((p-5)/8)
            final BigInteger v3 = v.modPow(BigInteger.valueOf(3), P);
            BigInteger x = u.multiply(v3).multiply(u.multiply(v3).multiply(v3).multiply(v).mod(P).modPow(P.subtract(BigInteger.valueOf(5)).shiftRight(3), P)).mod(P);
            final BigInteger check = v.multiply(x).multiply(x).mod(P);
            if (!check.equals(u)) {
                if (!check.equals(u.negate().mod(P))) return null;
                x = x.multiply(SQRT_M1).mod(P);
            }
            if (x.testBit(0) != sign) x = P.subtract(x).mod(P);
            return new Point(x, y, BigInteger.ONE, x.multiply(y).mod(P));
        }

        byte[] encode() {
            final BigInteger zi = z.modInverse(P), ax = x.multiply(zi).mod(P), ay = y.multiply(zi).mod(P);
            final byte[] big = ay.toByteArray(), out = new byte[32];
            for (int i = 0; i < 32 && i < big.length; ++i) out[i] = big[big.length - 1 - i];
            if (ax.testBit(0)) out[31] |= (byte) 0x80;
            return out;
        }

        /** Affine x and y, for tests. */
        BigInteger[] affine() {
            final BigInteger zi = z.modInverse(P);
            return new BigInteger[]{x.multiply(zi).mod(P), y.multiply(zi).mod(P)};
        }

        // add-2008-hwcd-3 for a = -1: complete, so it also doubles and takes the neutral point
        Point plus(Point o) {
            final BigInteger a = y.subtract(x).multiply(o.y.subtract(o.x)).mod(P);
            final BigInteger b = y.add(x).multiply(o.y.add(o.x)).mod(P);
            final BigInteger c = t.multiply(D).shiftLeft(1).multiply(o.t).mod(P);
            final BigInteger d = z.shiftLeft(1).multiply(o.z).mod(P);
            final BigInteger e = b.subtract(a), f = d.subtract(c), g = d.add(c), h = b.add(a);
            return new Point(e.multiply(f).mod(P), g.multiply(h).mod(P), f.multiply(g).mod(P), e.multiply(h).mod(P));
        }

        Point negate() {
            return new Point(x.negate().mod(P), y, z, t.negate().mod(P));
        }

        /** Any non-negative integer, not reduced: the small-order part of a point must come along exactly. */
        Point times(BigInteger k) {
            if (k.signum() < 0) throw new IllegalArgumentException();
            Point r = ZERO;
            for (int i = k.bitLength() - 1; i >= 0; --i) {
                r = r.plus(r);
                if (k.testBit(i)) r = r.plus(this);
            }
            return r;
        }

        boolean same(Point o) {
            return Arrays.equals(encode(), o.encode());
        }
    }
}
