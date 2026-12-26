// Bind-mounted over /system/bin/surfaceflinger by load.sh. init starts it as SurfaceFlinger (same label, after chcon);
// it execs the real binary with LD_PRELOAD=libfgtap.so, but ONLY on the first start of this arming (guard), so if the
// tap ever crashes SF, the next start runs clean and the screen recovers. unload.sh removes the mount and the guard.
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>
#define DIR "/data/local/tmp/fg"
int main(int argc, char** argv) {
    (void)argc;
    unsetenv("LD_PRELOAD");
    int armed = access(DIR "/arm", F_OK) == 0;
    int first = open(DIR "/started", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);  // succeeds once per arming
    if (first >= 0) close(first);
    if (armed && first >= 0 && access(DIR "/libfgtap.so", R_OK) == 0)
        setenv("LD_PRELOAD", DIR "/libfgtap.so", 1);
    execv(DIR "/sf.real", argv);
    return 127;
}
