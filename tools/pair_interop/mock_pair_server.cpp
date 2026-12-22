// The server side of adb's "pair with pairing code", built on BoringSSL's own SPAKE2, TLS export, HKDF and AES-GCM, the
// way adbd does it (packages/modules/adb pairing_connection, pairing_auth). Used by tools/pair_interop/run.sh to check
// the app's Java client (app/src/Pairing.java, Spake2.java) against BoringSSL, and to check this server itself against
// the real `adb pair`. Not part of the app.
//
//   mock_pair_server <code> <port file> [<exported keying material file>]
// Listens on 127.0.0.1 (a free port, written to <port file>), takes one connection, prints what happened, exits 0 when
// paired, 2 for a wrong code, 1 for anything else.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <openssl/aead.h>
#include <openssl/bn.h>
#include <openssl/bytestring.h>
#include <openssl/curve25519.h>
#include <openssl/digest.h>
#include <openssl/evp.h>
#include <openssl/hkdf.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static const uint8_t kClientName[] = "adb pair client";
static const uint8_t kServerName[] = "adb pair server";
static const char kLabel[] = "adb-label";
static const uint8_t kInfo[] = "adb pairing_auth aes-128-gcm key";
static const size_t kPeerInfo = 8192;

static std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i) {
        snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
    }
    return s;
}

static bool readAll(SSL* ssl, uint8_t* p, size_t n) {
    while (n > 0) {
        int r = SSL_read(ssl, p, (int)n);
        if (r <= 0) return false;
        p += r;
        n -= r;
    }
    return true;
}

static bool send(SSL* ssl, uint8_t type, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> m = {1, type, 0, 0, 0, 0};
    uint32_t n = htonl((uint32_t)payload.size());
    memcpy(&m[2], &n, 4);
    m.insert(m.end(), payload.begin(), payload.end());
    return SSL_write(ssl, m.data(), (int)m.size()) == (int)m.size();
}

static bool receive(SSL* ssl, uint8_t type, std::vector<uint8_t>* out) {
    uint8_t h[6];
    if (!readAll(ssl, h, 6)) return false;
    uint32_t n;
    memcpy(&n, h + 2, 4);
    n = ntohl(n);
    if (h[0] != 1 || h[1] != type || n == 0 || n > 2 * kPeerInfo) {
        fprintf(stderr, "bad header %d %d %u\n", h[0], h[1], n);
        return false;
    }
    out->resize(n);
    return readAll(ssl, out->data(), n);
}

