package local.fg.control;

/** A stop request hides the child immediately but reserves its slot until waitFor returns. */
final class ChildSlot<T> {
    volatile T active;
    private T stopping;

    boolean available() { return active == null && stopping == null; }

    void started(T child) {
        if (!available()) throw new IllegalStateException("child still running");
        active = child;
    }

    T stop() {
        T child = active;
        if (child != null) {
            stopping = child;
            active = null;
        }
        return child;
    }

    boolean stopped(T child) {
        if (child != stopping) return false;
        stopping = null;
        return true;
    }
}
