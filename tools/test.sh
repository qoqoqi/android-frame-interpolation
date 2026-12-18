#!/usr/bin/env bash
# bash tools/test.sh: the tests that need neither a device nor the Android SDK, in a second or two. GitHub runs them for every
# push and pull request (.github/workflows/test.yml); tools/build_linux.sh runs them before it builds.
# Needs g++, JDK 11 or later and Python 3 with numpy and Pillow.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/test
for t in live/*_test.cpp; do
    n=$(basename "$t" .cpp)
    g++ -std=c++17 -O1 -Wall -Wextra "$t" -o "out/test/$n"
    echo "== $n"
    "out/test/$n"
done
for t in compose/*_test.cpp; do
    n=$(basename "$t" .cpp)
    g++ -std=c++17 -O1 -Wall -Wextra -pthread "$t" -o "out/test/$n"
    echo "== $n"
    "out/test/$n"
done
echo "== plans"
rm -rf out/test/classes
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Plan.java app/test/PlanTest.java
python3 app/plans.py out/test/classes
echo "== lifecycle"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/ChildSlot.java app/src/DisplayOverride.java app/test/LifecycleTest.java
java -cp out/test/classes local.fg.control.LifecycleTest
