package local.fg.control;

import java.io.FileInputStream;
import java.math.BigInteger;
import java.net.Socket;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyStore;
import java.security.SecureRandom;
import java.security.cert.X509Certificate;

import javax.net.ssl.KeyManagerFactory;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

/**
 * The app's pairing client (Pairing, Spake2) against mock_pair_server, which uses BoringSSL like adbd. A desktop JDK
 * cannot export TLS keying material (Android does it with SSLSockets.exportKeyingMaterial), so the server writes its
 * export to a file and this reads it: everything after the handshake is the app's own code.
 *   java PairInterop <port> <code> <ekm file> <client.p12> <p12 password>
 * Prints SECRET (the client's private scalar, for Spake2Test's fixed vectors), then PAIRED <guid> or WRONG_CODE.
 */
public class PairInterop {
    public static void main(String[] a) throws Exception {
        final KeyStore ks = KeyStore.getInstance("PKCS12");
        try (FileInputStream f = new FileInputStream(a[3])) {
            ks.load(f, a[4].toCharArray());
        }
        final KeyManagerFactory kmf = KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm());
        kmf.init(ks, a[4].toCharArray());
        final X509TrustManager any = new X509TrustManager() {
            @Override public void checkClientTrusted(X509Certificate[] c, String t) { }
            @Override public void checkServerTrusted(X509Certificate[] c, String t) { }
            @Override public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
        };
        final SSLContext x = SSLContext.getInstance("TLSv1.3");
        x.init(kmf.getKeyManagers(), new TrustManager[]{any}, new SecureRandom());
        final Socket plain = new Socket("127.0.0.1", Integer.parseInt(a[0]));
        final SSLSocket s = (SSLSocket) x.getSocketFactory().createSocket(plain, "127.0.0.1", plain.getPort(), true);
        s.startHandshake();
        final Path ekmFile = Path.of(a[2]);
        for (int i = 0; i < 100 && !(Files.exists(ekmFile) && Files.size(ekmFile) >= 128); ++i) Thread.sleep(50);
        final byte[] ekm = Spake2.hex(Files.readString(ekmFile).trim());
        final byte[] r = new byte[32];
        new SecureRandom().nextBytes(r);
        final BigInteger secret = new BigInteger(1, r).mod(Spake2.L);
        System.out.println("SECRET " + secret.toString(16));
        try {
            final String guid = Pairing.run(s.getInputStream(), s.getOutputStream(), Pairing.password(a[1], ekm), "QUFBQQ== fg-control",
                    new Spake2(true, Pairing.CLIENT, Pairing.SERVER, secret));
            System.out.println("PAIRED " + guid);
        } catch (Pairing.WrongCode e) {
            System.out.println("WRONG_CODE");
        }
        s.close();
    }
}