static bssl::UniquePtr<X509> selfSigned(EVP_PKEY* key) {
    bssl::UniquePtr<X509> x(X509_new());
    X509_set_version(x.get(), X509_VERSION_3);
    ASN1_INTEGER_set(X509_get_serialNumber(x.get()), 1);
    X509_gmtime_adj(X509_getm_notBefore(x.get()), 0);
    X509_gmtime_adj(X509_getm_notAfter(x.get()), 3600);
    X509_NAME* name = X509_get_subject_name(x.get());
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, (const uint8_t*)"mock adbd", -1, -1, 0);
    X509_set_issuer_name(x.get(), name);
    X509_set_pubkey(x.get(), key);
    X509_sign(x.get(), key, EVP_sha256());
    return x;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <code> <port file> [<ekm file>]\n", argv[0]);
        return 1;
    }
    const std::string code = argv[1];

    bssl::UniquePtr<RSA> rsa(RSA_new());
    bssl::UniquePtr<BIGNUM> e(BN_new());
    BN_set_word(e.get(), RSA_F4);
    RSA_generate_key_ex(rsa.get(), 2048, e.get(), nullptr);
    bssl::UniquePtr<EVP_PKEY> key(EVP_PKEY_new());
    EVP_PKEY_set1_RSA(key.get(), rsa.get());
    bssl::UniquePtr<X509> cert = selfSigned(key.get());

    bssl::UniquePtr<SSL_CTX> ctx(SSL_CTX_new(TLS_method()));
    SSL_CTX_set_min_proto_version(ctx.get(), TLS1_3_VERSION);
    SSL_CTX_set_max_proto_version(ctx.get(), TLS1_3_VERSION);
    SSL_CTX_use_certificate(ctx.get(), cert.get());
    SSL_CTX_use_PrivateKey(ctx.get(), key.get());
    // like adbd: a client certificate is required, but any will do; the code is what proves who it is
    SSL_CTX_set_custom_verify(ctx.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, [](SSL*, uint8_t*) { return ssl_verify_ok; });

    int s = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, (sockaddr*)&a, sizeof a) != 0 || listen(s, 1) != 0) return perror("listen"), 1;
    socklen_t al = sizeof a;
    getsockname(s, (sockaddr*)&a, &al);
    FILE* pf = fopen(argv[2], "w");
    fprintf(pf, "%d\n", ntohs(a.sin_port));
    fclose(pf);

    int c = accept(s, nullptr, nullptr);
    bssl::UniquePtr<SSL> ssl(SSL_new(ctx.get()));
    SSL_set_fd(ssl.get(), c);
    if (SSL_accept(ssl.get()) != 1) return fprintf(stderr, "TLS handshake failed\n"), 1;

    uint8_t ekm[64];
    if (!SSL_export_keying_material(ssl.get(), ekm, sizeof ekm, kLabel, sizeof kLabel, nullptr, 0, 0)) return fprintf(stderr, "export failed\n"), 1;
    if (argc > 3) {
        FILE* f = fopen(argv[3], "w");
        fprintf(f, "%s\n", hex(ekm, sizeof ekm).c_str());
        fclose(f);
    }
    std::vector<uint8_t> password(code.begin(), code.end());
    password.insert(password.end(), ekm, ekm + sizeof ekm);
    printf("PASSWORD %s\n", hex(password.data(), password.size()).c_str());

    bssl::UniquePtr<SPAKE2_CTX> spake(SPAKE2_CTX_new(spake2_role_bob, kServerName, sizeof kServerName, kClientName, sizeof kClientName));
    std::vector<uint8_t> mine(SPAKE2_MAX_MSG_SIZE);
    size_t mineLen;
    SPAKE2_generate_msg(spake.get(), mine.data(), &mineLen, mine.size(), password.data(), password.size());
    mine.resize(mineLen);
    if (!send(ssl.get(), 0, mine)) return fprintf(stderr, "send failed\n"), 1;
    std::vector<uint8_t> theirs;
    if (!receive(ssl.get(), 0, &theirs)) return fprintf(stderr, "no SPAKE2 message\n"), 1;
    uint8_t keyMaterial[SPAKE2_MAX_KEY_SIZE];
    size_t keyLen;
    if (!SPAKE2_process_msg(spake.get(), keyMaterial, &keyLen, sizeof keyMaterial, theirs.data(), theirs.size())) return fprintf(stderr, "SPAKE2_process_msg failed\n"), 1;
    printf("SERVER_MSG %s\nCLIENT_MSG %s\nSPAKE2_KEY %s\n", hex(mine.data(), mine.size()).c_str(), hex(theirs.data(), theirs.size()).c_str(), hex(keyMaterial, keyLen).c_str());

    uint8_t aes[16];
    HKDF(aes, sizeof aes, EVP_sha256(), keyMaterial, keyLen, nullptr, 0, kInfo, sizeof kInfo - 1);
    bssl::ScopedEVP_AEAD_CTX aead;
    EVP_AEAD_CTX_init(aead.get(), EVP_aead_aes_128_gcm(), aes, sizeof aes, EVP_AEAD_DEFAULT_TAG_LENGTH, nullptr);
    std::vector<uint8_t> nonce(EVP_AEAD_nonce_length(EVP_aead_aes_128_gcm()), 0);  // sequence 0, both ways

    std::vector<uint8_t> sealed, info(kPeerInfo + 64);
    if (!receive(ssl.get(), 1, &sealed)) return fprintf(stderr, "no PeerInfo\n"), 1;
    size_t infoLen;
    if (!EVP_AEAD_CTX_open(aead.get(), info.data(), &infoLen, info.size(), nonce.data(), nonce.size(), sealed.data(), sealed.size(), nullptr, 0)) {
        printf("WRONG_CODE\n");
        return 2;  // adbd hangs up here too
    }
    if (infoLen != kPeerInfo) return fprintf(stderr, "PeerInfo size %zu\n", infoLen), 1;
    printf("PEER_TYPE %d\nPEER_KEY %s\n", info[0], std::string((const char*)info.data() + 1, strnlen((const char*)info.data() + 1, kPeerInfo - 1)).c_str());

    std::vector<uint8_t> me(kPeerInfo, 0);
    me[0] = 1;  // ADB_DEVICE_GUID
    const char guid[] = "adb-mock-0000";
    memcpy(&me[1], guid, sizeof guid - 1);
    std::vector<uint8_t> out(kPeerInfo + EVP_AEAD_max_overhead(EVP_aead_aes_128_gcm()));
    size_t outLen;
    EVP_AEAD_CTX_seal(aead.get(), out.data(), &outLen, out.size(), nonce.data(), nonce.size(), me.data(), me.size(), nullptr, 0);
    out.resize(outLen);
    if (!send(ssl.get(), 1, out)) return fprintf(stderr, "send PeerInfo failed\n"), 1;
    SSL_shutdown(ssl.get());
    close(c);
    printf("PAIRED\n");
    return 0;
}
