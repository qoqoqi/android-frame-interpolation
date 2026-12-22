#!/usr/bin/env bash
# bash tools/test.sh: the tests that need neither a device nor the Android SDK, in a second or two. GitHub runs them for every
# push and pull request (.github/workflows/test.yml); tools/build_linux.sh runs them before it builds.
# Needs g++, JDK 11 or later and Python 3 with numpy and Pillow.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/test
for t in live/*_test.cpp; do
    n=$(basename "$t" .cpp)
    g++ -std=c++17 -O1 -Wall -Wextra -Werror "$t" -o "out/test/$n"
    echo "== $n"
    "out/test/$n"
    # the same test under AddressSanitizer + UndefinedBehaviorSanitizer, where the compiler has them
    if g++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all "$t" -o "out/test/$n-asan" 2>/dev/null; then
        echo "== $n (asan+ubsan)"
        "out/test/$n-asan"
    fi
done
echo "== version"
# The version string is written by hand in three places; they must agree, or the in-app update
# check (which reads the latest release tag) silently compares against the wrong number.
python3 - <<'PY'
import re, sys
from pathlib import Path
manifest = re.search(r'android:versionName="([^"]+)"', Path('app/AndroidManifest.xml').read_text('utf-8'))[1]
readme = re.search(r'지금 버전은 \*\*([^*]+)\*\*', Path('README.md').read_text('utf-8'))[1]
changelog = re.search(r'^## (\d+(?:\.\d+){1,3}) ', Path('CHANGELOG.md').read_text('utf-8'), re.M)[1]
if not manifest == readme == changelog:
    sys.exit(f'version mismatch: AndroidManifest.xml {manifest}, README.md {readme}, CHANGELOG.md {changelog}')
print('version', manifest, 'agrees in manifest, README and CHANGELOG')
PY
echo "== plans"
rm -rf out/test/classes
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Plan.java app/test/PlanTest.java
python3 app/plans.py out/test/classes
echo "== lifecycle"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/ChildSlot.java app/src/DisplayOverride.java app/test/LifecycleTest.java
java -cp out/test/classes local.fg.control.LifecycleTest
echo "== policy"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Policy.java app/test/PolicyTest.java
java -cp out/test/classes local.fg.control.PolicyTest
echo "== diagnostics"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Session.java app/test/SessionTest.java
java -cp out/test/classes local.fg.control.SessionTest
echo "== update"
# Update.java needs android.jar to compile, which this script must not require. Its pure logic
# (version parsing/comparison, session protection) is what UpdateTest checks, so compile it against
# minimal stubs of the Android classes it names. The real build (app/build.py) also runs this test
# against the real android.jar.
python3 - <<'PY'
from pathlib import Path
stubs = {
 'android/Manifest.java': 'package android; public class Manifest {}',
 'android/app/Notification.java': 'package android.app; public class Notification {}',
 'android/app/NotificationChannel.java': 'package android.app; public class NotificationChannel {}',
 'android/app/NotificationManager.java': 'package android.app; public class NotificationManager { public void cancel(int id) {} }',
 'android/app/PendingIntent.java': '''package android.app; import android.content.*;
   public class PendingIntent { public static final int FLAG_UPDATE_CURRENT = 0, FLAG_MUTABLE = 0;
     public static PendingIntent getBroadcast(Context c, int r, Intent i, int f) { return new PendingIntent(); }
     public IntentSender getIntentSender() { return new IntentSender(); } }''',
 'android/app/job/JobInfo.java': 'package android.app.job; public class JobInfo {}',
 'android/app/job/JobParameters.java': 'package android.app.job; public class JobParameters {}',
 'android/app/job/JobScheduler.java': 'package android.app.job; public class JobScheduler { public void cancel(int id) {} }',
 'android/app/job/JobService.java': '''package android.app.job; import android.content.Context;
   public abstract class JobService extends Context {
     public abstract boolean onStartJob(JobParameters p); public abstract boolean onStopJob(JobParameters p); }''',
 'android/content/BroadcastReceiver.java': 'package android.content; public abstract class BroadcastReceiver { public abstract void onReceive(Context c, Intent i); }',
 'android/content/ComponentName.java': 'package android.content; public class ComponentName {}',
 'android/content/Context.java': '''package android.content; import android.content.pm.PackageManager; import java.util.concurrent.Executor;
   public abstract class Context {
     @SuppressWarnings("unchecked") public <T> T getSystemService(Class<T> c) { return null; }
     public Context getApplicationContext() { return this; }
     public Executor getMainExecutor() { return Runnable::run; }
     public PackageManager getPackageManager() { return null; }
     public void startActivity(Intent i) {} }''',
 'android/content/Intent.java': '''package android.content;
   public class Intent { public static final int FLAG_ACTIVITY_NEW_TASK = 0, FLAG_ACTIVITY_CLEAR_TASK = 0; public static final String EXTRA_INTENT = "";
     public Intent(Context c, Class<?> k) {}
     public Intent putExtra(String n, int v) { return this; }
     public int getIntExtra(String n, int d) { return d; }
     public String getStringExtra(String n) { return null; }
     @SuppressWarnings("unchecked") public <T> T getParcelableExtra(String n) { return null; }
     public Intent addFlags(int f) { return this; } }''',
 'android/content/IntentSender.java': 'package android.content; public class IntentSender {}',
 'android/content/SharedPreferences.java': '''package android.content;
   public interface SharedPreferences {
     String getString(String k, String d); int getInt(String k, int d); Editor edit();
     interface Editor { Editor putString(String k, String v); Editor putInt(String k, int v); Editor remove(String k); void apply(); } }''',
 'android/content/pm/PackageInfo.java': 'package android.content.pm; public class PackageInfo { public String versionName; }',
 'android/content/pm/PackageInstaller.java': '''package android.content.pm; import android.content.IntentSender; import java.io.*; import java.util.List;
   public class PackageInstaller {
     public static final String EXTRA_STATUS = "", EXTRA_STATUS_MESSAGE = "", EXTRA_INTENT = "";
     public static final int STATUS_PENDING_USER_ACTION = 0, STATUS_SUCCESS = 0, STATUS_FAILURE = 0, STATUS_FAILURE_ABORTED = 0;
     public static class SessionInfo { public String getAppPackageName() { return null; } public boolean isActive() { return false; }
       public boolean isSealed() { return false; } public long getCreatedMillis() { return 0; } public int getSessionId() { return 0; } }
     public static class SessionParams { public static final int MODE_FULL_INSTALL = 0;
       public SessionParams(int m) {} public void setAppPackageName(String n) {} }
     public static class Session implements AutoCloseable {
       public OutputStream openWrite(String n, long o, long s) throws IOException { return null; }
       public void fsync(OutputStream o) throws IOException {}
       public void commit(IntentSender s) {} public void close() {} }
     public List<SessionInfo> getMySessions() { return List.of(); }
     public void abandonSession(int id) {}
     public int createSession(SessionParams p) throws IOException { return 0; }
     public Session openSession(int id) throws IOException { return new Session(); } }''',
 'android/content/pm/PackageManager.java': '''package android.content.pm;
   public class PackageManager {
     public static class NameNotFoundException extends Exception {}
     public PackageInstaller getPackageInstaller() { return null; }
     public PackageInfo getPackageInfo(String n, int f) throws NameNotFoundException { return null; } }''',
 'android/os/Build.java': 'package android.os; public class Build {}',
 'android/os/SystemClock.java': 'package android.os; public class SystemClock { public static long elapsedRealtime() { return 0; } }',
 'local/fg/control/Broker.java': 'package local.fg.control; class Broker { static final String PKG = "local.fg.control"; }',
 'local/fg/control/Link.java': 'package local.fg.control; import android.content.SharedPreferences; class Link { static SharedPreferences prefs; }',
}
root = Path('out/test/stubs')
for name, text in stubs.items():
    f = root / name
    f.parent.mkdir(parents=True, exist_ok=True)
    f.write_text(text + '\n', 'utf-8')
PY
javac -encoding UTF-8 --release 11 -d out/test/classes $(find out/test/stubs -name '*.java') app/src/Update.java app/test/UpdateTest.java
java -cp out/test/classes local.fg.control.UpdateTest
echo "== pairing"
# The pairing client of 'PC 없이 등록' (Spake2, Pairing) is plain Java; tools/pair_interop/run.sh checks it against BoringSSL and the real adb.
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Spake2.java app/src/Pairing.java app/test/PairingTest.java
java -cp out/test/classes local.fg.control.PairingTest
echo "== frame probe"
python3 tools/frame_probe_test.py
