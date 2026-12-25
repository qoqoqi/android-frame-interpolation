#!/usr/bin/env bash
# bash tools/test.sh: the tests that need neither a device nor the Android SDK, in a second or two. GitHub runs them for every
# push and pull request (.github/workflows/test.yml); tools/build_linux.sh runs them before it builds.
# Needs g++, JDK 11 or later and Python 3 with numpy and Pillow.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/test
# tools/npu/npu_tail_test.cpp is Android-only: it arms a callback on the Android looper when a
# Vulkan fence exported as a sync fd signals. Give it minimal stand-ins for both -- a poll()-based
# looper with the same add/remove/poll shape, and just the Vulkan types it names -- so it runs
# here against a real eventfd instead of a fence. The other npu tests need nothing but -pthread.
mkdir -p out/test/npu-stubs/android out/test/npu-stubs/vulkan
cat > out/test/npu-stubs/android/looper.h <<'EOF'
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ALooper ALooper;
typedef int (*ALooper_callbackFunc)(int fd, int events, void* data);
enum { ALOOPER_POLL_CALLBACK = -2, ALOOPER_POLL_TIMEOUT = -3 };
enum { ALOOPER_EVENT_INPUT = 1, ALOOPER_EVENT_OUTPUT = 2, ALOOPER_EVENT_ERROR = 4,
       ALOOPER_EVENT_HANGUP = 8, ALOOPER_EVENT_INVALID = 16 };
