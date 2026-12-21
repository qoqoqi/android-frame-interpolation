#!/usr/bin/env bash
# bash tools/pair_interop/run.sh: checks the pairing of 'PC 없이 등록' against BoringSSL and the real adb, without a device.
# Ubuntu 24.04: sudo apt install adb android-libboringssl-dev (and g++, JDK 11 or later). Not part of tools/test.sh,
# which must run without these.
#  1. mock_pair_server (BoringSSL's SPAKE2, TLS export, HKDF, AES-GCM, as adbd uses them) pairs with `adb pair`: the
#     mock speaks the protocol, and a wrong code fails the way adbd's does.
#  2. the app's Java client (app/src/Pairing.java, Spake2.java) pairs with the mock, and a wrong code gives WrongCode.
set -euo pipefail
cd "$(dirname "$0")/../.."
o=out/pair_interop
rm -rf "$o"
mkdir -p "$o/classes"
lib=/usr/lib/x86_64-linux-gnu/android
g++ -std=c++17 -O1 -Wall -Werror tools/pair_interop/mock_pair_server.cpp -I/usr/include/android -L$lib -Wl,-rpath,$lib -lssl -lcrypto -o "$o/mock"
javac -encoding UTF-8 --release 11 -d "$o/classes" app/src/Spake2.java app/src/Pairing.java tools/pair_interop/PairInterop.java
keytool -genkeypair -alias fg -keyalg RSA -keysize 2048 -storetype PKCS12 -keystore "$o/client.p12" -storepass interop -dname CN=fg -validity 1 >/dev/null 2>&1

serve() {  # code; leaves the server running in the background and its port in $o/port
    rm -f "$o/port" "$o/ekm"
    "$o/mock" "$1" "$o/port" "$o/ekm" > "$o/server.txt" 2>&1 &
    server=$!
    for _ in $(seq 50); do [ -s "$o/port" ] && return; sleep 0.1; done
    echo "the mock did not start"; exit 1
}
expect() {  # what, file, word
    grep -q "$3" "$2" || { echo "FAIL: $1"; cat "$2"; exit 1; }
    echo "ok: $1"
}

serve 482913
adb pair "127.0.0.1:$(cat $o/port)" 482913 > "$o/client.txt" 2>&1 || true
wait $server || true
expect "adb pair with the right code" "$o/client.txt" "Successfully paired"
expect "mock received adb's key" "$o/server.txt" "^PAIRED"

serve 482913
adb pair "127.0.0.1:$(cat $o/port)" 111111 > "$o/client.txt" 2>&1 || true
wait $server || true
expect "adb pair with a wrong code fails" "$o/client.txt" "Wrong password"

serve 482913
java -cp "$o/classes" local.fg.control.PairInterop "$(cat $o/port)" 482913 "$o/ekm" "$o/client.p12" interop > "$o/client.txt" 2>&1
wait $server || true
expect "app client with the right code" "$o/client.txt" "^PAIRED adb-mock"
expect "mock received the app's key" "$o/server.txt" "PEER_KEY QUFBQQ== fg-control"

serve 482913
java -cp "$o/classes" local.fg.control.PairInterop "$(cat $o/port)" 000000 "$o/ekm" "$o/client.p12" interop > "$o/client.txt" 2>&1
wait $server || true
expect "app client with a wrong code gets WrongCode" "$o/client.txt" "^WRONG_CODE"
expect "mock refused it" "$o/server.txt" "WRONG_CODE"
echo "pair interop ok"
