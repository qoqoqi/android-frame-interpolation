package local.fg.control;

/** Keep the original specs until restoration succeeds or Android replaces our override. */
abstract class DisplayOverride {
    Object system, ours;

    abstract Object get() throws Throwable;
    abstract boolean set(Object specs) throws Throwable;

    void apply(Object original, Object requested) throws Throwable {
        if (!set(requested)) throw new IllegalStateException("display override refused");
        system = original;
        ours = requested;  // even if readback fails
        Object actual = get();
        if (marked(actual)) ours = actual;
    }

    abstract boolean marked(Object specs) throws Throwable;

    void release() throws Throwable {
        if (ours == null) return;
        if (get().equals(ours) && !set(system)) throw new IllegalStateException("display restore refused");
        ours = system = null;
    }
}