ALooper* ALooper_prepare(int opts);
ALooper* ALooper_forThread(void);
int ALooper_addFd(ALooper* looper, int fd, int ident, int events, ALooper_callbackFunc callback, void* data);
int ALooper_removeFd(ALooper* looper, int fd);
int ALooper_pollOnce(int timeoutMillis, int* outFd, int* outEvents, void** outData);
#ifdef __cplusplus
}
#endif
EOF
cat > out/test/npu-stubs/vulkan/vulkan.h <<'EOF'
#pragma once
#define VKAPI_CALL
typedef void* VkDevice;
typedef void* VkFence;
typedef int VkResult;
enum { VK_SUCCESS = 0 };
typedef int VkStructureType;
enum { VK_STRUCTURE_TYPE_FENCE_GET_FD_INFO_KHR = 1 };
typedef int VkExternalFenceHandleTypeFlagBits;
enum { VK_EXTERNAL_FENCE_HANDLE_TYPE_SYNC_FD_BIT = 0x00000001 };
typedef struct VkFenceGetFdInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkFence fence;
    VkExternalFenceHandleTypeFlagBits handleType;
} VkFenceGetFdInfoKHR;
typedef VkResult (VKAPI_CALL *PFN_vkGetFenceFdKHR)(VkDevice device, const VkFenceGetFdInfoKHR* pGetFdInfo, int* pFd);
EOF
cat > out/test/npu-stubs/looper.cpp <<'EOF'
#include <android/looper.h>
#include <poll.h>
#include <vector>
struct ALooper {
    struct Entry { int fd; int events; ALooper_callbackFunc callback; void* data; };
    std::vector<Entry> entries;
};
static thread_local ALooper* current = nullptr;
extern "C" {
ALooper* ALooper_prepare(int) { if (!current) current = new ALooper; return current; }
ALooper* ALooper_forThread(void) { return current; }
int ALooper_addFd(ALooper* looper, int fd, int, int events, ALooper_callbackFunc callback, void* data) {
    if (!looper || fd < 0 || !callback) return -1;
    for (auto& e : looper->entries) if (e.fd == fd) { e = {fd, events, callback, data}; return 1; }
    looper->entries.push_back({fd, events, callback, data});
    return 1;
}
int ALooper_removeFd(ALooper* looper, int fd) {
    if (!looper) return 0;
    for (auto it = looper->entries.begin(); it != looper->entries.end(); ++it)
        if (it->fd == fd) { looper->entries.erase(it); return 1; }
    return 0;
}
int ALooper_pollOnce(int timeoutMillis, int* outFd, int* outEvents, void** outData) {
    if (!current || current->entries.empty()) {
        if (timeoutMillis > 0) poll(nullptr, 0, timeoutMillis);
        return ALOOPER_POLL_TIMEOUT;
    }
    std::vector<pollfd> fds;
    for (auto& e : current->entries) {
        short ev = 0;
        if (e.events & ALOOPER_EVENT_INPUT) ev |= POLLIN;
        if (e.events & ALOOPER_EVENT_OUTPUT) ev |= POLLOUT;
        fds.push_back({e.fd, ev, 0});
    }
    if (poll(fds.data(), fds.size(), timeoutMillis) <= 0) return ALOOPER_POLL_TIMEOUT;
    for (size_t i = 0; i < fds.size(); ++i) {
        if (!fds[i].revents) continue;
        int events = 0;
        if (fds[i].revents & POLLIN) events |= ALOOPER_EVENT_INPUT;
        if (fds[i].revents & POLLOUT) events |= ALOOPER_EVENT_OUTPUT;
        if (fds[i].revents & POLLERR) events |= ALOOPER_EVENT_ERROR;
        if (fds[i].revents & POLLHUP) events |= ALOOPER_EVENT_HANGUP;
        if (fds[i].revents & POLLNVAL) events |= ALOOPER_EVENT_INVALID;
        auto entry = current->entries[i]; // the callback may remove (and close) its own fd
        if (outFd) *outFd = entry.fd;
        if (outEvents) *outEvents = events;
        if (outData) *outData = entry.data;
        if (entry.callback(entry.fd, events, entry.data) == 0)
            ALooper_removeFd(current, entry.fd);
        return ALOOPER_POLL_CALLBACK;
    }
    return ALOOPER_POLL_TIMEOUT;
}
}
EOF
for t in live/*_test.cpp tools/npu/*_test.cpp; do
    n=$(basename "$t" .cpp)
    extra=()
    if [ "$t" = tools/npu/npu_tail_test.cpp ]; then
        extra=(-Iout/test/npu-stubs out/test/npu-stubs/looper.cpp)
    fi
    g++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread "$t" "${extra[@]}" -o "out/test/$n"
    echo "== $n"
    "out/test/$n"
    # the same test under AddressSanitizer + UndefinedBehaviorSanitizer, where the compiler has them
    if g++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=all "$t" "${extra[@]}" -o "out/test/$n-asan" 2>/dev/null; then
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
echo "== beta"
python3 app/which.py
echo "== plans"
rm -rf out/test/classes
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Plan.java app/test/PlanTest.java
python3 app/plans.py out/test/classes
echo "== lifecycle"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/ChildSlot.java app/src/DisplayOverride.java app/test/LifecycleTest.java
java -cp out/test/classes local.fg.control.LifecycleTest
echo "== policy"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Plan.java app/src/Policy.java app/src/Lang.java app/src/RecoveryStep.java app/test/PolicyTest.java
java -cp out/test/classes local.fg.control.PolicyTest
echo "== options"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Plan.java app/src/Options.java app/src/Choices.java app/test/OptionsTest.java
java -cp out/test/classes local.fg.control.OptionsTest live/engine.txt
echo "== trial engine"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Lang.java app/src/Choices.java app/src/Pack.java app/test/PackTest.java
java -cp out/test/classes local.fg.control.PackTest live/engine.txt
echo "== system display library"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/ServerJars.java app/test/ServerJarsTest.java
java -cp out/test/classes local.fg.control.ServerJarsTest
echo "== diagnostics"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Session.java app/test/SessionTest.java
java -cp out/test/classes local.fg.control.SessionTest

javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Pin.java app/test/PinTest.java
java -cp out/test/classes local.fg.control.PinTest

javac -encoding UTF-8 --release 11 -d out/test/classes app/src/GameRate.java app/test/GameRateTest.java
java -cp out/test/classes local.fg.control.GameRateTest

# Rate.java reads and sets the display mode through hidden interfaces. RateTest runs it against stand-ins of those few
# classes (Android 13's shape, a 165 Hz panel) to check the 120 Hz pin, its release and the takeover after a restart.
# It lives in app/test/stand-ins so that app/build.py, which compiles app/test against the real android.jar, leaves it out.
rm -rf out/test/rate-classes out/test/rate-stubs
python3 - <<'PY'
from pathlib import Path
stubs = {
 'android/hardware/display/DisplayManagerGlobal.java': r'''package android.hardware.display;
public class DisplayManagerGlobal {
  public static class Address { public long getPhysicalDisplayId() { return 7; } }
  public static class Info { public Address address = new Address(); }
  public static DisplayManagerGlobal getInstance() { return new DisplayManagerGlobal(); }
  public Info getDisplayInfo(int d) { return new Info(); }
}''',
 'android/os/Build.java': r'''package android.os; public class Build { public static class VERSION { public static final int SDK_INT = 33; } }''',
 'android/os/IBinder.java': r'''package android.os; public interface IBinder {}''',
 'android/os/Binder.java': r'''package android.os; public class Binder implements IBinder {}''',
 'android/view/SurfaceControl.java': r'''package android.view;
import android.os.IBinder;
public class SurfaceControl {
  public static class Mode { public int id, width, height, group; public float refreshRate;
    public Mode(int id, int w, int h, float r) { this.id = id; width = w; height = h; refreshRate = r; } }
  public static class Info { public int activeDisplayModeId; public Mode[] supportedDisplayModes; }
  public static class Specs { public int defaultMode; public float primaryRefreshRateMin, primaryRefreshRateMax, appRequestRefreshRateMin, appRequestRefreshRateMax;
    public Specs() {}
    public Specs(Specs o) { defaultMode = o.defaultMode; primaryRefreshRateMin = o.primaryRefreshRateMin; primaryRefreshRateMax = o.primaryRefreshRateMax; appRequestRefreshRateMin = o.appRequestRefreshRateMin; appRequestRefreshRateMax = o.appRequestRefreshRateMax; }
    @Override public boolean equals(Object x) { if (!(x instanceof Specs)) return false; Specs o = (Specs) x; return defaultMode == o.defaultMode && primaryRefreshRateMin == o.primaryRefreshRateMin && primaryRefreshRateMax == o.primaryRefreshRateMax && appRequestRefreshRateMin == o.appRequestRefreshRateMin && appRequestRefreshRateMax == o.appRequestRefreshRateMax; }
    @Override public int hashCode() { return defaultMode; }
    @Override public String toString() { return "mode " + defaultMode + " primary " + primaryRefreshRateMin + "-" + primaryRefreshRateMax + " app " + appRequestRefreshRateMin + "-" + appRequestRefreshRateMax; } }
  public static Info info = new Info();
  public static Specs specs;
  public static IBinder token = new IBinder() {};
  public static IBinder getPhysicalDisplayToken(long id) { return token; }
  public static Info getDynamicDisplayInfo(IBinder t) { return info; }
  public static Specs getDesiredDisplayModeSpecs(IBinder t) { return new Specs(specs); }
  public static boolean setDesiredDisplayModeSpecs(IBinder t, Specs s) { specs = new Specs(s); for (Mode m : info.supportedDisplayModes) if (m.id == s.defaultMode) info.activeDisplayModeId = m.id; return true; }
}''',
}
for name, body in stubs.items():
    p = Path('out/test/rate-stubs') / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(body + '\n')
PY
javac -encoding UTF-8 --release 11 -d out/test/rate-classes $(find out/test/rate-stubs -name '*.java') app/src/DisplayOverride.java app/src/ServerJars.java app/src/Rate.java app/test/stand-ins/RateTest.java
java -cp out/test/rate-classes local.fg.control.RateTest

# The same against Android 17's shape, where the setter takes a list and the specs name their display.
rm -rf out/test/rate17-classes out/test/rate17-stubs
python3 - <<'PY'
from pathlib import Path
old = Path('out/test/rate-stubs')
stubs = {f: (old / f).read_text('utf-8') for f in ('android/hardware/display/DisplayManagerGlobal.java', 'android/os/IBinder.java')}
stubs['android/os/Build.java'] = 'package android.os; public class Build { public static class VERSION { public static final int SDK_INT = 37; } }'
stubs['android/os/Binder.java'] = 'package android.os; public class Binder implements IBinder {}'
stubs['local/fg/control/ServerJars.java'] = r"""package local.fg.control;
class ServerJars {
  static String note = "";
  static Boolean known() { return true; }
  static Class<?> load() { return Control.class; }
  public static class Control { public static android.os.IBinder getPhysicalDisplayToken(long id) { return android.view.SurfaceControl.token; } }
}"""
stubs['android/view/SurfaceControl.java'] = r"""package android.view;
import android.os.*;
public class SurfaceControl {
  public static class Mode { public int id, width = 1680, height = 2520, group; public float peakRefreshRate; public Mode(int id, float r) { this.id = id; peakRefreshRate = r; } }
  public static class Info { public int activeDisplayModeId; public float renderFrameRate = 1000; public Mode[] supportedDisplayModes; }
  public static class Range { public float min, max; void copy(Range o) { min = o.min; max = o.max; } boolean same(Range o) { return min == o.min && max == o.max; } public String toString() { return min + "-" + max; } }
  public static class Ranges { public final Range physical = new Range(), render = new Range(); void copy(Ranges o) { physical.copy(o.physical); render.copy(o.render); } boolean same(Ranges o) { return physical.same(o.physical) && render.same(o.render); } }
  public static class Specs { public IBinder displayToken; public int defaultMode; public final Ranges primaryRanges = new Ranges(), appRequestRanges = new Ranges();
    public Specs() {}
    public Specs(Specs o) { displayToken = o.displayToken; defaultMode = o.defaultMode; primaryRanges.copy(o.primaryRanges); appRequestRanges.copy(o.appRequestRanges); }
    @Override public boolean equals(Object x) { if (!(x instanceof Specs)) return false; Specs o = (Specs) x; return displayToken == o.displayToken && defaultMode == o.defaultMode && primaryRanges.same(o.primaryRanges) && appRequestRanges.same(o.appRequestRanges); }
    @Override public int hashCode() { return 0; }
    @Override public String toString() { return "mode " + defaultMode + " primary " + primaryRanges.physical + " app " + appRequestRanges.physical; } }
  public static Info info = new Info();
  public static Specs specs;
  public static IBinder token = new Binder(), applied;
  public static Info getDynamicDisplayInfo(long id) { return info; }
  public static Specs getDesiredDisplayModeSpecs(IBinder t) { Specs s = new Specs(specs); s.displayToken = t; return s; }
  public static boolean setDesiredDisplayModeSpecs(IBinder apply, Specs[] all) {
    if (apply == null || all.length != 1 || all[0].displayToken != token) throw new IllegalArgumentException("display named wrongly");
    applied = apply; specs = new Specs(all[0]); info.activeDisplayModeId = specs.defaultMode; return true; }
}"""
for name, body in stubs.items():
    p = Path('out/test/rate17-stubs') / name
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(body + '\n')
PY
javac -encoding UTF-8 --release 11 -d out/test/rate17-classes $(find out/test/rate17-stubs -name '*.java') app/src/DisplayOverride.java app/src/Rate.java app/test/stand-ins/Rate17Test.java
java -cp out/test/rate17-classes local.fg.control.Rate17Test
echo "== update"
# Update.java needs android.jar to compile, which this script must not require. Its pure logic
# (version parsing/comparison) is what UpdateTest checks, so compile it against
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
javac -encoding UTF-8 --release 11 -d out/test/classes $(find out/test/stubs -name '*.java') app/src/Lang.java app/src/Which.java app/src/Choices.java app/src/Pack.java app/src/Update.java app/test/UpdateTest.java
java -cp out/test/classes local.fg.control.UpdateTest
echo "== pairing"
# The pairing client of 'PC 없이 등록' (Spake2, Pairing) is plain Java; tools/pair_interop/run.sh checks it against BoringSSL and the real adb.
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Spake2.java app/src/Pairing.java app/test/PairingTest.java
java -cp out/test/classes local.fg.control.PairingTest
echo "== feedback"
javac -encoding UTF-8 --release 11 -d out/test/classes app/src/Feedback.java app/test/FeedbackTest.java
java -cp out/test/classes local.fg.control.FeedbackTest
python3 tools/feedback/devices_test.py
echo "== both languages"
python3 tools/lang_test.py
echo "== frame probe"
python3 tools/frame_probe_test.py
